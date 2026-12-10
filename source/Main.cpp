#include "plugin.h"

#include "CPad.h"
#include "CGeneral.h"
#include "CCam.h"
#include "CCamera.h"
#include "CWorld.h"
#include "CSprite2d.h"
#include "CWeaponInfo.h"
#include "CMenuManager.h"
#include "CHud.h"
#include "CAnimBlendAssociation.h"
#include "CAnimManager.h"
#include "CSprite.h"
#include "CWeaponEffects.h"
#include "Utility.h"
#include "CamNew.h"
#include "CDraw.h"
#ifdef GTA3
#include "RpAnimBlend.h"
#include "CAnimBlendNode.h"
#include "CAnimBlendSequence.h"
#include "eBodyParts.h"
#else
#include "common.h"
#include "CAnimBlendClumpData.h"
#include "AnimBlendFrameData.h"
#include "CParticle.h"
#endif

#include "Settings.h"

static void OnGInputSettingsReload() {
    if (CamNew && pXboxPad) {
        CamNew->padSettings.cbSize = sizeof(GINPUT_PAD_SETTINGS);
        void* res = pXboxPad->SendEvent(GINPUT_EVENT_FETCH_PAD_SETTINGS, &CamNew->padSettings);
        CamNew->hasPadSettings = (res != nullptr && res != reinterpret_cast<void*>(GINPUT_NO_EVENT));
    }
}

class ClassicAxis {
public:
    static inline bool isAiming;
    static inline bool wasPointing;
    static inline bool wasCrouching;
    static inline bool ignoreRotation;
    static inline bool forceRealMoveAnim;
    static inline RwV3d lastLockOnPos;
    static inline int timeLockOn;
    static inline CRGBA lastLockOnColor;
    static inline CPed* thirdPersonMouseTarget;
    static inline short previousCamMode;
    static inline bool switchTransitionSpeed;
    static inline short savedCamMode;
    static inline CVector savedCamFront;
    static inline CVector savedCamUp;
    static inline bool savedCamVectors;
    static inline bool isSwimming;
    static inline float rpgRecoilPitch;
    static inline unsigned int lastSpineCompFrame;

#ifdef GTA3
    static inline bool wantsToResetWeaponInfo;
    static inline bool weaponInfoSet;
    static inline class CWeaponInfo weaponInfo[WEAPONTYPE_HELICANNON + 1];
#endif

public:
    ClassicAxis() {
        settings.Read();

        plugin::Events::initRwEvent += [&] {
            GInput_Load(&pXboxPad);

            Clear();

            if (pXboxPad && CamNew) {
                OnGInputSettingsReload();
                pXboxPad->SendEvent(GINPUT_EVENT_REGISTER_SETTINGS_RELOAD_CALLBACK, reinterpret_cast<void*>(OnGInputSettingsReload));
            }

#ifdef GTA3
            weaponInfoSet = false;
#endif
        };

#ifdef GTA3
        plugin::CdeclEvent<plugin::AddressList<0x48C7BE, plugin::H_CALL>, plugin::PRIORITY_BEFORE, plugin::ArgPickNone, void()> onReinitGame;
#else
        plugin::CdeclEvent<plugin::AddressList<0x4A46F1, plugin::H_CALL>, plugin::PRIORITY_BEFORE, plugin::ArgPickNone, void()> onReinitGame;
#endif

        onReinitGame.after += [&] {
            Clear();
        };

#ifdef GTA3
        plugin::Events::gameProcessEvent += [] {
            if (!weaponInfoSet) {
                if (settings.thirdPersonRPG) {
                    CWeaponInfo* rpgInfo = CWeaponInfo::GetWeaponInfo(WEAPONTYPE_ROCKETLAUNCHER);
                    if (rpgInfo) {
                        rpgInfo->m_bCanAim = true;
                        rpgInfo->m_b1stPerson = false;
                    }
                }
                memcpy(&weaponInfo, aWeaponInfo, sizeof(CWeaponInfo) * WEAPONTYPE_HELICANNON + 1);
                weaponInfoSet = true;
            }
        };
#endif

        // Patches
        auto process_FollowPedWithMouse = [](CCam* cam, int, CVector const& target, float targetOrient, float, float) {
            if (!CamNew)
                return;

            CamNew->Process_FollowPed(cam, target, targetOrient, 0.0f, 0.0f);
        };

#ifdef GTA3
        plugin::patch::RedirectCall(0x459A7C, (void(__fastcall*)(CCam*, int, CVector const&, float, float, float))process_FollowPedWithMouse);
        plugin::patch::Nop(0x459A65, 2);

#else
        plugin::patch::RedirectCall(0x483BA1, (void(__fastcall*)(CCam*, int, CVector const&, float, float, float))process_FollowPedWithMouse);
        plugin::patch::Nop(0x483B8A, 2);
#endif

        // Vehicle free camera (decoupled from Tank/Fire Truck turrets)
        if (settings.vehicleFreeCam) {
            auto process_FollowCar = [](CCam* cam, int, CVector const& target, float targetOrient, float, float) {
                if (!CamNew)
                    return;

                CamNew->Process_FollowCar(cam, target, targetOrient);
            };
#ifdef GTA3
            plugin::patch::RedirectCall(0x459A54, (void(__fastcall*)(CCam*, int, CVector const&, float, float, float))process_FollowCar);
            plugin::patch::RedirectCall(0x459B36, (void(__fastcall*)(CCam*, int, CVector const&, float, float, float))process_FollowCar);
#else
            plugin::patch::RedirectCall(0x483B3B, (void(__fastcall*)(CCam*, int, CVector const&, float, float, float))process_FollowCar);
            plugin::patch::RedirectCall(0x483B79, (void(__fastcall*)(CCam*, int, CVector const&, float, float, float))process_FollowCar);
            plugin::patch::RedirectCall(0x483C3C, (void(__fastcall*)(CCam*, int, CVector const&, float, float, float))process_FollowCar);

            static constexpr float saCarZoomModes[15] = {
                -1.0f, -0.2f, -3.2f, 0.05f, -2.41f,
                 1.0f,  1.4f,  0.65f, 1.9f,  6.49f,
                 6.0f,  6.0f, 15.9f, 15.9f, 15.0f
            };
            for (int i = 0; i < 15; i++)
                plugin::patch::SetFloat(0x68AB70 + i * sizeof(float), saCarZoomModes[i]);
#endif
        }

        // Separate Tank turret and Fire Truck cannon controls from camera look controls
        {
            auto carGunLeftRight = [](CPad* pad, int) -> short {
                if (!pad || pad->DisablePlayerControls)
                    return 0;

                if (pXboxPad && pXboxPad->HasPadInHands())
                    return static_cast<short>((pad->NewState.DPadRight - pad->NewState.DPadLeft) / 2);

                return pad->GetCarGunLeftRight();
            };

            auto carGunUpDown = [](CPad* pad, int) -> short {
                if (!pad || pad->DisablePlayerControls)
                    return 0;

                if (pXboxPad && pXboxPad->HasPadInHands())
                    return static_cast<short>((pad->NewState.DPadUp - pad->NewState.DPadDown) / 2);

                return pad->GetCarGunUpDown();
            };

#ifdef GTA3
            plugin::patch::RedirectCall(0x53D628, (short(__fastcall*)(CPad*, int))carGunLeftRight);
            plugin::patch::RedirectCall(0x5225D2, (short(__fastcall*)(CPad*, int))carGunLeftRight);
            plugin::patch::RedirectCall(0x52260E, (short(__fastcall*)(CPad*, int))carGunUpDown);
#else
            plugin::patch::RedirectCall(0x5865B8, (short(__fastcall*)(CPad*, int))carGunLeftRight);
            plugin::patch::RedirectCall(0x57AB72, (short(__fastcall*)(CPad*, int))carGunLeftRight);
            plugin::patch::RedirectCall(0x57ABAE, (short(__fastcall*)(CPad*, int))carGunUpDown);
#endif
        }

        // Fps to 3rd - m16 (and Rocket Launcher when enabled).
#ifdef GTA3
        plugin::patch::SetChar(0x4F1F72 + 2, -1);
#else
        if (settings.thirdPersonRPG) {
            plugin::patch::Nop(0x5349C8, 2); // Rocket Launcher 3rd-person
            if (CWeaponInfo* rpgInfo = CWeaponInfo::GetWeaponInfo(WEAPONTYPE_ROCKETLAUNCHER)) {
                rpgInfo->m_bCanAim = true;
                rpgInfo->m_b1stPerson = false;
            }
        }
        plugin::patch::Set<BYTE>(0x5349DB, 0x90); // M4
        plugin::patch::Set<BYTE>(0x5349DB + 1, 0x90); // M4
        plugin::patch::Set<BYTE>(0x5349E0, 0x90); // Ruger
        plugin::patch::Set<BYTE>(0x5349E0 + 1, 0x90); // Ruger
        plugin::patch::Set<BYTE>(0x5349E5, 0x90); // M60
        plugin::patch::Set<BYTE>(0x5349E5 + 1, 0x90); // M60
#endif
        // No fight cam
#ifdef GTA3
        plugin::patch::Nop(0x469226, 9);
        plugin::patch::Nop(0x469260, 9);
#else
    // No fight cam
        plugin::patch::Nop(0x4715D9, 9);
        plugin::patch::Nop(0x471613, 9);

        // Fix jump fail
        plugin::patch::Set<BYTE>(0x4F0031, 0xEB);
#endif

        auto playerMovementType = [](int, int) {
            int moveType = TYPE_WALKAROUND;

            if (forceRealMoveAnim) {
                forceRealMoveAnim = false;
                return static_cast<int>(TYPE_WALKAROUND);
            }

            if (isAiming && !ignoreRotation)
                moveType = TYPE_STRAFE;

            return moveType;
        };

#ifdef GTA3
        int playerMovementTypeAddr[] = { 0x4F2685, 0x469292, 0x4C7673, 0x4F03D5, 0x4D76CE, 0x45DB98 };
#else
        int playerMovementTypeAddr[] = { 0x4720B1, 0x533BCE, 0x4711DB, 0x50A8E3, 0x537D1C, 0x4F002A };
#endif

        for (int i = 0; i < ARRAYSIZE(playerMovementTypeAddr); i++)
            plugin::patch::RedirectCall(playerMovementTypeAddr[i], (int(__fastcall*)(int, int))playerMovementType);

        auto playerShootingDirection = [](int, int) {
            int moveType = TYPE_WALKAROUND;

            if (isAiming && !CWorld::Players[CWorld::PlayerInFocus].m_pPed->m_bHasLockOnTarget)
                moveType = TYPE_STRAFE;

            return moveType;
        };

        // Dirty hack to fix mvl and breakable wind shields.
#ifdef GTA3
        plugin::ThiscallEvent <plugin::AddressList<0x4E6EBF, plugin::H_CALL>, plugin::PRIORITY_BEFORE, plugin::ArgPick3N<CWeapon*, 0, CEntity*, 1, CVector*, 2>, char(CWeapon*, CEntity*, CVector*)> onFiring;
#else
        plugin::ThiscallEvent <plugin::AddressList<0x52B749, plugin::H_CALL, 0x52B9B4, plugin::H_CALL>, plugin::PRIORITY_BEFORE, plugin::ArgPick3N<CWeapon*, 0, CEntity*, 1, CVector*, 2>, char(CWeapon*, CEntity*, CVector*)> onFiring;
#endif
        onFiring.before += [](CWeapon* weapon, CEntity* shooter, CVector*) {
            if (savedCamMode == -1) {
                CCam& activeCam = TheCamera.m_asCams[TheCamera.m_nActiveCam];
                savedCamMode = activeCam.m_nCamMode;
                if (settings.thirdPersonRPG && weapon && shooter == FindPlayerPed() &&
                    weapon->m_eWeaponType == WEAPONTYPE_ROCKETLAUNCHER) {
                    savedCamFront = activeCam.m_vecFront;
                    savedCamUp = activeCam.m_vecUp;
                    savedCamVectors = true;
                    SetThirdPersonRPGCamVectors(static_cast<CPlayerPed*>(shooter), &activeCam);
                }
                else {
                    activeCam.m_nCamMode = MODE_FOLLOW_PED;
                }
            }
        };
        onFiring.after += [](CWeapon*, CEntity*, CVector*) {
            if (savedCamMode != -1) {
                CCam& activeCam = TheCamera.m_asCams[TheCamera.m_nActiveCam];
                activeCam.m_nCamMode = savedCamMode;
                if (savedCamVectors) {
                    activeCam.m_vecFront = savedCamFront;
                    activeCam.m_vecUp = savedCamUp;
                    savedCamVectors = false;
                }
                savedCamMode = -1;
            }
        };

#ifdef GTA3
        int playerShootingDirectionAddr[] = { 0x4E6562, 0x55D88B, 0x560C25, 0x561E63, 0x4EDAD1 };
#else
        int playerShootingDirectionAddr[] = { 0x52D73E, 0x5D18E7, 0x5CDA44, 0x5CCC14 };
#endif
        for (int i = 0; i < ARRAYSIZE(playerShootingDirectionAddr); i++)
            plugin::patch::RedirectCall(playerShootingDirectionAddr[i], (int(__fastcall*)(int, int))playerShootingDirection);

        auto using3rd = [](CCam*, int) { return false; };
#ifdef GTA3
        plugin::patch::SetChar(0x468E83 + 3, 0);
        plugin::patch::RedirectCall(0x468E46, (bool(__fastcall*)(CCam*, int))using3rd);
#else
        plugin::patch::SetChar(0x471218 + 3, 0);
        plugin::patch::RedirectCall(0x4711DB, (bool(__fastcall*)(CCam*, int))using3rd);
#endif
#if GTA3
        auto clearWeaponTarget = [](CPlayerPed* playa, int) {
            if (!isAiming)
                playa->ClearWeaponTarget();
        };
        plugin::patch::RedirectCall(0x4F22A0, (void(__fastcall*)(CPlayerPed*, int))clearWeaponTarget);

        plugin::patch::Nop(0x4F21A0, 6);
        plugin::patch::Nop(0x4F21CA, 7);

        plugin::patch::Set<BYTE>(0x468D09, 0x74);
        plugin::patch::Set<BYTE>(0x468D92, 0x74);
#else
        plugin::patch::Nop(0x534D42, 6);
        plugin::patch::Set<BYTE>(0x534D7B, 0x74);

        plugin::patch::Set<BYTE>(0x471093, 0x74);
        plugin::patch::Set<BYTE>(0x47111B, 0x74);

        auto clearAimFlag = [](CPed* playa, int) {
            if (!isAiming)
                playa->ClearAimFlag();
        };
        plugin::patch::RedirectCall(0x52C274, (void(__fastcall*)(CPed*, int))clearAimFlag);
#endif

        // No point gun cam
#ifdef GTA3
        plugin::patch::Nop(0x469C14, 6);
        plugin::patch::Nop(0x469CDD, 9);
        plugin::patch::Nop(0x469D5A, 9);
#else
        plugin::patch::Nop(0x472422, 6);
        plugin::patch::Nop(0x4724D5, 9);
        plugin::patch::Nop(0x47254F, 9);
#endif

        // Transition duration
#ifdef GTA3
        plugin::ThiscallEvent <plugin::AddressList<0x46A9C3, plugin::H_CALL, 0x46AB94, plugin::H_CALL, 0x46AC11, plugin::H_CALL, 0x470D8C, plugin::H_CALL>, plugin::PRIORITY_BEFORE, plugin::ArgPick2N<CCam*, 0, short, 1>, void(CCam*, short)> onStartingTransition;
#else
        plugin::ThiscallEvent <plugin::AddressList<0x47360B, plugin::H_CALL, 0x4734E5, plugin::H_CALL, 0x473305, plugin::H_CALL, 0x46AB00, plugin::H_CALL>, plugin::PRIORITY_BEFORE, plugin::ArgPick2N<CCam*, 0, short, 1>, void(CCam*, short)> onStartingTransition;
#endif

        onStartingTransition.after += [](CCam* cam, short mode) {
            if (mode == MODE_AIMWEAPON || mode == MODE_FOLLOW_PED) {
                if (switchTransitionSpeed) {
                    const int transitionDuration = 500;

                    TheCamera.m_nTransitionDuration = transitionDuration;
#ifdef GTAVC
                    TheCamera.m_nTransitionDurationTargetCoors = transitionDuration;
#endif
                    TheCamera.m_fFractionInterToStopMoving = 0.1f;
                    TheCamera.m_fFractionInterToStopCatchUp = 0.9f;

                    switchTransitionSpeed = false;
                    camUseCurrentAngle = true;
                }
            }
        };

#ifdef GTA3
        plugin::ThiscallEvent <plugin::AddressList<0x46D5FF, plugin::H_CALL>, plugin::PRIORITY_BEFORE, plugin::ArgPickN<CCam*, 0>, void(CCam*)> onProcessingCam;
        plugin::patch::Nop(0x459CD0, 90);
#else
        plugin::ThiscallEvent <plugin::AddressList<0x46C7A3, plugin::H_CALL>, plugin::PRIORITY_BEFORE, plugin::ArgPickN<CCam*, 0>, void(CCam*)> onProcessingCam;
        plugin::patch::Nop(0x483DB6, 90);
#endif

        onProcessingCam.before += [](CCam* cam) {
            CVector target = {};
            float targetOrient = 0.0f;
            CEntity* e = cam->m_pCamTargetEntity;
            if (!e)
                return;
            target = e->GetPosition();

            CMatrix& mat = e->GetMatrix();
            if (mat.at.x == 0.0f && mat.at.y == 0.0f)
                targetOrient = 0.0f;
            else
                targetOrient = CGeneral::GetATanOfXY(mat.at.x, mat.at.y);

            switch (cam->m_nCamMode) {
                case MODE_AIMWEAPON:
                    CamNew->Process_AimWeapon(cam, target, targetOrient, 0.0f, 0.0f);
                    break;
            }

            if (CamNew && cam == &TheCamera.m_asCams[TheCamera.m_nActiveCam] &&
                cam->m_nCamMode != MODE_CAM_ON_A_STRING &&
                cam->m_nCamMode != MODE_BEHIND_CAR &&
                cam->m_nCamMode != MODE_BEHIND_BOAT) {
                CamNew->carCamPreviousMode = cam->m_nCamMode;
            }
        };

        auto camControl = [](int, int) {
            TheCamera.m_bUseMouse3rdPerson = true;
            FrontEndMenuManager.m_nControlMethod = 0;
            TheCamera.m_f3rdPersonCHairMultX = settings.cameraCrosshairMultX;
            TheCamera.m_f3rdPersonCHairMultY = settings.cameraCrosshairMultY;

            TheCamera.CamControl();
        };
#ifdef GTA3
        plugin::patch::RedirectCall(0x46D500, (void(__fastcall*)(int, int))camControl);
#else
        plugin::patch::RedirectCall(0x46C694, (void(__fastcall*)(int, int))camControl);
#endif

#ifdef GTA3
        plugin::ThiscallEvent <plugin::AddressList<0x4EFE50, plugin::H_CALL>, plugin::PRIORITY_BEFORE, plugin::ArgPickN<CPed*, 0>, void(CPed*)> onProcessingPlayerControl;
#else
        plugin::ThiscallEvent <plugin::AddressList<0x53739F, plugin::H_CALL>, plugin::PRIORITY_BEFORE, plugin::ArgPickN<CPed*, 0>, void(CPed*)> onProcessingPlayerControl;
#endif
        onProcessingPlayerControl.before += [](CPed* ped) {
            CPlayerPed* playa = static_cast<CPlayerPed*>(ped);

#ifdef GTA3
            AdjustWeaponInfoForCrouch(playa);
#endif
            ProcessPlayerPedControl(playa);
            Find3rdPersonMouseTarget(playa);
        };

        onProcessingPlayerControl.after += [](CPed* ped) {
            CPlayerPed* playa = static_cast<CPlayerPed*>(ped);

#ifdef GTA3
            if (settings.moveWhileAiming && isAiming && !playa->bIsDucking) {
                const eWeaponType weaponType = playa->m_aWeapons[playa->m_nCurrentWeapon].m_eWeaponType;
                CWeaponInfo* info = CWeaponInfo::GetWeaponInfo(weaponType);
                if (info) {
                    if (CAnimBlendAssociation* fireAssoc = RpAnimBlendClumpGetAssociation(playa->m_pRwClump, info->m_nAnimToPlay))
                        StripLowerBodyNodes(playa, fireAssoc);
                }
                ApplyAimMovementSpeed(playa, info);
            }

            if (wantsToResetWeaponInfo)
                ResetWeaponInfo(playa);
#endif
        };

#ifdef GTAVC
        // Move while aiming and shooting (VC): keep leg strafe speed/state intact and strip lower-body weapon bones.
        auto onSetAttackMoveState = [](CPed* ped, int, eMoveState state) {
            if (settings.moveWhileAiming && ped == FindPlayerPed() && isAiming && !ped->bIsDucking) {
                CPad* pad = CPad::GetPad(0);
                if (pad && (pad->GetPedWalkLeftRight() != 0 || pad->GetPedWalkUpDown() != 0))
                    return;
            }
            ped->SetMoveState(state);
        };
        plugin::patch::RedirectCall(0x52D8F0, (void(__fastcall*)(CPed*, int, eMoveState))onSetAttackMoveState);

        static plugin::ThiscallEvent<plugin::AddressList<0x535A1E, plugin::H_CALL, 0x535A72, plugin::H_CALL>, plugin::PRIORITY_BEFORE, plugin::ArgPickN<CPlayerPed*, 0>, void(CPlayerPed*)> onSetRealMoveAnim;
        onSetRealMoveAnim += [](CPlayerPed* playa) {
            if (settings.moveWhileAiming && playa == FindPlayerPed() && isAiming && !playa->bIsDucking) {
                const eWeaponType weaponType = playa->m_aWeapons[playa->m_nCurrentWeapon].m_eWeaponType;
                ApplyAimMovementSpeed(playa, CWeaponInfo::GetWeaponInfo(weaponType));
            }
        };

        static plugin::ThiscallEvent<plugin::AddressList<0x537D77, plugin::H_CALL>, plugin::PRIORITY_AFTER, plugin::ArgPick2N<CPlayerPed*, 0, CPad*, 1>, void(CPlayerPed*, CPad*)> onProcessPlayerWeapon;
        onProcessPlayerWeapon += [](CPlayerPed* playa, CPad*) {
            if (settings.moveWhileAiming && playa == FindPlayerPed() && isAiming && !playa->bIsDucking) {
                if (CAnimBlendAssociation* fireAssoc = RpAnimBlendClumpGetAssociation(playa->m_pRwClump, ANIM_UNARMED_PUNCHR))
                    StripLowerBodyNodes(playa, fireAssoc);
            }
        };

        plugin::Events::pedRenderEvent.before += [](CPed* ped) {
            CompensateUpperBodyYaw(ped);
        };

        // Player attack hook (free aim 0x534C84/0x534CAB and lock-on 0x534BA8 paths):
        // fire the 3rd-person RPG, and stand up for weapons that cannot crouch-fire
        // (SetAttack silently aborts while ducking without bCrouchWhenShooting).
        auto onProcessWeaponAttack = [](CPed* ped, int, CEntity* target) {
            if (ped == FindPlayerPed()) {
                const eWeaponType weaponType = ped->m_aWeapons[ped->m_nCurrentWeapon].m_eWeaponType;
                if (settings.thirdPersonRPG && weaponType == WEAPONTYPE_ROCKETLAUNCHER) {
                    if (ped->bIsDucking) {
                        ped->ClearDuck(true);
                        ped->bCrouchWhenShooting = false;
                        wasCrouching = false;
                    }
                    FireThirdPersonRPG(static_cast<CPlayerPed*>(ped));
                    return;
                }

                CWeaponInfo* info = CWeaponInfo::GetWeaponInfo(weaponType);
                if (ped->bIsDucking && info && !info->m_bCrouchFire && !IsTypeMelee(ped)) {
                    ped->ClearDuck(true);
                    ped->bCrouchWhenShooting = false;
                    wasCrouching = false;
                }
            }
            ped->SetAttack(target);
        };
        plugin::patch::RedirectCall(0x534BA8, (void(__fastcall*)(CPed*, int, CEntity*))onProcessWeaponAttack);
        plugin::patch::RedirectCall(0x534C84, (void(__fastcall*)(CPed*, int, CEntity*))onProcessWeaponAttack);
        plugin::patch::RedirectCall(0x534CAB, (void(__fastcall*)(CPed*, int, CEntity*))onProcessWeaponAttack);
#endif

#ifdef GTA3
        plugin::patch::SetChar(0x50554C + 1, 0);
        plugin::patch::SetChar(0x505627 + 1, 0);
#else
        auto ss = [](int, int, int, int, int, int, int, int, int, int, int, int) {};
        plugin::patch::RedirectCall(0x557713, (void(__fastcall*)(int, int, int, int, int, int, int, int, int, int, int, int))ss);
        plugin::patch::RedirectCall(0x5577F7, (void(__fastcall*)(int, int, int, int, int, int, int, int, int, int, int, int))ss);
#endif
        plugin::Events::drawHudEvent += [] {
            DrawCrosshair();

            bool disableAutoAim = !pXboxPad->HasPadInHands() && !settings.forceAutoAim;
            if (!disableAutoAim)
                DrawAutoAimTarget();

            if (settings.showTriangleForMouseRecruit)
                DrawTriangleForMouseRecruitPed();
        };

        if (settings.lockOnTargetType > TARGET_DEFAULT) {
#ifdef GTA3
            plugin::patch::SetUChar(0x564D04 + 6, 0);
#else
            plugin::patch::SetUChar(0x5D5064 + 6, 0);
#endif
        }

        // Menu
#ifdef GTA3
        const CMenuScreen controllerSetup = {
            "FET_CTL", 41, 41, 41, 0, 0,
            MENUACTION_REDEFCTRL, "FET_RDK",  0, MENUPAGE_KEYBOARD_CONTROLS,
            MENUACTION_CHANGEMENU, "FET_AMS", 0, MENUPAGE_MOUSE_SETTINGS,
            MENUACTION_RESTOREDEF, "FET_DEF", 0, MENUPAGE_CONTROLLER_PC,
            MENUACTION_CHANGEMENU, "FEDS_TB", 0, MENUPAGE_NONE,
        };

        plugin::patch::Set(0x611930 + sizeof(CMenuScreen) * 35, controllerSetup);
#else
        const CMenuScreen controllerSetup = {
        "FET_CTL", MENUPAGE_OPTIONS, 0,
        {
            { MENUACTION_REDEFCTRL, "FEC_RED", 0, MENUPAGE_KEYBOARD_CONTROLS, 320, 150, 3 },
            { MENUACTION_CHANGEMENU,"FEC_MOU", 0, MENUPAGE_MOUSE_SETTINGS, 0, 0, 3 },
            { MENUACTION_RESTOREDEF, "FET_DEF", 0, MENUPAGE_CONTROLLER_PC, 0, 0, 3 },
            { MENUACTION_GOBACK, "FEDS_TB", 0, MENUPAGE_NONE, 0, 0, 3 },
        }
        };

        plugin::patch::Set(0x6D8B70 + sizeof(CMenuScreen) * MENUPAGE_CONTROLLER_PC, controllerSetup);
#endif

        // Weapon cycle
        auto processWeaponSwitch = [](CPlayerPed* ped, int, CPad* pad) {
            if (ped != FindPlayerPed())
                return;

            if (!isAiming)
                return ped->ProcessWeaponSwitch(pad);
        };

#ifdef GTA3
        plugin::patch::RedirectCall(0x4F0464, (void(__fastcall*)(CPlayerPed*, int, CPad*))processWeaponSwitch);
#else
        plugin::patch::RedirectCall(0x537DC9, (void(__fastcall*)(CPlayerPed*, int, CPad*))processWeaponSwitch);
#endif

        // Weapon smooth spray
        auto doWeaponSmoothSpray = [](CPlayerPed* ped, int) {
#ifdef GTA3
            if (ped->bIsDucking)
                return true;
            else
                return false;
#else
            if (ped->bIsDucking)
                return 0.00001f;
            else
                return -1.0f;
#endif
        };
#ifdef GTA3
        plugin::patch::RedirectCall(0x4F13CC, (bool(__fastcall*)(CPlayerPed*, int))doWeaponSmoothSpray);
#else
        plugin::patch::RedirectCall(0x535F4C, (float(__fastcall*)(CPlayerPed*, int))doWeaponSmoothSpray);
#endif

        // Point gun while ducking fix
#ifdef GTAVC
        plugin::ThiscallEvent <plugin::AddressList<0x53491B, plugin::H_CALL, 0x535326, plugin::H_CALL, 0x5355C6, plugin::H_CALL>, plugin::PRIORITY_AFTER, plugin::ArgPick3N<CPed*, 0, int, 1, __int16, 2>, void(CPed*, int, __int16)> onDucking;
        onDucking += [](CPed* ped, int, __int16) {
            if (ped != FindPlayerPed())
                return;

            const eWeaponType weaponType = ped->m_aWeapons[ped->m_nCurrentWeapon].m_eWeaponType;
            CWeaponInfo* info = CWeaponInfo::GetWeaponInfo(weaponType);

            if (!info->m_bCrouchFire && !IsTypeMelee(ped)) {
                ped->bCrouchWhenShooting = false;
                ped->RestorePreviousState();
            }
        };

        plugin::ThiscallEvent <plugin::AddressList<0x534968, plugin::H_CALL, 0x535355, plugin::H_CALL, 0x5355F5, plugin::H_CALL>, plugin::PRIORITY_AFTER, plugin::ArgPick2N<CPed*, 0, char, 1>, void(CPed*, char)> onClearDuck;
        onClearDuck += [](CPed* ped, char) {
            if (ped != FindPlayerPed())
                return;

            ped->ClearPointGunAt();
            wasCrouching = false;
        };

        // Duck while targetting fix
        plugin::ThiscallEvent <plugin::AddressList<0x534D64, plugin::H_CALL>, plugin::PRIORITY_AFTER, plugin::ArgPickN<CPlayerPed*, 0>, void(CPlayerPed*)> onFindingNewLockOnTarget;
        onFindingNewLockOnTarget += [](CPlayerPed* ped) {
            if (ped != FindPlayerPed())
                return;

            const eWeaponType weaponType = ped->m_aWeapons[ped->m_nCurrentWeapon].m_eWeaponType;
            CWeaponInfo* info = CWeaponInfo::GetWeaponInfo(weaponType);

            if ((!ped->bIsDucking || info->m_bCrouchFire)) {

            }
            else {
                ped->ClearPointGunAt();
                ped->ClearWeaponTarget();
            }
        };
#endif

        // Make 1st person cam mode point on the front
#ifdef GTA3
        plugin::ThiscallEvent <plugin::AddressList<0x4F1FDB, plugin::H_CALL>, plugin::PRIORITY_BEFORE, plugin::ArgPick4N<CCam*, 0, int, 1, int, 2, int, 3>, void(CCam*, int, int, int)> onSet1stPersonPlayerCamMode;
        plugin::patch::Nop(0x461B61, 10);
        plugin::patch::Nop(0x4624A2, 10);
#else
        plugin::ThiscallEvent <plugin::AddressList<0x534A60, plugin::H_CALL>, plugin::PRIORITY_BEFORE, plugin::ArgPick4N<CCam*, 0, int, 1, int, 2, int, 3>, void(CCam*, int, int, int)> onSet1stPersonPlayerCamMode;
        plugin::patch::Nop(0x47949C, 10);
        plugin::patch::Nop(0x47A289, 10);
#endif

        onSet1stPersonPlayerCamMode += [](CCam* cam, int, int, int) {
            if (TheCamera.m_asCams[TheCamera.m_nActiveCam].m_nCamMode == MODE_FOLLOW_PED) {
                CPlayerPed* playa = FindPlayerPed();
                float angle = CGeneral::LimitRadianAngle(-TheCamera.m_fOrientation);
                RotatePlayer(playa, angle, false);
            }
        };

#ifdef GTA3
        plugin::ThiscallEvent <plugin::AddressList<0x4F21B7, plugin::H_CALL>, plugin::PRIORITY_AFTER, plugin::ArgPickN<CPlayerPed*, 0>, void(CPlayerPed*)> onFindingLockOnTarget;
#else
        plugin::ThiscallEvent <plugin::AddressList<0x534D64, plugin::H_CALL>, plugin::PRIORITY_AFTER, plugin::ArgPickN<CPlayerPed*, 0>, void(CPlayerPed*)> onFindingLockOnTarget;
#endif
        onFindingLockOnTarget += [](CPlayerPed* ped) {
            bool disableAutoAim = !pXboxPad->HasPadInHands() && !settings.forceAutoAim;
            if (disableAutoAim ||
                (ped->m_pPointGunAt && !ped->m_pPointGunAt->GetIsOnScreenComplex()))
                ped->ClearWeaponTarget();
        };

#ifdef GTA3
        // Stories like aiming arm
        if (settings.storiesPointingArm)
            plugin::patch::SetFloat(0x5FA008, 0.0f);

        // Fix shooting while duck
        plugin::patch::Nop(0x4E67A4, 2);
        plugin::patch::Nop(0x4E6808, 2);

        plugin::patch::Set<BYTE>(0x4E6C65, 0xEB);
#else
        // Minigun cannon rotation fix
        plugin::patch::Nop(0x537454, 7);

        // Fix autoaim accuracy
        plugin::patch::Set<BYTE>(0x5D154C + 1, 0x85);

        // Stories like aiming arm
        if (settings.storiesPointingArm)
            plugin::patch::SetFloat(0x694720, 0.0f);
#endif

        // Fix aiming direction
        auto find3rdPersonCamTargetVector = [](CCamera* camera, int, float dist, CVector pos, CVector& source, CVector& target) {
            CCam* cam = &camera->m_asCams[camera->m_nActiveCam];

            if (CPad::GetPad(0)->GetLookBehindForPed()) {
                source = pos;

                CMatrix& mat = cam->m_pCamTargetEntity->GetMatrix();

                target = dist * mat.up + source;
                return false;
            }
            else {
                float camFov = (cam && cam->m_fFOV > 0.0f) ? cam->m_fFOV : CDraw::ms_fFOV;
                float fov = tan(camFov * 0.5f * (M_PI / 180.0f)) * (3.0f / 4.0f);
                float x = fov * (camera->m_f3rdPersonCHairMultX - 0.5f + camera->m_f3rdPersonCHairMultX - 0.5f) * GetAspectRatio();
                float y = fov * (0.5f - camera->m_f3rdPersonCHairMultY + 0.5f - camera->m_f3rdPersonCHairMultY);
                source = cam->m_vecSource;
                target = cam->m_vecFront;
                target += cam->m_vecUp * y;
                target += CrossProduct(cam->m_vecFront, cam->m_vecUp) * x;
                target.Normalize();
                source += DotProduct(pos - source, target) * target;
                target = dist * target + source;
                return true;
            }
        };
#ifdef GTA3
        plugin::patch::RedirectJump(0x46B580, (bool(__fastcall*)(CCamera*, int, float, CVector, CVector&, CVector&))find3rdPersonCamTargetVector);
#else
        plugin::patch::RedirectJump(0x46F890, (bool(__fastcall*)(CCamera*, int, float, CVector, CVector&, CVector&))find3rdPersonCamTargetVector);
#endif
    }

    static void RotatePlayer(CPed* ped, float angle, bool smooth) {
        if (ignoreRotation)
            return;

        if (smooth) {
            ped->m_fHeadingGoal = angle;
            ped->m_fHeadingCurrent = CGeneral::LimitRadianAngle(ped->m_fHeadingCurrent);
            float angle = ped->m_fHeadingGoal;

            if (ped->m_fHeadingCurrent - M_PI > ped->m_fHeadingGoal) {
                angle += 2 * M_PI;
            }
            else if (M_PI + ped->m_fHeadingCurrent < ped->m_fHeadingGoal) {
                angle -= 2 * M_PI;
            }

            ped->m_fHeadingCurrent += (angle - ped->m_fHeadingCurrent) * 0.02f;
        }
        else {
            ped->m_fHeadingCurrent = angle;
            ped->m_fHeadingGoal = angle;
#ifdef GTA3
            ped->m_matrix.SetRotateZOnly(ped->m_fHeadingCurrent);
#else
            ped->GetMatrix().SetRotateZOnly(ped->m_fHeadingCurrent);
#endif
        }
    }

    static void Clear() {
        isAiming = false;
        wasPointing = false;
        wasCrouching = false;
        ignoreRotation = false;
        forceRealMoveAnim = false;
        lastLockOnPos = {};
        timeLockOn = 0;
        lastLockOnColor = { 255, 255, 255, 255 };
        thirdPersonMouseTarget = NULL;

        switchTransitionSpeed = false;

        if (!CamNew)
            CamNew = std::make_unique<CCamNew>();

        CamNew->ResetPedCamState();
        CamNew->ResetCarCamState();

        short camMode = CamNew->cam ? CamNew->cam->m_nCamMode : static_cast<short>(MODE_FOLLOW_PED);
        previousCamMode = (camMode == MODE_AIMWEAPON) ? static_cast<short>(MODE_FOLLOW_PED) : camMode;
        previousHorAngle = CamNew->cam ? CamNew->cam->m_fHorizontalAngle : 0.0f;
        previousVerAngle = CamNew->cam ? CamNew->cam->m_fVerticalAngle : 0.0f;
        camUseCurrentAngle = false;

#ifdef GTA3
        wantsToResetWeaponInfo = false;
#endif

        savedCamMode = -1;
        savedCamFront = {};
        savedCamUp = {};
        savedCamVectors = false;
        isSwimming = false;
        rpgRecoilPitch = 0.0f;
        lastSpineCompFrame = 0;
    }

#ifdef GTAVC
    static bool GetWeaponExpectedRootYaw(CPed* ped, eWeaponType weaponType, float& outYaw) {
        if (weaponType == WEAPONTYPE_ROCKETLAUNCHER) {
            if (!settings.thirdPersonRPG)
                return false;
            outYaw = DegToRad(92.9f); // WALK_rocket Root (+80.5) + Spine (+12.4)
            return true;
        }

        CWeaponInfo* info = CWeaponInfo::GetWeaponInfo(weaponType);
        if (!info)
            return false;

        CAnimBlendAssociation* fireAnim = RpAnimBlendClumpGetAssociation(ped->m_pRwClump, ANIM_UNARMED_PUNCHR);
        float t30 = fireAnim ? clamp(fireAnim->m_fCurrentTime / 0.30f, 0.0f, 1.0f) : 1.0f;
        float t35 = fireAnim ? clamp(fireAnim->m_fCurrentTime / 0.35f, 0.0f, 1.0f) : 1.0f;

        // Expected total (Root Z yaw + Spine X yaw) matched by animation group so custom MVL weapons also align cleanly.
        switch (info->m_nAnimToPlay) {
            case ANIM_GROUP_RIFLE:
            case ANIM_GROUP_SHOTGUN:
            case ANIM_GROUP_M60:
                outYaw = DegToRad(77.0f + (25.8f - 77.0f) * t30);
                return true;
            case ANIM_GROUP_UZI:
                outYaw = DegToRad(77.0f + (23.8f - 77.0f) * t30);
                return true;
            case ANIM_GROUP_BUDDY:
                outYaw = DegToRad(77.0f + (38.5f - 77.0f) * t35);
                return true;
            case ANIM_GROUP_FLAME:
                outYaw = DegToRad(62.5f);
                return true;
            case ANIM_GROUP_PYTHON:
                outYaw = DegToRad(80.2f + (89.5f - 80.2f) * t30);
                return true;
            case ANIM_GROUP_COLT45:
            case ANIM_GROUP_TEC:
                outYaw = DegToRad(77.0f);
                return true;
            default:
                if ((info->m_bCanAim || info->m_bCanAimWithArm) && !info->m_bThrow && !info->m_b1stPerson && !IsTypeMelee(ped)) {
                    outYaw = info->m_bCanAimWithArm
                        ? DegToRad(77.0f)
                        : DegToRad(77.0f + (25.8f - 77.0f) * t30);
                    return true;
                }
                return false;
        }
    }

    static void CompensateUpperBodyYaw(CPed* ped) {
        if (!settings.moveWhileAiming || !isAiming || !ped || ped != FindPlayerPed() ||
            ped->bIsDucking || ped->m_bInVehicle || !ped->m_pRwClump)
            return;

        if (lastSpineCompFrame == CTimer::m_FrameCounter)
            return;

        const eWeaponType weaponType = ped->m_aWeapons[ped->m_nCurrentWeapon].m_eWeaponType;
        float expectedTotalYaw = 0.0f;
        if (!GetWeaponExpectedRootYaw(ped, weaponType, expectedTotalYaw))
            return;

        RwInt32 clumpOffset = *reinterpret_cast<RwInt32*>(0x978798);
        CAnimBlendClumpData* clumpData = *reinterpret_cast<CAnimBlendClumpData**>(reinterpret_cast<char*>(ped->m_pRwClump) + clumpOffset);
        if (!clumpData || !clumpData->m_pFrames)
            return;

        AnimBlendFrameData* rootFrame = nullptr;
        AnimBlendFrameData* spineFrame = nullptr;
        AnimBlendFrameData* spine1Frame = nullptr;

        for (int i = 0; i < clumpData->m_nNumFrames; ++i) {
            unsigned int boneId = clumpData->m_pFrames[i].m_nNodeId;
            if (boneId == 0)
                rootFrame = &clumpData->m_pFrames[i];
            else if (boneId == 2)
                spineFrame = &clumpData->m_pFrames[i];
            else if (boneId == 3)
                spine1Frame = &clumpData->m_pFrames[i];
        }

        if (!rootFrame || !spine1Frame || !rootFrame->m_pFrame || !spine1Frame->m_pFrame)
            return;

        const RtQuat qRoot = *reinterpret_cast<RtQuat*>(reinterpret_cast<char*>(rootFrame->m_pFrame) + 0x08);
        RtQuat* qSpine1 = reinterpret_cast<RtQuat*>(reinterpret_cast<char*>(spine1Frame->m_pFrame) + 0x08);

        float currRootYaw = 2.0f * atan2f(qRoot.imag.z, qRoot.real);
        float currSpineYaw = 0.0f;
        if (spineFrame && spineFrame->m_pFrame) {
            const RtQuat qSpine = *reinterpret_cast<RtQuat*>(reinterpret_cast<char*>(spineFrame->m_pFrame) + 0x08);
            currSpineYaw = 2.0f * atan2f(qSpine.imag.x, qSpine.real);
        }

        float yawDelta = expectedTotalYaw - (currRootYaw + currSpineYaw);
        while (yawDelta >= static_cast<float>(M_PI)) yawDelta -= 2.0f * static_cast<float>(M_PI);
        while (yawDelta < -static_cast<float>(M_PI)) yawDelta += 2.0f * static_cast<float>(M_PI);
        yawDelta = clamp(yawDelta, -DegToRad(95.0f), DegToRad(95.0f));

        if (fabsf(yawDelta) > 0.001f) {
            static const RwV3d axisYaw = { 1.0f, 0.0f, 0.0f };
            RtQuatRotate(qSpine1, &axisYaw, RadToDeg(yawDelta), rwCOMBINEPOSTCONCAT);
            lastSpineCompFrame = CTimer::m_FrameCounter;
            ped->UpdateRpHAnim();
        }
    }

    static void UpdateThirdPersonRPGAimPose(CPlayerPed* playa, bool active) {
        if (!playa || !playa->m_pRwClump)
            return;

        CAnimBlendAssociation* rpgAssoc = RpAnimBlendClumpGetAssociation(playa->m_pRwClump, ANIM_MAN_IDLE_ARMED);
        if (active) {
            if (!rpgAssoc) {
                rpgAssoc = CAnimManager::AddAnimation(playa->m_pRwClump, ANIM_GROUP_PLAYERROCKET, ANIM_PLAYERROCKET_WALK_ROCKET);
                if (rpgAssoc) {
                    rpgAssoc->m_nAnimId = ANIM_MAN_IDLE_ARMED; // Avoid clashing with SetRealMoveAnim IDs (0..4).
                    rpgAssoc->m_fBlendAmount = 0.0f;
                    rpgAssoc->m_fBlendDelta = 6.0f;
                    rpgAssoc->m_fSpeed = 0.0f;
                    rpgAssoc->m_fCurrentTime = 0.0f;
                    StripLowerBodyNodes(playa, rpgAssoc);
                }
            }
            else {
                rpgAssoc->m_fBlendDelta = 6.0f;
                rpgAssoc->m_fSpeed = 0.0f;
                rpgAssoc->m_fCurrentTime = 0.0f;
                rpgAssoc->m_nFlags &= ~ANIMATION_HASPARTIALBLEND;
                StripLowerBodyNodes(playa, rpgAssoc);
            }
        }
        else if (rpgAssoc) {
            rpgAssoc->m_fBlendDelta = -8.0f;
            rpgAssoc->m_nFlags |= ANIMATION_HASPARTIALBLEND;
        }
    }
#endif

    static void ApplyAimMovementSpeed(CPlayerPed* playa, CWeaponInfo* info) {
        CPad* pad = CPad::GetPad(0);
        bool wantSprint = settings.sprintWhileAiming && pad && pad->GetSprint() &&
            (pad->GetPedWalkLeftRight() != 0 || pad->GetPedWalkUpDown() != 0);
        if (wantSprint) {
            if (playa->m_fMoveSpeed > 1.0f)
                playa->m_eMoveState = PEDMOVE_SPRINT;
        }
        else if (settings.aimMovementSpeed == 0) {
            float maxWalkSpeed = (info && info->m_bHeavy) ? 0.85f : 0.99f;
            if (playa->m_fMoveSpeed > maxWalkSpeed)
                playa->m_fMoveSpeed = maxWalkSpeed;
            if (playa->m_eMoveState == PEDMOVE_SPRINT)
                playa->m_eMoveState = PEDMOVE_WALK;
        }
        else if (playa->m_eMoveState == PEDMOVE_SPRINT) {
            playa->m_eMoveState = PEDMOVE_RUN;
        }
    }

#ifdef GTA3
    static bool IsLowerBodyBoneName(const char* name) {
        if (!name || !name[0])
            return false;
        if (_stricmp(name, "Player") == 0 || _stricmp(name, "Root") == 0 ||
            _stricmp(name, "Pelvis") == 0 || _stricmp(name, "Waist") == 0 ||
            _stricmp(name, "Swaist") == 0)
            return true;
        char lower[32] = {};
        for (int i = 0; i < 31 && name[i]; ++i)
            lower[i] = static_cast<char>(tolower(static_cast<unsigned char>(name[i])));
        return strstr(lower, "thigh") != nullptr ||
               strstr(lower, "calf") != nullptr ||
               strstr(lower, "foot") != nullptr ||
               strstr(lower, "leg") != nullptr ||
               strstr(lower, "pelvis") != nullptr;
    }
#endif

    static void StripLowerBodyNodes(CPed* ped, CAnimBlendAssociation* assoc) {
        if (!ped || !ped->m_pRwClump || !assoc)
            return;

#ifdef GTAVC
        RwInt32 clumpOffset = *reinterpret_cast<RwInt32*>(0x978798);
        CAnimBlendClumpData* clumpData = *reinterpret_cast<CAnimBlendClumpData**>(reinterpret_cast<char*>(ped->m_pRwClump) + clumpOffset);
        if (!clumpData || !clumpData->m_pFrames || !assoc->m_pNodeArray)
            return;

        int count = std::min<int>(assoc->m_nNumBlendNodes, clumpData->m_nNumFrames);
        for (int i = 0; i < count; ++i) {
            unsigned int boneId = clumpData->m_pFrames[i].m_nNodeId;
            if (boneId == 0 || boneId == 1 || boneId == 2 ||
                boneId == 41 || boneId == 42 || boneId == 43 ||
                boneId == 51 || boneId == 52 || boneId == 53) {
                // CAnimBlendNode stride is 0x1C, m_pAnimBlendSequence is at +0x14.
                *reinterpret_cast<void**>(reinterpret_cast<char*>(assoc->m_pNodeArray) + i * 0x1C + 0x14) = nullptr;
            }
        }
        assoc->m_nFlags |= ANIMATION_PARTIAL;
        assoc->m_nFlags &= ~(ANIMATION_MOVEMENT | ANIMATION_FLAG800);
#else
        if (!assoc->m_pAnimBlendNodeArray)
            return;

        CAnimBlendClumpData* clumpData = *RWPLUGINOFFSET(CAnimBlendClumpData*, ped->m_pRwClump, ClumpOffset);
        for (int i = 0; i < assoc->m_nNumBlendNodes; ++i) {
            CAnimBlendNode& node = assoc->m_pAnimBlendNodeArray[i];
            bool strip = false;
            if (clumpData && clumpData->m_pFrames && i < clumpData->m_nNumFrames) {
                AnimBlendFrameData* frame = &clumpData->m_pFrames[i];
                if (i == 0 ||
                    frame == ped->m_apFrames[LOWER_LEG_L] ||
                    frame == ped->m_apFrames[UPPER_LEG_L] ||
                    frame == ped->m_apFrames[UPPER_LEG_R] ||
                    frame == ped->m_apFrames[FOOT_L] ||
                    frame == ped->m_apFrames[FOOT_R] ||
                    frame == ped->m_apFrames[LOWER_LEG_R]) {
                    strip = true;
                }
            }
            if (!strip && node.m_pAnimBlendSequence)
                strip = IsLowerBodyBoneName(node.m_pAnimBlendSequence->szName);

            if (strip)
                node.m_pAnimBlendSequence = nullptr;
        }
        assoc->m_nFlags |= ASSOC_PARTIAL;
        assoc->m_nFlags &= ~ASSOC_MOVEMENT;
#endif
    }

    static CVector SetThirdPersonRPGCamVectors(CPlayerPed* playa, CCam* cam, CVector* outMuzzleTip = nullptr, CVector* outRearExhaust = nullptr) {
        CWeaponInfo* info = CWeaponInfo::GetWeaponInfo(WEAPONTYPE_ROCKETLAUNCHER);
        CVector handPos = playa->GetPosition() + CVector(0.0f, 0.0f, 0.55f);
#ifdef GTAVC
        if (playa->m_pRwClump) {
            RpHAnimHierarchy* hier = plugin::CallAndReturn<RpHAnimHierarchy*, 0x57F250, RpClump*>(playa->m_pRwClump);
            if (hier) {
                int idx = RpHAnimIDGetIndex(hier, 24); // R Hand bone
                if (idx >= 0) {
                    if (RwMatrix* mats = RpHAnimHierarchyGetMatrixArray(hier))
                        handPos = CVector(mats[idx].pos.x, mats[idx].pos.y, mats[idx].pos.z);
                }
            }
        }
#endif

        CVector aimDir = playa->GetMatrix().up;
        if (isAiming && playa->m_bHasLockOnTarget && playa->m_pPointGunAt) {
            CVector targetPt = playa->m_pPointGunAt->GetPosition();
            if (playa->m_pPointGunAt->m_nType == ENTITY_TYPE_PED)
                targetPt.z += 0.25f;
            aimDir = targetPt - handPos;
        }
        else if (isAiming && cam && info) {
            CVector src, dst;
            TheCamera.Find3rdPersonCamTargetVector(info->m_fRange, cam->m_vecSource, src, dst);
            CColPoint colPoint = {};
            CEntity* hitEntity = nullptr;
            CWorld::pIgnoreEntity = playa;
            bool hit = CWorld::ProcessLineOfSight(src, dst, colPoint, hitEntity, true, true, true, true, true, false, false
#ifdef GTAVC
                , false
#endif
            );
            CWorld::pIgnoreEntity = nullptr;
            CVector targetPt = hit ? colPoint.m_vecPoint : dst;
            aimDir = targetPt - handPos;
        }

        if (aimDir.Magnitude() < 0.001f)
            aimDir = cam ? cam->m_vecFront : CVector(0.0f, 1.0f, 0.0f);
        aimDir.Normalize();

        if (cam) {
            cam->m_nCamMode = MODE_ROCKET_LAUNCHER;
            cam->m_vecFront = aimDir;
            CVector right = CrossProduct(aimDir, CVector(0.0f, 0.0f, 1.0f));
            if (right.Magnitude() < 0.001f)
                right = CVector(1.0f, 0.0f, 0.0f);
            right.Normalize();
            cam->m_vecUp = CrossProduct(right, aimDir);
        }

        CVector muzzleTip = handPos + aimDir * 0.65f + CVector(0.0f, 0.0f, 0.10f);
        CVector rearExhaust = handPos - aimDir * 0.55f + CVector(0.0f, 0.0f, 0.05f);
        if (outMuzzleTip)
            *outMuzzleTip = muzzleTip;
        if (outRearExhaust)
            *outRearExhaust = rearExhaust;

        // FireProjectile adds 1.0 * cam->m_vecFront to firePos, so offset back cleanly to spawn near muzzleTip.
        return muzzleTip - aimDir * 0.65f;
    }

    static void FireThirdPersonRPG(CPlayerPed* playa) {
        if (!playa)
            return;

        CWeapon& weapon = playa->m_aWeapons[playa->m_nCurrentWeapon];
        if (weapon.m_eWeaponType != WEAPONTYPE_ROCKETLAUNCHER || !weapon.HasWeaponAmmoToBeUsed())
            return;

        if (weapon.m_eWeaponState != WEAPONSTATE_READY && weapon.m_eWeaponState != WEAPONSTATE_FIRING)
            return;

        CCam* cam = &TheCamera.m_asCams[TheCamera.m_nActiveCam];
        short oldMode = cam->m_nCamMode;
        CVector oldFront = cam->m_vecFront;
        CVector oldUp = cam->m_vecUp;

        CVector muzzleTip, rearExhaust;
        CVector firePos = SetThirdPersonRPGCamVectors(playa, cam, &muzzleTip, &rearExhaust);
        CVector aimDir = cam->m_vecFront;
        bool fired = weapon.Fire(playa, &firePos);

        cam->m_nCamMode = oldMode;
        cam->m_vecFront = oldFront;
        cam->m_vecUp = oldUp;

        if (fired) {
            rpgRecoilPitch = DegToRad(14.0f);
            TheCamera.CamShake(0.22f, muzzleTip.x, muzzleTip.y, muzzleTip.z);
#ifdef GTAVC
            CParticle::AddParticle(PARTICLE_GUNFLASH, muzzleTip, aimDir * 0.15f, nullptr, 0.45f, 0, 0, 0, 0);
            CParticle::AddParticle(PARTICLE_GUNSMOKE2, muzzleTip, aimDir * 0.2f, nullptr, 0.35f, 0, 0, 0, 0);
            CParticle::AddParticle(PARTICLE_EXHAUST_FUMES, rearExhaust, aimDir * -0.25f, nullptr, 0.45f, 0, 0, 0, 0);
#endif
        }
    }

    static bool IsAbleToAim(CPed* ped) {
        ePedState s = ped->m_ePedState;
        eMoveState m = ped->m_eMoveState;
        const eWeaponType weaponType = ped->m_aWeapons[ped->m_nCurrentWeapon].m_eWeaponType;
        CWeaponInfo* info = CWeaponInfo::GetWeaponInfo(weaponType);

        if (weaponType == WEAPONTYPE_UNARMED
#ifdef GTAVC
            || weaponType == WEAPONTYPE_BRASSKNUCKLE
#endif
            )
            return false;

        if (settings.thirdPersonRPG && weaponType == WEAPONTYPE_ROCKETLAUNCHER && ped->bIsDucking)
            return false;

        switch (s) {
            case PEDSTATE_NONE:
            case PEDSTATE_IDLE:
            case PEDSTATE_FLEE_POSITION:
            case PEDSTATE_FLEE_ENTITY:
            case PEDSTATE_ATTACK:
            case PEDSTATE_FIGHT:
            case PEDSTATE_AIMGUN:
                return (m != PEDMOVE_SPRINT || (settings.moveWhileAiming && settings.sprintWhileAiming)) && ped->IsPedInControl()
#ifdef GTAVC
                    && (!ped->bIsDucking || info->m_bCrouchFire)
#endif
                    ;
            default:
                return false;
        }
    }

    static bool IsType1stPerson(CPed* ped) {
        const eWeaponType weaponType = ped->m_aWeapons[ped->m_nCurrentWeapon].m_eWeaponType;
        CWeaponInfo* info = CWeaponInfo::GetWeaponInfo(weaponType);

        if (settings.thirdPersonRPG && weaponType == WEAPONTYPE_ROCKETLAUNCHER)
            return false;

        switch (weaponType) {
            case WEAPONTYPE_SNIPERRIFLE:
            case WEAPONTYPE_ROCKETLAUNCHER:
#ifdef GTAVC
            case WEAPONTYPE_LASERSCOPE:
#endif
                return true;
        };

        return !info->m_bCanAim && !info->m_bCanAimWithArm && info->m_b1stPerson;
    }

    static bool IsWeaponPossiblyCompatible(CPed* ped) {
        const eWeaponType weaponType = ped->m_aWeapons[ped->m_nCurrentWeapon].m_eWeaponType;
        CWeaponInfo* info = CWeaponInfo::GetWeaponInfo(weaponType);

        if (weaponType == WEAPONTYPE_UNARMED
#ifdef GTAVC
            || weaponType == WEAPONTYPE_BRASSKNUCKLE
#endif
            )
            return false;

        if (settings.thirdPersonRPG && weaponType == WEAPONTYPE_ROCKETLAUNCHER)
            return !ped->bIsDucking;

        switch (weaponType) {
            case WEAPONTYPE_FLAMETHROWER:
#ifndef GTA3
            case WEAPONTYPE_MINIGUN:
#endif
                if (ped->bIsDucking)
                    info->m_bCanAim = false;
                else
                    info->m_bCanAim = true;
                break;
        }

        return (info->m_bCanAim || info->m_bCanAimWithArm) && !info->m_bThrow && !info->m_b1stPerson;
    }

#ifdef GTA3
    static bool CanDuckWithThisWeapon(eWeaponType weapon) {
        switch (weapon) {
            case WEAPONTYPE_COLT45:
            case WEAPONTYPE_UZI:
            case WEAPONTYPE_AK47:
            case WEAPONTYPE_M16:
                return true;
            default:
                return false;
        }
    }
#endif

    static bool IsTypeMelee(CPed* ped) {
        const eWeaponType weaponType = ped->m_aWeapons[ped->m_nCurrentWeapon].m_eWeaponType;

        if (weaponType == WEAPONTYPE_UNARMED
#ifdef GTAVC
            || weaponType == WEAPONTYPE_BRASSKNUCKLE
#endif
            )
            return true;

        if (settings.thirdPersonRPG && weaponType == WEAPONTYPE_ROCKETLAUNCHER)
            return false;

#ifdef GTA3
        switch (weaponType) {
            case WEAPONTYPE_UNARMED:
            case WEAPONTYPE_BASEBALLBAT:
            case WEAPONTYPE_MOLOTOV:
            case WEAPONTYPE_GRENADE:
            case WEAPONTYPE_DETONATOR:
                return true;
        }
#else
        CWeaponInfo* info = CWeaponInfo::GetWeaponInfo(weaponType);
        return !info->m_bCanAim && !info->m_bCanAimWithArm;
#endif

        return false;
    }

    static bool IsTypeTwoHanded(CPed* ped) {
        const eWeaponType weaponType = ped->m_aWeapons[ped->m_nCurrentWeapon].m_eWeaponType;
        CWeaponInfo* info = CWeaponInfo::GetWeaponInfo(weaponType);

        if (weaponType == WEAPONTYPE_UNARMED
#ifdef GTAVC
            || weaponType == WEAPONTYPE_BRASSKNUCKLE
#endif
            )
            return false;

        if (settings.thirdPersonRPG && weaponType == WEAPONTYPE_ROCKETLAUNCHER)
            return !ped->bIsDucking;

        switch (weaponType) {
            case WEAPONTYPE_FLAMETHROWER:
#ifndef GTA3
            case WEAPONTYPE_MINIGUN:
#endif
                if (ped->bIsDucking)
                    info->m_bCanAim = false;
                else
                    info->m_bCanAim = true;
                break;
        }

        return (info->m_bCanAim || info->m_bHeavy) && !info->m_bCanAimWithArm && !info->m_b1stPerson;
    }

    static void DrawCrosshair() {
        CCam cam = TheCamera.m_asCams[TheCamera.m_nActiveCam];
        CPlayerPed* playa = FindPlayerPed();
        CPad* pad = CPad::GetPad(0);

        if (cam.m_nCamMode != MODE_AIMWEAPON)
            return;

        if (TheCamera.m_nTransitionState != 0)
            return;

        RwRenderStateSet(rwRENDERSTATEVERTEXALPHAENABLE, reinterpret_cast<void*>(TRUE));
        RwRenderStateSet(rwRENDERSTATESRCBLEND, reinterpret_cast<void*>(rwBLENDSRCALPHA));
        RwRenderStateSet(rwRENDERSTATEDESTBLEND, reinterpret_cast<void*>(rwBLENDINVSRCALPHA));
        RwRenderStateSet(rwRENDERSTATEFOGENABLE, reinterpret_cast<void*>(FALSE));
        RwRenderStateSet(rwRENDERSTATEZWRITEENABLE, reinterpret_cast<void*>(FALSE));
        RwRenderStateSet(rwRENDERSTATEZTESTENABLE, reinterpret_cast<void*>(FALSE));

        if (playa) {
            const eWeaponType weaponType = playa->m_aWeapons[playa->m_nCurrentWeapon].m_eWeaponType;
            char mode = cam.m_nCamMode;
            float x = RsGlobal.screenWidth * TheCamera.m_f3rdPersonCHairMultX;
            float y = RsGlobal.screenHeight * TheCamera.m_f3rdPersonCHairMultY;
            CWeaponInfo* info = CWeaponInfo::GetWeaponInfo(weaponType);
            eWeaponState state = playa->m_aWeapons[playa->m_nCurrentWeapon].m_eWeaponState;

            CSprite2d* crosshair = &CHud::Sprites[HUD_SITEM16];
            if (crosshair) {
                if (isAiming) {
                    if (!playa->m_bInVehicle && (mode == MODE_FOLLOW_PED || mode == MODE_AIMWEAPON) && !pad->DisablePlayerControls) {
                        if (!playa->m_bHasLockOnTarget && IsWeaponPossiblyCompatible(playa))
                            crosshair->Draw(CRect(x - ScaleX(14.0f), y - ScaleY(14.0f), x + ScaleX(14.0f), y + ScaleY(14.0f)), CRGBA(255, 255, 255, 255));
                    }
                }
            }
        }
    }

    static void DrawAutoAimTarget() {
        if (settings.lockOnTargetType == TARGET_DEFAULT)
            return;

        RwRenderStateSet(rwRENDERSTATEVERTEXALPHAENABLE, reinterpret_cast<void*>(TRUE));
        RwRenderStateSet(rwRENDERSTATESRCBLEND, reinterpret_cast<void*>(rwBLENDSRCALPHA));
        RwRenderStateSet(rwRENDERSTATEDESTBLEND, reinterpret_cast<void*>(rwBLENDINVSRCALPHA));
        RwRenderStateSet(rwRENDERSTATEFOGENABLE, reinterpret_cast<void*>(FALSE));
        RwRenderStateSet(rwRENDERSTATEZWRITEENABLE, reinterpret_cast<void*>(FALSE));
        RwRenderStateSet(rwRENDERSTATEZTESTENABLE, reinterpret_cast<void*>(FALSE));

        CPlayerPed* playa = FindPlayerPed();

        if (playa) {
            CEntity* e = playa->m_pPointGunAt;
            CRGBA col = { 0, 255, 0, 255 };
            int targetMode = 0;

            if (e) {
                lastLockOnPos.x = e->GetPosition().x;
                lastLockOnPos.y = e->GetPosition().y;
                lastLockOnPos.z = e->GetPosition().z;

                if (e->m_nType == ENTITY_TYPE_PED) {
                    CPed* ep = static_cast<CPed*>(e);

                    if (ep) {
                        ep->m_PedIK.GetComponentPosition(lastLockOnPos, 1);

                        float health = ep->m_fHealth / 100.0f;

                        if (settings.lockOnTargetType == TARGET_SA)
                            col = CRGBA((1.0f - health) * 255, health * 255, 0, 255);
                        else
                            col = CRGBA(0, health * 255, 0, 255);

                        if (health <= 0.0f)
                            col = CRGBA(0, 0, 0, 255);
                    }
                }

                lastLockOnPos.z += 0.25f;

                if (playa->m_bHasLockOnTarget && e) {
                    targetMode = 1;
                    timeLockOn = 250 + CTimer::m_snTimeInMilliseconds;
                    lastLockOnColor = col;
                }
            }

            RwV3d in = lastLockOnPos;
            RwV3d out;
            float w, h;
            float rotMult = 0.5f;
            float dist = 1.0f;

            if (timeLockOn > CTimer::m_snTimeInMilliseconds) {
                if (CSprite::CalcScreenCoors(in, &out, &w, &h, false)) {
                    switch (settings.lockOnTargetType) {
                        case TARGET_SA:
                            dist = (w / 128.0f) * static_cast<float>((timeLockOn / (250 + CTimer::m_snTimeInMilliseconds)));
                            if (targetMode == 0) {
                                rotMult = 3.0f;
                            }
                            DrawSATarget(out.x, out.y, dist, rotMult, lastLockOnColor);
                            break;
                        case TARGET_LCS:
                            dist = w / 128.0f;
                            col.a = 150;
                            if (targetMode == 1)
                                DrawLCSTarget(out.x, out.y, dist, col);
                            break;
                    }
                }
            }
            else {
                lastLockOnColor = col;
            }
        }
    }

    static void DrawTriangleForMouseRecruitPed() {
        if (TheCamera.m_nTransitionState != 0)
            return;

        RwRenderStateSet(rwRENDERSTATEVERTEXALPHAENABLE, reinterpret_cast<void*>(TRUE));
        RwRenderStateSet(rwRENDERSTATESRCBLEND, reinterpret_cast<void*>(rwBLENDSRCALPHA));
        RwRenderStateSet(rwRENDERSTATEDESTBLEND, reinterpret_cast<void*>(rwBLENDINVSRCALPHA));
        RwRenderStateSet(rwRENDERSTATEFOGENABLE, reinterpret_cast<void*>(FALSE));
        RwRenderStateSet(rwRENDERSTATEZWRITEENABLE, reinterpret_cast<void*>(FALSE));
        RwRenderStateSet(rwRENDERSTATEZTESTENABLE, reinterpret_cast<void*>(FALSE));

        CPlayerPed* playa = FindPlayerPed();

        if (playa) {
            if (thirdPersonMouseTarget && playa->OurPedCanSeeThisOne(thirdPersonMouseTarget
#ifdef GTAVC
                , true
#endif
                )) {
                RwV3d in;
                RwV3d out;
                float w, h;

                in.x = thirdPersonMouseTarget->GetPosition().x;
                in.y = thirdPersonMouseTarget->GetPosition().y;
                in.z = thirdPersonMouseTarget->GetPosition().z;
                thirdPersonMouseTarget->m_PedIK.GetComponentPosition(in, 1);
                in.z += 1.0f;

                float health = thirdPersonMouseTarget->m_fHealth / 100.0f;
                CRGBA col = CRGBA((1.0f - health) * 255, health * 255, 0, 150);

                if (health <= 0.0f)
                    col = CRGBA(0, 0, 0, 255);

                if (CSprite::CalcScreenCoors(in, &out, &w, &h, false)) {
                    DrawSATriangleForMouseRecruit(out.x, out.y, w / 128.0f, col);
                }
            }
        }
    }

    static void ClearWeaponTarget(CPlayerPed* ped) {
        ped->m_bHasLockOnTarget = false;
        ped->m_pPointGunAt = NULL;
        TheCamera.ClearPlayerWeaponMode();
        gCrossHair.ClearCrossHair();
    }

    static inline std::string controlKeysStrings[62] = {
        "ESC",
        "F1",
        "F2",
        "F3",
        "F4",
        "F5",
        "F6",
        "F7",
        "F8",
        "F9",
        "F10",
        "F11",
        "F12",
        "INS",
        "DEL",
        "HOME",
        "END",
        "PGUP",
        "PGDN",
        "UP",
        "DOWN",
        "LEFT",
        "RIGHT",
        "DIVIDE",
        "TIMES",
        "PLUS",
        "MINUS",
        "PADDEL",
        "PADEND",
        "PADDOWN",
        "PADPGDN",
        "PADLEFT",
        "PAD5",
        "NUMLOCK",
        "PADRIGHT",
        "PADHOME",
        "PADUP",
        "PADPGUP",
        "PADINS",
        "PADENTER",
        "SCROLL",
        "PAUSE",
        "BACKSP",
        "TAB",
        "CAPSLK",
        "ENTER",
        "LSHIFT",
        "RSHIFT",
        "SHIFT",
        "LCTRL",
        "RCTRL",
        "LALT",
        "RALT",
        "LWIN",
        "RWIN",
        "APPS",
        "NULL"
    };

    static int32_t StringToKey(std::string str) {
        int32_t key = str[0];

        if (str[0] && str[1] != '\0') {
            if (!str.compare("SPACE"))
                return rsSPACE;

            for (int i = 0; i < arraySize(controlKeysStrings); i++) {
                if (!str.compare(controlKeysStrings[i])) {
                    key = i + rsESC;
                    break;
                }
            }
        }

        return key;
    }

    static bool GetKeyDown(int32_t key, bool old = false) {
        CPad* pad = CPad::GetPad(0);
        CKeyboardState* keyState = NULL;

        if (old)
            keyState = &pad->OldKeyState;
        else
            keyState = &pad->NewKeyState;

        if (key < 255) {
            if (keyState->standardKeys[key])
                return true;
        }

        for (int32_t i = 0; i < 12; i++) {
            if (i + rsF1 == key) {
                if (keyState->FKeys[i])
                    return true;
            }
        }

        switch (key) {
            case rsESC:
                if (keyState->esc)
                    return true;
                break;
            case rsINS:
                if (keyState->insert)
                    return true;
                break;
            case rsDEL:
                if (keyState->del)
                    return true;
                break;
            case rsHOME:
                if (keyState->home)
                    return true;
                break;
            case rsEND:
                if (keyState->end)
                    return true;
                break;
            case rsPGUP:
                if (keyState->pgup)
                    return true;
                break;
            case rsPGDN:
                if (keyState->pgdn)
                    return true;
                break;
            case rsUP:
                if (keyState->up)
                    return true;
                break;
            case rsDOWN:
                if (keyState->down)
                    return true;
                break;
            case rsLEFT:
                if (keyState->left)
                    return true;
                break;
            case rsRIGHT:
                if (keyState->right)
                    return true;
                break;
            case rsSCROLL:
                if (keyState->scroll)
                    return true;
                break;
            case rsPAUSE:
                if (keyState->pause)
                    return true;
                break;
            case rsNUMLOCK:
                if (keyState->numlock)
                    return true;
                break;
            case rsDIVIDE:
                if (keyState->div)
                    return true;
                break;
            case rsTIMES:
                if (keyState->mul)
                    return true;
                break;
            case rsMINUS:
                if (keyState->sub)
                    return true;
                break;
            case rsPLUS:
                if (keyState->add)
                    return true;
                break;
            case rsPADENTER:
                if (keyState->enter)
                    return true;
                break;
            case rsPADDEL:
                if (keyState->decimal)
                    return true;
                break;
            case rsPADEND:
                if (keyState->num1)
                    return true;
                break;
            case rsPADDOWN:
                if (keyState->num2)
                    return true;
                break;
            case rsPADPGDN:
                if (keyState->num3)
                    return true;
                break;
            case rsPADLEFT:
                if (keyState->num4)
                    return true;
                break;
            case rsPAD5:
                if (keyState->num5)
                    return true;
                break;
            case rsPADRIGHT:
                if (keyState->num6)
                    return true;
                break;
            case rsPADHOME:
                if (keyState->num7)
                    return true;
                break;
            case rsPADUP:
                if (keyState->num8)
                    return true;
                break;
            case rsPADPGUP:
                if (keyState->num9)
                    return true;
                break;
            case rsPADINS:
                if (keyState->num0)
                    return true;
                break;
            case rsBACKSP:
                if (keyState->back)
                    return true;
                break;
            case rsTAB:
                if (keyState->tab)
                    return true;
                break;
            case rsCAPSLK:
                if (keyState->capslock)
                    return true;
                break;
            case rsENTER:
                if (keyState->extenter)
                    return true;
                break;
            case rsLSHIFT:
                if (keyState->lshift)
                    return true;
                break;
            case rsSHIFT:
                if (keyState->shift)
                    return true;
                break;
            case rsRSHIFT:
                if (keyState->rshift)
                    return true;
                break;
            case rsLCTRL:
                if (keyState->lctrl)
                    return true;
                break;
            case rsRCTRL:
                if (keyState->rctrl)
                    return true;
                break;
            case rsLALT:
                if (keyState->lmenu)
                    return true;
                break;
            case rsRALT:
                if (keyState->rmenu)
                    return true;
                break;
            case rsLWIN:
                if (keyState->lwin)
                    return true;
                break;
            case rsRWIN:
                if (keyState->rwin)
                    return true;
                break;
            case rsAPPS:
                if (keyState->apps)
                    return true;
                break;
            default:
                break;
        }

        return false;
    }

    static bool WalkKeyDown() {
        if (CPad::GetPad(0)->DisablePlayerControls)
            return false;

        return GetKeyDown(StringToKey(settings.walkKey));
    }

    static void ProcessPlayerPedControl(CPlayerPed* playa) {
        CPad* pad = CPad::GetPad(0);
        CCam& cam = TheCamera.m_asCams[TheCamera.m_nActiveCam];
        short mode = cam.m_nCamMode;
        float front = CGeneral::LimitRadianAngle(-TheCamera.m_fOrientation);
        float height = Find3rdPersonQuickAimPitch(TheCamera.m_f3rdPersonCHairMultY);
        CWeapon& currentWeapon = playa->m_aWeapons[playa->m_nCurrentWeapon];
        eWeaponType weaponType = currentWeapon.m_eWeaponType;
        CWeaponInfo* info = CWeaponInfo::GetWeaponInfo(weaponType);
        const bool hasPadInHands = pXboxPad->HasPadInHands();

        if (WalkKeyDown()) {
            playa->m_fMoveSpeed = 0.0f;
        }

        if (rpgRecoilPitch > 0.001f) {
            rpgRecoilPitch = std::max(0.0f, rpgRecoilPitch - DegToRad(45.0f) * (CTimer::ms_fTimeStep / 50.0f));
        }
        else {
            rpgRecoilPitch = 0.0f;
        }

        isAiming = false;
        ignoreRotation = false;

        auto restoreAimCam = [&]() {
            if (mode == MODE_AIMWEAPON && !pad->DisablePlayerControls && playa->IsPedInControl()) {
                short targetMode = (previousCamMode == MODE_AIMWEAPON || previousCamMode == MODE_NONE)
                    ? static_cast<short>(MODE_FOLLOW_PED)
                    : previousCamMode;
                TheCamera.TakeControl(FindPlayerPed(), targetMode, 1, 0);
                TheCamera.m_bLookingAtPlayer = true;
                switchTransitionSpeed = true;
                previousHorAngle = cam.m_fHorizontalAngle;
                previousVerAngle = cam.m_fVerticalAngle;
                previousCamMode = targetMode;
            }
        };

#ifdef GTA3
        if (settings.thirdPersonRPG && weaponType == WEAPONTYPE_ROCKETLAUNCHER &&
            (mode == MODE_ROCKET_LAUNCHER || playa->m_ePedState == PEDSTATE_ROCKET_MODE)) {
            TheCamera.ClearPlayerWeaponMode();
            if (playa->m_ePedState == PEDSTATE_ROCKET_MODE)
                playa->RestorePreviousState();
            mode = TheCamera.m_asCams[TheCamera.m_nActiveCam].m_nCamMode;
        }
#endif

        if (IsType1stPerson(playa)) {
#ifdef GTAVC
            UpdateThirdPersonRPGAimPose(playa, false);
#endif
            if (wasPointing) {
                playa->ClearPointGunAt();
                playa->ClearWeaponTarget();
                wasPointing = false;
                wasCrouching = false;
            }
            restoreAimCam();
            return;
        }

#ifdef GTAVC
        if (playa->bIsDucking && info) {
            if (info->m_bCrouchFire || IsTypeMelee(playa)) {
                playa->bCrouchWhenShooting = true;
            }
            else {
                playa->bCrouchWhenShooting = false;
            }
        }

        if (playa->bIsDucking && !pad->DisablePlayerControls && pad->GetTarget() &&
            !IsTypeMelee(playa) && !IsType1stPerson(playa) && info && !info->m_bCrouchFire) {
            playa->ClearDuck(true);
            playa->bCrouchWhenShooting = false;
            wasCrouching = false;
        }
#endif

        if (!pad->DisablePlayerControls && IsAbleToAim(playa) &&
#ifdef GTA3
        (!playa->bIsDucking || CanDuckWithThisWeapon(weaponType)) &&
#endif
            pad->GetTarget() && (TheCamera.GetLookDirection() != 0) && IsWeaponPossiblyCompatible(playa) && (mode == MODE_FOLLOW_PED || mode == MODE_AIMWEAPON)
            && currentWeapon.HasWeaponAmmoToBeUsed() && !pad->JumpJustDown() &&
            (!pad->GetSprint() || (settings.moveWhileAiming && settings.sprintWhileAiming))) {
            isAiming = true;
            if (mode != MODE_AIMWEAPON && playa->IsPedInControl() && TheCamera.m_nTransitionState == 0) {
                TheCamera.TakeControl(FindPlayerPed(), MODE_AIMWEAPON, 1, 0);
                TheCamera.m_bLookingAtPlayer = false;
                switchTransitionSpeed = true;
                previousHorAngle = cam.m_fHorizontalAngle;
                previousVerAngle = cam.m_fVerticalAngle;

                previousCamMode = (mode == MODE_AIMWEAPON) ? static_cast<short>(MODE_FOLLOW_PED) : mode;
            }

            CEntity* p = playa->m_pPointGunAt;
            float mouseX = pad->NewMouseControllerState.x;
            float mouseY = pad->NewMouseControllerState.y;
            bool disableAutoAim = !hasPadInHands && !settings.forceAutoAim;

            if (!disableAutoAim) {
                if (playa->m_bHasLockOnTarget && p) {
                    CVector diff = p->GetPosition() - playa->GetPosition();
                    front = CGeneral::GetATanOfXY(diff.x, diff.y) - M_PI_2;

                    RwV3d out;
                    RwV3d in;
                    in.x = p->GetPosition().x;
                    in.y = p->GetPosition().y;
                    in.z = p->GetPosition().z;

                    if (p->m_nType == ENTITY_TYPE_PED) {
                        CPed* ep = static_cast<CPed*>(p);
                        ep->m_PedIK.GetComponentPosition(in, 1);
                        in.z += 0.25f;
                    }

                    if (CSprite::CalcScreenCoors(in, &out, &in.x, &in.y, false)) {
                        height = Find3rdPersonQuickAimPitch(out.y / SCREEN_HEIGHT);
                    }

                    bool transitionDone = true;
                    if (TheCamera.m_nTransitionState != 0)
                        transitionDone = false;

                    if ((transitionDone && ((pXboxPad->HasPadInHands() &&
                        (pad->Mode == 4 ? pad->NewState.LeftShoulder2 < 254 : (pad->LookAroundLeftRight() || pad->LookAroundUpDown()))) || (abs(mouseX) > 1.0f || abs(mouseY) > 1.0f))) ||
                        diff.Magnitude() < 0.5f)
                        ClearWeaponTarget(playa);
                }
                else {
                    if (/*!pad->SecondaryFireJustDown() && */(pad->Mode == 4 ? pad->NewState.LeftShoulder2 >= 254 : pad->ShiftTargetLeftJustDown() || pad->ShiftTargetRightJustDown()))
                        playa->FindWeaponLockOnTarget();
                }
            }

            RotatePlayer(playa, front, false);
#ifdef GTA3
            playa->SetLookFlag(front, true);
#else
            playa->SetLookFlag(front, true, true);
#endif
            playa->SetAimFlag(front);

            const bool isThirdPersonRPG = (settings.thirdPersonRPG && weaponType == WEAPONTYPE_ROCKETLAUNCHER);

            playa->m_fFPSMoveHeading = height;
            if (isThirdPersonRPG) {
                playa->m_fFPSMoveHeading = clamp(playa->m_fFPSMoveHeading, -DegToRad(68.0f), DegToRad(45.0f));
            }
            else {
                playa->m_fFPSMoveHeading = clamp(playa->m_fFPSMoveHeading, -DegToRad(45.0f), DegToRad(45.0f));
            }

            if (settings.storiesPointingArm && info->m_bCanAimWithArm)
                playa->m_fFPSMoveHeading -= DegToRad(8.0f);

            float torsoPitch = 0.0f;
            if (!info->m_bCanAimWithArm || playa->bIsDucking) {
                torsoPitch = playa->m_fFPSMoveHeading;
            }
            if (isThirdPersonRPG) {
                torsoPitch = clamp(torsoPitch - DegToRad(6.0f) - rpgRecoilPitch, -DegToRad(70.0f), DegToRad(55.0f));
            }

            if (!settings.moveWhileAiming && playa->m_vecMoveSpeed.Magnitude() < 0.01f)
                forceRealMoveAnim = true;

            playa->m_PedIK.MoveLimb(playa->m_PedIK.m_sHead, playa->m_PedIK.m_sHead.m_fYaw, 0.0f, playa->m_PedIK.ms_headInfo);
            if (isThirdPersonRPG) {
                LimbMovementInfo rpgTorsoInfo = playa->m_PedIK.ms_torsoInfo;
                rpgTorsoInfo.minPitch = -DegToRad(70.0f);
                rpgTorsoInfo.maxPitch = DegToRad(55.0f);
                playa->m_PedIK.MoveLimb(playa->m_PedIK.m_sTorso, 0.0f, torsoPitch, rpgTorsoInfo);
            }
            else {
                playa->m_PedIK.MoveLimb(playa->m_PedIK.m_sTorso, 0.0f, torsoPitch, playa->m_PedIK.ms_torsoInfo);
            }
            playa->m_PedIK.MoveLimb(playa->m_PedIK.m_sLowerArm, 0.0f, playa->m_fFPSMoveHeading, playa->m_PedIK.ms_lowerArmInfo);

#ifdef GTA3
            CAnimBlendAssociation* anim = RpAnimBlendClumpGetAssociation(playa->m_pRwClump, info->m_nAnimToPlay);
            CAnimBlendAssociation* animRel = NULL;
            const float animLoopEnd = info->m_fAnimLoopEnd;
#else
            const bool useCrouchAnim = playa->bIsDucking && playa->bCrouchWhenShooting;
            CAnimBlendAssociation* anim = RpAnimBlendClumpGetAssociation(playa->m_pRwClump, useCrouchAnim ? ANIM_UNARMED_KICK_FLOOR : ANIM_UNARMED_PUNCHR);
            CAnimBlendAssociation* animRel = RpAnimBlendClumpGetAssociation(playa->m_pRwClump, ANIM_UNARMED_FIGHTPPUNCH);
            const float animLoopEnd = useCrouchAnim ? info->m_fAnim2LoopEnd : info->m_fAnimLoopEnd;
#endif
            bool point = true;

            if (anim && playa->m_ePedState == PEDSTATE_ATTACK && anim->m_fCurrentTime < animLoopEnd) {
                point = false;
            }

            bool relState = (currentWeapon.m_eWeaponState == WEAPONSTATE_RELOADING);
            if (pad->GetWeapon() && currentWeapon.m_nAmmoInClip > 0)
                point = false;

            if (currentWeapon.m_eWeaponState == WEAPONSTATE_OUT_OF_AMMO || relState)
                point = false;

            if (animRel)
                point = true;

            if (settings.moveWhileAiming && !playa->bIsDucking && anim)
                StripLowerBodyNodes(playa, anim);

            if (isThirdPersonRPG && !pad->DisablePlayerControls && currentWeapon.HasWeaponAmmoToBeUsed() &&
                (pad->GetWeapon() || (pad->Mode == 4 && pad->NewState.RightShoulder2 > 0))) {
                FireThirdPersonRPG(playa);
            }

            if (point) {
                if (playa->m_ePedState != PEDSTATE_AIMGUN) {
                    if (playa->m_ePedState != PEDSTATE_ATTACK)
                        playa->SetStoredState();

                    playa->m_ePedState = PEDSTATE_AIMGUN;
                    playa->bIsPointingGunAt = true;
                    if (!settings.moveWhileAiming || playa->bIsDucking ||
                        (pad->GetPedWalkLeftRight() == 0 && pad->GetPedWalkUpDown() == 0)) {
                        playa->SetMoveState(PEDMOVE_STILL);
                    }

#ifdef GTA3
                    const int animToPlay2 = ANIM_MAN_RBLOCK_CSHOOT;
                    const int animToPlay = info->m_nAnimToPlay;
                    const int groupId = ANIM_GROUP_MAN;
#else
                    const int animToPlay2 = ANIM_UNARMED_KICK_FLOOR;
                    const int animToPlay = ANIM_UNARMED_PUNCHR;
                    const int groupId = info->m_nAnimToPlay;
#endif

                    if (!isThirdPersonRPG) {
                        CAnimBlendAssociation* assoc = NULL;
                        if (playa->bCrouchWhenShooting && playa->bIsDucking) {
                            assoc = RpAnimBlendClumpGetAssociation(playa->m_pRwClump, animToPlay2);
                        }
                        else {
                            assoc = RpAnimBlendClumpGetAssociation(playa->m_pRwClump, animToPlay);
                        }

                        if (!assoc || assoc->m_fBlendDelta < 0.0f) {
                            if (playa->bCrouchWhenShooting && playa->bIsDucking) {
                                assoc = CAnimManager::BlendAnimation(playa->m_pRwClump, groupId, animToPlay2, 8.0f);
                            }
                            else {
                                assoc = CAnimManager::AddAnimation(playa->m_pRwClump, groupId, animToPlay);
                                if (assoc) {
                                    assoc->m_fBlendAmount = 0.0f;
                                    assoc->m_fBlendDelta = 8.0f;
                                    if (settings.moveWhileAiming && !playa->bIsDucking)
                                        StripLowerBodyNodes(playa, assoc);
                                }
                            }
                        }
                    }
                }
            }

            wasPointing = true;

            if (playa->bIsDucking && !wasCrouching) {
                playa->m_ePedState = PEDSTATE_FIGHT;
                wasCrouching = true;
            }

            if (!playa->bIsDucking)
                wasCrouching = false;
        }

        if (!isAiming) {
            if (wasPointing) {
                playa->ClearPointGunAt();
                playa->ClearWeaponTarget();

                if (wasCrouching) {
                    if (currentWeapon.m_eWeaponState != WEAPONSTATE_OUT_OF_AMMO && currentWeapon.m_eWeaponState != WEAPONSTATE_RELOADING &&
                        IsAbleToAim(playa)) {
                        playa->bCrouchWhenShooting = true;
#ifdef GTA3
                        CAnimManager::BlendAnimation(playa->m_pRwClump, ANIM_GROUP_MAN, ANIM_MAN_DUCK_DOWN, 4.0f);
                        SetDuck(playa);
#else
                        CAnimManager::BlendAnimation(playa->m_pRwClump, ANIM_GROUP_MAN, ANIM_MAN_WEAPON_CROUCH, 4.0f);
                        playa->SetDuck(60000, 1);
#endif
                    }
                    wasCrouching = false;

#ifdef GTA3
                    playa->RestorePreviousState();
#endif
                }

                wasPointing = false;
            }

            restoreAimCam();

            if (settings.thirdPersonRPG && weaponType == WEAPONTYPE_ROCKETLAUNCHER && rpgRecoilPitch > 0.001f) {
                playa->m_PedIK.MoveLimb(playa->m_PedIK.m_sTorso, 0.0f, -rpgRecoilPitch, playa->m_PedIK.ms_torsoInfo);
            }
        }

#ifdef GTAVC
        bool wantStandingRPGAim = settings.thirdPersonRPG && isAiming &&
            weaponType == WEAPONTYPE_ROCKETLAUNCHER && !playa->bIsDucking &&
            playa->m_fMoveSpeed < 0.05f &&
            pad->GetPedWalkLeftRight() == 0 && pad->GetPedWalkUpDown() == 0;
        UpdateThirdPersonRPGAimPose(playa, wantStandingRPGAim);
#endif

        if (playa->m_ePedState == PEDSTATE_ATTACK && IsAbleToAim(playa) && ((IsTypeTwoHanded(playa) && !IsTypeMelee(playa) && mode == MODE_FOLLOW_PED))) {
            RotatePlayer(playa, front, true);
        }

#ifdef GTA3
        if (settings.crouchKey != "NULL" && !pad->DisablePlayerControls && (mode == MODE_FOLLOW_PED || mode == MODE_AIMWEAPON) && IsAbleToAim(playa)) {
            bool duckJustDown = DuckKeyDown();

            if (!playa->bIsDucking && duckJustDown && playa->m_eMoveState != PEDMOVE_SPRINT) {
                playa->bCrouchWhenShooting = true;
                SetDuck(playa);
            }
            else if (playa->bIsDucking && (duckJustDown || playa->m_eMoveState == PEDMOVE_SPRINT || pad->GetSprint() || pad->JumpJustDown() || pad->ExitVehicleJustDown() || (pad->GetWeapon() && !CanDuckWithThisWeapon(weaponType)))) {
                ClearDuck(playa);
            }

            if (playa->bIsDucking && !isAiming && (!pad->GetWeapon() || playa->m_ePedState != PEDSTATE_ATTACK || !playa->bIsAttacking)) {
                CAnimBlendAssociation* animAssoc = RpAnimBlendClumpGetAssociation(playa->m_pRwClump, ANIM_MAN_DUCK_DOWN);

                if (!animAssoc)
                    CAnimManager::BlendAnimation(playa->m_pRwClump, ANIM_GROUP_MAN, ANIM_MAN_DUCK_DOWN, 4.0f);

                playa->ClearPointGunAt();
                playa->bIsDucking = true;
            }

            if (playa->bIsDucking && currentWeapon.HasWeaponAmmoToBeUsed() && playa->m_ePedState == PEDSTATE_ATTACK && currentWeapon.m_nAmmoInClip <= 0) {
                currentWeapon.m_eWeaponState = WEAPONSTATE_RELOADING;
                currentWeapon.Update(playa->m_nAudioEntityId);
                currentWeapon.m_eWeaponState = WEAPONSTATE_FIRING;
            }
        }
#endif
    }

    static float Find3rdPersonQuickAimPitch(float y) {
        CCam* cam = &TheCamera.m_asCams[TheCamera.m_nActiveCam];
        float camFov = (cam && cam->m_fFOV > 0.0f) ? cam->m_fFOV : CDraw::ms_fFOV;
        float fov = tan(camFov * 0.5f * (M_PI / 180.0f)) * (3.0f / 4.0f);
        return -(atan2(fov * (0.5f - y + 0.5f - y), 1.0f) + cam->m_fVerticalAngle);
    }

    static void Find3rdPersonMouseTarget(CPlayerPed* ped) {
        if (pXboxPad->HasPadInHands())
            return;

        CCam* cam = &TheCamera.m_asCams[TheCamera.m_nActiveCam];

        CVector source;
        CVector target;
        CEntity* e = NULL;
        CColPoint point = {};
        const eWeaponType weaponType = ped->m_aWeapons[ped->m_nCurrentWeapon].m_eWeaponType;
        CWeaponInfo* info = CWeaponInfo::GetWeaponInfo(weaponType);

        if (isAiming && !ped->m_bInVehicle && (!ped->m_bHasLockOnTarget || !ped->m_pPointGunAt)) {
            TheCamera.Find3rdPersonCamTargetVector(info->m_fRange, cam->m_vecSource, source, target);
            if (CWorld::ProcessLineOfSight(source, target, point, e, false, false, true, false, false, false, false
#ifdef GTAVC
                , false
#endif
                )) {
                if (e->m_nType == ENTITY_TYPE_PED) {
                    CPed* target = static_cast<CPed*>(e);

                    if (target && target != ped && target->m_ePedState != PEDSTATE_DEAD) {
                        if (!thirdPersonMouseTarget || thirdPersonMouseTarget != target) {
                            thirdPersonMouseTarget = target;

                            if (thirdPersonMouseTarget->CanSeeEntity(ped, DegToRad(60.0f) * 2)) {
                                thirdPersonMouseTarget->ReactToPointGun(ped);
#ifdef GTAVC
                                ped->Say(117);
#endif
                            }
                        }
                    }
                }
                return;
            }
        }

        if (thirdPersonMouseTarget) {
            thirdPersonMouseTarget = NULL;
        }
    }

#ifdef GTA3
    static bool DuckKeyDown() {
        if (CPad::GetPad(0)->DisablePlayerControls)
            return false;

        if (pXboxPad->HasPadInHands())
            return CPad::GetPad(0)->NewState.ShockButtonL && !CPad::GetPad(0)->OldState.ShockButtonL;

        return GetKeyDown(StringToKey(settings.crouchKey)) && !GetKeyDown(StringToKey(settings.crouchKey), true);
    }

    static void SetDuck(CPlayerPed* ped) {
        if (ped->bIsDucking || CTimer::m_snTimeInMilliseconds <= ped->m_nDuckTimer) {
            if (CTimer::m_snTimeInMilliseconds + 60000 > ped->m_nDuckTimer)
                ped->m_nDuckTimer = CTimer::m_snTimeInMilliseconds + 60000;
            return;
        }

        CAnimBlendAssociation* duckAssoc = RpAnimBlendClumpGetAssociation(ped->m_pRwClump, ANIM_MAN_DUCK_DOWN);
        if (!duckAssoc || duckAssoc->m_fBlendDelta < 0.0f) {
            CAnimManager::BlendAnimation(ped->m_pRwClump, ANIM_GROUP_MAN, ANIM_MAN_DUCK_DOWN, 4.0f);
            ped->bIsDucking = true;
            ped->m_nDuckTimer = CTimer::m_snTimeInMilliseconds + 60000;
        }
    }

    static void ClearDuck(CPlayerPed* ped) {
        CAnimBlendAssociation* animAssoc = RpAnimBlendClumpGetAssociation(ped->m_pRwClump, ANIM_MAN_DUCK_DOWN);
        if (!animAssoc) {
            animAssoc = RpAnimBlendClumpGetAssociation(ped->m_pRwClump, ANIM_MAN_DUCK_LOW);
        }

        if (!animAssoc) {
            animAssoc = RpAnimBlendClumpGetAssociation(ped->m_pRwClump, ANIM_MAN_RBLOCK_CSHOOT);
        }

        if (animAssoc) {
            animAssoc->m_nFlags |= ASSOC_DELETEFADEDOUT;
            animAssoc->m_fBlendDelta = -4.0f;
        }
        ped->bIsDucking = false;

        ped->m_nDuckTimer = 0;
        ped->bCrouchWhenShooting = false;
        ped->RestorePreviousState();
    }

    static void AdjustWeaponInfoForCrouch(CPlayerPed* ped) {
        if (!ped->bIsDucking)
            return;

        const eWeaponType weaponType = ped->m_aWeapons[ped->m_nCurrentWeapon].m_eWeaponType;
        CWeaponInfo* info = CWeaponInfo::GetWeaponInfo(weaponType);

        info->m_nAnimToPlay = ANIM_MAN_RBLOCK_CSHOOT;
        info->m_nAnim2ToPlay = ANIM_MAN_RBLOCK_CSHOOT;

        info->m_fAnimLoopStart = clamp(info->m_fAnimLoopStart, info->m_fAnimLoopStart, 12.0f / 30.0f);
        info->m_fAnimLoopEnd = clamp(info->m_fAnimLoopEnd, info->m_fAnimLoopEnd, 15.0f / 30.0f);

        info->m_fAnimFrameFire = clamp(info->m_fAnimFrameFire, info->m_fAnimFrameFire, 14.0f / 30.0f);
        info->m_fAnim2FrameFire = info->m_fAnimFrameFire;

        info->m_bCanAimWithArm = false;

        wantsToResetWeaponInfo = true;
    }

    static void ResetWeaponInfo(CPlayerPed* ped) {
        if (!wantsToResetWeaponInfo)
            return;

        memcpy(&aWeaponInfo, weaponInfo, sizeof(CWeaponInfo) * WEAPONTYPE_HELICANNON);

        wantsToResetWeaponInfo = false;
    }
#endif
} classicAxis;
