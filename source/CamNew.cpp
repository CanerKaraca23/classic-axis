#include "plugin.h"
#include "CCam.h"
#include "CCamera.h"
#include "CGeneral.h"
#include "CTimer.h"
#include "CWorld.h"
#include "CScene.h"
#include "CDraw.h"
#include "CFont.h"
#include "CWeaponInfo.h"
#include "cBuoyancy.h"
#include "CVehicle.h"
#include "CAutomobile.h"
#include "CColModel.h"
#include "CModelInfo.h"
#include "tHandlingData.h"

#include "Settings.h"

#include "CamNew.h"
#include "Utility.h"

using namespace plugin;

float previousHorAngle;
float previousVerAngle;
bool camUseCurrentAngle = false;
class IGInputPad* pXboxPad = nullptr;

const float minFOV = 50.0f;
const float maxFOV = 70.0f;
const float maxFOVModern = 70.0f;
const float wepMinRange = 70.0f;

#ifdef GTA3
CColPoint* gaTempSphereColPoints = (CColPoint*)0x6E64C0;
#else
CColPoint* gaTempSphereColPoints = (CColPoint*)0x7D18C0;
#endif
std::unique_ptr<CCamNew> CamNew;

CCamNew::CCamNew() {
    cam = &TheCamera.m_asCams[TheCamera.m_nActiveCam];
    targetCoords = {};
    cameraInput = false;
    vecEntities.resize(5);
    previousPedZoomIndicator = 0.0f;
    fovLerp = maxFOV;
    doFovChanges = false;
    duckOffset = 0.0f;
    padSettings = {};
    hasPadSettings = false;
    ResetPedCamState();
    ResetCarCamState();
}

CCamNew::~CCamNew() {
    cam = NULL;
}

void CCamNew::ResetPedCamState() {
    prevFollowSource = {};
    hasPrevFollowSource = false;
    prevFollowTarget = nullptr;
    smoothedFollowDist = 0.0f;
}

void CCamNew::ResetCarCamState() {
    carCamHistoryPosOne = {};
    carCamHistoryPosTwo = {};
    carCamHistoryPosThree = {};
    carCamHistoryPoints = 0;
    carCamLastBeta = -9999.0f;
    carCamLastAlpha = -9999.0f;
    carCamMouseSteps = 0.0f;
    carCamAvgSpeed = 0.0f;
    carCamAlphaCorrected = false;
    carCamBikeHeightMult = 0.0f;
    carCamPreviousMode = 0;
    tankManualTurretTimer = 0.0f;
}

static CColModel* GetVehicleColModelSafe(CVehicle* car) {
    if (!car)
        return nullptr;
    int modelId = car->m_nModelIndex;
    if (modelId < 0)
        return nullptr;
#ifdef GTAVC
    CBaseModelInfo** ptrs = *reinterpret_cast<CBaseModelInfo***>(0x40B824);
    int count = *reinterpret_cast<const int*>(0x40B818);
#else
    CBaseModelInfo** ptrs = *reinterpret_cast<CBaseModelInfo***>(0x40A597);
    int count = *reinterpret_cast<const int*>(0x40A58E);
#endif
    if (!ptrs || count <= 0 || modelId >= count)
        return nullptr;
    CBaseModelInfo* mi = ptrs[modelId];
    return mi ? mi->m_pColModel : nullptr;
}

static float NormalizeAngle(float angle) {
    while (angle >= M_PI) angle -= 2.0f * static_cast<float>(M_PI);
    while (angle < -M_PI) angle += 2.0f * static_cast<float>(M_PI);
    return angle;
}

void CCamNew::Process_FollowPed(CCam* activeCam, CVector const& target, float targetOrient, float, float) {
    if (activeCam)
        cam = activeCam;
    if (!cam)
        return;

    if (!cam->m_pCamTargetEntity || cam->m_pCamTargetEntity->m_nType != ENTITY_TYPE_PED)
        return;

    ResetCarCamState();

    CPed* e = static_cast<CPed*>(cam->m_pCamTargetEntity);

    if (settings.zoomForAssaultRifles)
        Process_FOVLerp();
    else
        cam->m_fFOV = settings.modernCamera ? maxFOVModern : maxFOV;

    const float minDist = 2.0f;
#ifdef GTA3
    const float maxDist = minDist + TheCamera.m_fPedZoomValueSmooth;
#else
    const float maxDist = minDist + TheCamera.m_fPedZoomValueScript;
#endif
    const float heightOffset = settings.modernCamera ? 0.4f : 0.5f;
    const bool usingController = pXboxPad && pXboxPad->HasPadInHands();

    targetCoords = target;

    if (settings.modernCamera) {
        targetCoords += TheCamera.GetRight() * -0.25f;
        targetCoords += TheCamera.GetUp() * 0.075f;
    }

    Process_CrouchOffset(duckOffset);

    targetCoords.z += cam->m_fSyphonModeTargetZOffSet;
    targetCoords.z += heightOffset;
    targetCoords.z += duckOffset;

    if (cam->m_bResetStatics || prevFollowTarget != cam->m_pCamTargetEntity ||
        TheCamera.m_bCamDirectlyBehind || TheCamera.m_bCamDirectlyInFront) {
        ResetPedCamState();
    }

    CVector baseSource = hasPrevFollowSource ? prevFollowSource : cam->m_vecSource;
    CVector dist = baseSource - targetCoords;

    if (cam->m_bResetStatics) {
        cam->m_fHorizontalAngle = CGeneral::GetATanOfXY(-dist.x, -dist.y);
        cam->m_fVerticalAngle = 0.0f;

        dist = maxDist * CVector(cosf(cam->m_fVerticalAngle) * cosf(cam->m_fHorizontalAngle), cosf(cam->m_fVerticalAngle) * sinf(cam->m_fHorizontalAngle), sinf(cam->m_fVerticalAngle));
        cam->m_vecSource = targetCoords + dist;

        cam->m_bResetStatics = false;
    }

    float length = dist.Magnitude();
    if (length < 0.001f) {
        cam->m_fHorizontalAngle = NormalizeAngle(cam->m_fHorizontalAngle);
        dist = maxDist * CVector(-cosf(cam->m_fVerticalAngle) * cosf(cam->m_fHorizontalAngle), -cosf(cam->m_fVerticalAngle) * sinf(cam->m_fHorizontalAngle), -sinf(cam->m_fVerticalAngle));
        length = dist.Magnitude();
        if (length < 0.001f) {
            dist = CVector(maxDist, 0.0f, 0.0f);
            length = maxDist;
        }
    }

    if (previousPedZoomIndicator != maxDist) {
        dist *= maxDist / length;
        previousPedZoomIndicator = maxDist;
    }
    else {
        if (length < minDist)
            dist *= minDist / length;
        else if (length > maxDist)
            dist *= maxDist / length;
    }

    length = dist.Magnitude();
    if (length < 0.001f)
        length = maxDist;

    bool lockMovement = false;
    if (usingController && TheCamera.m_nTransitionState == 0) {
        if (cam->m_fVerticalAngle > -DegToRad(85.0f))
            cam->m_fHorizontalAngle = CGeneral::GetATanOfXY(-dist.x, -dist.y);
        cam->m_fVerticalAngle = -CGeneral::GetATanOfXY(Magnitude2d(dist), dist.z);
    }

    cam->m_fHorizontalAngle = NormalizeAngle(cam->m_fHorizontalAngle);
    cam->m_fVerticalAngle = NormalizeAngle(cam->m_fVerticalAngle);

    CPad* pad = CPad::GetPad(0);
    if (pad->DisablePlayerControls)
        lockMovement = true;
    float lookLeftRight = -pad->NewState.RightStickX;//-pad->LookAroundLeftRight();
    float lookUpDown = -pad->NewState.RightStickY; //pad->LookAroundUpDown();
    float mouseX = pad->NewMouseControllerState.x;
    float mouseY = pad->NewMouseControllerState.y;
    bool mouseInput = false;

    if (mouseX != 0.0f || mouseY != 0.0f) {
        mouseInput = true;
        lookLeftRight = -2.5f * mouseX;
        lookUpDown = 4.0f * mouseY;
    }

    float betaOffset = lookLeftRight * 0.01f * (1.0f / 20.0f) * cam->m_fFOV / 80.0f * CTimer::ms_fTimeStep;
    float alphaOffset = lookUpDown * 0.01f * (0.6f / 20.0f) * cam->m_fFOV / 80.0f * CTimer::ms_fTimeStep;
    betaOffset *= settings.rightAnalogStickSensitivityX;
    alphaOffset *= settings.rightAnalogStickSensitivityY;

    if (mouseInput) {
        betaOffset = lookLeftRight * TheCamera.m_fMouseAccelHorzntal * cam->m_fFOV / 80.0f;
        alphaOffset = lookUpDown * TheCamera.m_fMouseAccelHorzntal * cam->m_fFOV / 80.0f;
    }

    if (betaOffset || alphaOffset || lockMovement) {
        cam->m_bRotating = false;
        cameraInput = true;
    }
    else
        cameraInput = false;

    if (!lockMovement) {
        cam->m_fHorizontalAngle += betaOffset;
        cam->m_fVerticalAngle += alphaOffset;
    }

    cam->m_fHorizontalAngle = NormalizeAngle(cam->m_fHorizontalAngle);

    if (cam->m_fVerticalAngle > DegToRad(60.0f))
        cam->m_fVerticalAngle = DegToRad(60.0f);
    else if (cam->m_fVerticalAngle < -DegToRad(89.5f))
        cam->m_fVerticalAngle = -DegToRad(89.5f);

    if (CPad::GetPad(0)->ForceCameraBehindPlayer() && !lockMovement) {
        cam->m_fTargetBeta = targetOrient;
        cam->m_bRotating = true;
    }

    if (cam->m_bRotating) {
        WellBufferMe(cam->m_fTargetBeta, &cam->m_fHorizontalAngle, &cam->m_fBetaSpeed, 0.1f, 0.06f, true);
        float deltaBeta = NormalizeAngle(cam->m_fTargetBeta - cam->m_fHorizontalAngle);
        if (fabsf(deltaBeta) < 0.06f)
            cam->m_bRotating = false;
    }

    if (TheCamera.m_bUseTransitionBeta)
        cam->m_fHorizontalAngle = CGeneral::GetATanOfXY(-cosf(cam->m_fTransitionBeta), -sinf(cam->m_fTransitionBeta));

    if (TheCamera.m_bCamDirectlyBehind) {
        cam->m_bCollisionChecksOn = 1;
        cam->m_fHorizontalAngle = targetOrient;
        cam->m_fVerticalAngle = 0.0f;
        TheCamera.m_bCamDirectlyBehind = false;
    }

    if (TheCamera.m_bCamDirectlyInFront) {
        cam->m_fHorizontalAngle = targetOrient + static_cast<float>(M_PI);
        cam->m_fVerticalAngle = 0.0f;
        TheCamera.m_bCamDirectlyInFront = false;
    }

    if (camUseCurrentAngle) {
        cam->m_fHorizontalAngle = previousHorAngle;
        cam->m_fVerticalAngle = previousVerAngle;
        camUseCurrentAngle = false;
    }

    cam->m_vecFront = CVector(cosf(cam->m_fVerticalAngle) * cosf(cam->m_fHorizontalAngle), cosf(cam->m_fVerticalAngle) * sinf(cam->m_fHorizontalAngle), sinf(cam->m_fVerticalAngle));
    cam->m_vecSource = targetCoords - cam->m_vecFront * length;
    cam->m_vecSourceBeforeLookBehind = targetCoords + cam->m_vecFront;

    // Remember uncollided follow source so alleys do not permanently lock the zoom distance.
    prevFollowSource = cam->m_vecSource;
    prevFollowTarget = cam->m_pCamTargetEntity;
    bool wasNewFollow = !hasPrevFollowSource;
    hasPrevFollowSource = true;

    cam->m_fDistanceBeforeChanges = length;

#ifdef GTAVC
    if (((CPed*)cam->m_pCamTargetEntity)->bIsTouchingWater && cam->m_vecSource.z < mod_Buoyancy.m_fWaterlevel + 0.6f) {
        RwCameraSetNearClipPlane(Scene.m_pCamera, 0.2f);

        cam->m_vecSource = targetCoords - cam->m_vecFront * (dist * (maxDist / length)).Magnitude2D();
        cam->m_vecSource.z = mod_Buoyancy.m_fWaterlevel + 0.6f;
    }
#else
    if (((CPed*)cam->m_pCamTargetEntity)->bTouchingWater && cam->m_vecSource.z < mod_Buoyancy.m_waterlevel + 0.6f) {
        RwCameraSetNearClipPlane(Scene.m_pCamera, 0.2f);

        cam->m_vecSource = targetCoords - cam->m_vecFront * (dist * (maxDist / length)).Magnitude2D();
        cam->m_vecSource.z = mod_Buoyancy.m_waterlevel + 0.6f;
    }
#endif

    targetCoords.z -= heightOffset;

    cam->m_vecTargetCoorsForFudgeInter = targetCoords;

    cam->m_vecFront = targetCoords - cam->m_vecSource;
    if (cam->m_vecFront.Magnitude() < 0.001f)
        cam->m_vecFront = CVector(cosf(cam->m_fVerticalAngle) * cosf(cam->m_fHorizontalAngle), cosf(cam->m_fVerticalAngle) * sinf(cam->m_fHorizontalAngle), sinf(cam->m_fVerticalAngle));
    cam->m_vecFront.Normalize();

    Process_AvoidCollisions(length);

    float collidedDist = (targetCoords - cam->m_vecSource).Magnitude();
    if (wasNewFollow || smoothedFollowDist <= 0.0f || collidedDist < smoothedFollowDist) {
        smoothedFollowDist = collidedDist;
    }
    else {
        float t = std::min(1.0f, 0.15f * CTimer::ms_fTimeStep);
        interpF(smoothedFollowDist, collidedDist, t);
        if (collidedDist > 0.01f)
            cam->m_vecSource = targetCoords - cam->m_vecFront * smoothedFollowDist;
    }

    GetVectorsReadyForRW();
}

void CCamNew::Process_AimWeapon(CCam* activeCam, CVector const& target, float targetOrient, float, float) {
    if (activeCam)
        cam = activeCam;
    if (!cam)
        return;

    if (!cam->m_pCamTargetEntity || cam->m_pCamTargetEntity->m_nType != ENTITY_TYPE_PED)
        return;

    ResetPedCamState();
    ResetCarCamState();

    doFovChanges = true;
    if (settings.zoomForAssaultRifles)
        Process_FOVLerp();
    else
        cam->m_fFOV = settings.modernCamera ? maxFOVModern : maxFOV;

    CPlayerPed* e = static_cast<CPlayerPed*>(cam->m_pCamTargetEntity);

    const float maxDist = 2.7f;
    const float heightOffset = 0.25f;
    float length = maxDist;

    CVector aimOffset;
    
    if (settings.storiesAimingCoords)
        aimOffset = CVector(0.55f, 0.0f, 0.0f);
    else
        aimOffset = CVector(settings.aimOffsetX, settings.aimOffsetY, 0.0f);

    CMatrix& mat = e->GetMatrix();

    CVector vec = TransformFromObjectSpace(mat, e->GetHeading(), aimOffset);
    targetCoords = vec;

    CEntity* entity = NULL;
    CColPoint colPoint;

    if (CWorld::ProcessLineOfSight(targetCoords, cam->m_vecSource, colPoint, entity, true, false, false, true, false, true, true
#ifndef GTA3
        , false
#endif
    )) {
        targetCoords.x = target.x;
        targetCoords.y = target.y;
    }

    Process_CrouchOffset(duckOffset);

    targetCoords.z += cam->m_fSyphonModeTargetZOffSet + 0.05f;
    targetCoords.z += heightOffset;
    targetCoords.z += duckOffset;

    CVector dist = cam->m_vecSource - targetCoords;

    bool lockMovement = false;
    CEntity* p = e->m_pPointGunAt;
    if (e->m_bHasLockOnTarget && !cam->m_bLookingBehind && p) {
        CVector target = p->GetPosition();
        CVector distfromTarget = (cam->m_vecSource - target);
        CVector distFromCamEntity = (e->GetPosition() - target);
        float viewPlaneHeight = tan(DegToRad(cam->m_fFOV) * 0.5f);
        float viewPlaneWidth = viewPlaneHeight * GetAspectRatio() * 1.05f;

        float horShift = CGeneral::GetATanOfXY(1.0f, (TheCamera.m_f3rdPersonCHairMultX - 0.5f + TheCamera.m_f3rdPersonCHairMultX - 0.5f) * viewPlaneWidth);
        float verShift = CGeneral::GetATanOfXY(1.0f, (viewPlaneHeight * 0.0174f) * ((0.5f - TheCamera.m_f3rdPersonCHairMultY + 0.5f - TheCamera.m_f3rdPersonCHairMultY) * (1.0f / GetAspectRatio())));
        cam->m_fHorizontalAngle = e->m_fHeadingCurrent + (M_PI * 0.5f) + horShift;
        cam->m_fVerticalAngle = CGeneral::GetATanOfXY(Magnitude2d(distfromTarget), -distfromTarget.z) - verShift;

        lockMovement = true;
    }

    while (cam->m_fHorizontalAngle >= M_PI) cam->m_fHorizontalAngle -= 2.0f * M_PI;
    while (cam->m_fHorizontalAngle < -M_PI) cam->m_fHorizontalAngle += 2.0f * M_PI;
    while (cam->m_fVerticalAngle >= M_PI) cam->m_fVerticalAngle -= 2.0f * M_PI;
    while (cam->m_fVerticalAngle < -M_PI) cam->m_fVerticalAngle += 2.0f * M_PI;

    CPad* pad = CPad::GetPad(0);
    if (pad->DisablePlayerControls)
        lockMovement = true;
    float lookLeftRight = -pad->NewState.RightStickX;//-pad->LookAroundLeftRight();
    float lookUpDown = -pad->NewState.RightStickY; //pad->LookAroundUpDown();
    float mouseX = pad->NewMouseControllerState.x;
    float mouseY = pad->NewMouseControllerState.y;
    bool mouseInput = false;

    if (mouseX != 0.0f || mouseY != 0.0f) {
        mouseInput = true;
        lookLeftRight = -2.5f * mouseX;
        lookUpDown = 4.0f * mouseY;
    }

    float betaOffset = lookLeftRight * 0.01f * (1.0f / 20.0f) * cam->m_fFOV / 80.0f * CTimer::ms_fTimeStep;
    float alphaOffset = lookUpDown * 0.01f * (0.6f / 20.0f) * cam->m_fFOV / 80.0f * CTimer::ms_fTimeStep;
    betaOffset *= settings.rightAnalogStickSensitivityX;
    alphaOffset *= settings.rightAnalogStickSensitivityY;

    if (mouseInput) {
        betaOffset = lookLeftRight * TheCamera.m_fMouseAccelHorzntal * cam->m_fFOV / 80.0f;
        alphaOffset = lookUpDown * TheCamera.m_fMouseAccelHorzntal * cam->m_fFOV / 80.0f;
    }

    if (betaOffset || alphaOffset || lockMovement) {
        cam->m_bRotating = false;
        cameraInput = true;
    }
    else
        cameraInput = false;

    if (!lockMovement) {
        cam->m_fHorizontalAngle += betaOffset;
        cam->m_fVerticalAngle += alphaOffset;
    }

    while (cam->m_fHorizontalAngle >= M_PI) cam->m_fHorizontalAngle -= 2.0f * M_PI;
    while (cam->m_fHorizontalAngle < -M_PI) cam->m_fHorizontalAngle += 2.0f * M_PI;

    float maxAimUpPitch = DegToRad(50.0f);
    if (settings.thirdPersonRPG && e->m_aWeapons[e->m_nCurrentWeapon].m_eWeaponType == WEAPONTYPE_ROCKETLAUNCHER)
        maxAimUpPitch = DegToRad(72.0f);
    if (cam->m_fVerticalAngle > maxAimUpPitch)
        cam->m_fVerticalAngle = maxAimUpPitch;
    else if (cam->m_fVerticalAngle < -DegToRad(50.0f))
        cam->m_fVerticalAngle = -DegToRad(50.0f);

    if (TheCamera.m_bCamDirectlyBehind) {
        cam->m_bCollisionChecksOn = 1;
        cam->m_fHorizontalAngle = targetOrient;
        cam->m_fVerticalAngle = 0.0f;
        TheCamera.m_bCamDirectlyBehind = false;
    }

    if (TheCamera.m_bCamDirectlyInFront) {
        cam->m_fHorizontalAngle = targetOrient + M_PI;
        cam->m_fVerticalAngle = 0.0f;
        TheCamera.m_bCamDirectlyInFront = false;
    }

    if (camUseCurrentAngle) {
        cam->m_fHorizontalAngle = previousHorAngle;
        cam->m_fVerticalAngle = previousVerAngle;
        camUseCurrentAngle = false;
    }

    cam->m_fDistanceBeforeChanges = (cam->m_vecSource - targetCoords).Magnitude();
    cam->m_vecFront = CVector(cos(cam->m_fVerticalAngle) * cos(cam->m_fHorizontalAngle), cos(cam->m_fVerticalAngle) * sin(cam->m_fHorizontalAngle), sin(cam->m_fVerticalAngle));
    cam->m_vecSource = targetCoords - cam->m_vecFront * length;
    cam->m_vecSourceBeforeLookBehind = targetCoords + cam->m_vecFront;
    targetCoords.z -= heightOffset;

    cam->m_vecTargetCoorsForFudgeInter = targetCoords;

    cam->m_vecFront = targetCoords - cam->m_vecSource;
    if (cam->m_vecFront.Magnitude() < 0.001f)
        cam->m_vecFront = CVector(cosf(cam->m_fVerticalAngle) * cosf(cam->m_fHorizontalAngle), cosf(cam->m_fVerticalAngle) * sinf(cam->m_fHorizontalAngle), sinf(cam->m_fVerticalAngle));
    cam->m_vecFront.Normalize();

    Process_AvoidCollisions(length);

    GetVectorsReadyForRW();
}

void CCamNew::Process_AvoidCollisions(float length) {
    CColPoint colPoint = {};
    CEntity* entity = NULL;

    CWorld::pIgnoreEntity = cam->m_pCamTargetEntity;

    if (CWorld::ProcessLineOfSight(targetCoords, cam->m_vecSource, colPoint, entity, true, true, false, true, false, false, false
#ifdef GTAVC 
        , false
#endif
    )) {
        float distFromPoint = (targetCoords - colPoint.m_vecPoint).Magnitude();
        cam->m_vecSource = colPoint.m_vecPoint;
        if (distFromPoint < 1.3f)
            RwCameraSetNearClipPlane(Scene.m_pCamera, std::max(distFromPoint - 0.3f, 0.05f));
    }

    float viewPlaneHeight = tan(DegToRad(cam->m_fFOV) * 0.5f);
    float viewPlaneWidth = viewPlaneHeight * GetAspectRatio() * 1.05f;

    CWorld::pIgnoreEntity = NULL;
    for (int i = 0; i < 5; i++) {
        if (vecEntities[i]) {
            vecEntities[i]->bIsVisible = true;
            vecEntities[i] = NULL;
        }

        float nearClip = RwCameraGetNearClipPlane(Scene.m_pCamera);
        float radius = (viewPlaneWidth * nearClip);
        CVector center = cam->m_vecSource + cam->m_vecFront * nearClip;
        if (entity = CWorld::TestSphereAgainstWorld(center, radius, NULL, true, true, true, true, false, true)) {
            // FIX: skip if entity has NULL vftable (object exists but not constructed - crashes virtual calls below)
            if (!entity || *reinterpret_cast<void**>(entity) == nullptr) continue;
            bool isTypePed = entity->m_nType == ENTITY_TYPE_PED;

            if (isTypePed && entity->IsVisible() && Magnitude2d((center - entity->GetPosition())) < 0.5f) {
                if (TheCamera.m_nTransitionState == 0) {
                    vecEntities[i] = entity;
                    entity->bIsVisible = false;
                }
            }
            else if (!isTypePed) {
                CVector distFromPoint = gaTempSphereColPoints[0].m_vecPoint - targetCoords;
                float frontDist = DotProduct(distFromPoint, cam->m_vecFront);
                float dist = (distFromPoint - cam->m_vecFront * frontDist).Magnitude() / viewPlaneWidth;

                dist = std::max(std::min(nearClip, dist), 0.1f);
                if (dist < nearClip)
                    RwCameraSetNearClipPlane(Scene.m_pCamera, dist);

                if (dist == 0.1f && length > 0.001f)
                    cam->m_vecSource += (targetCoords - cam->m_vecSource) * (dist / length);
            }
        }
    }
}

static float VectorHeading(const CVector& v) {
    return atan2f(-v.x, v.y);
}

static CVector Multiply3x3Transposed(const CVector& vec, const CMatrix& mat) {
    return CVector(
        DotProduct(vec, mat.right),
        DotProduct(vec, mat.up),
        DotProduct(vec, mat.at)
    );
}

void CCamNew::Process_FollowCar(CCam* activeCam, CVector const& target, float targetOrient) {
    if (activeCam)
        cam = activeCam;
    if (!cam || !cam->m_pCamTargetEntity || cam->m_pCamTargetEntity->m_nType != ENTITY_TYPE_VEHICLE)
        return;

    ResetPedCamState();

    constexpr float kDefaultFOV = 70.0f;
    constexpr float kPi = 3.14159265358979323846f;
    constexpr float kHalfPi = kPi * 0.5f;
    constexpr float kTwoPi = kPi * 2.0f;
    constexpr int kLookingForward = 3;

    CVehicle* car = static_cast<CVehicle*>(cam->m_pCamTargetEntity);
    CPad* pad = CPad::GetPad(0);
    const bool usingController = pXboxPad && pXboxPad->HasPadInHands();
    const float timeStep = CTimer::ms_fTimeStep;

#ifdef GTAVC
    const unsigned int handlingFlags = car->m_pHandlingData ? car->m_pHandlingData->uFlags : 0u;
    const bool isPlane = (handlingFlags & 0x40000) != 0;
    const bool isHeli = (handlingFlags & 0x20000) != 0 || car->m_nVehicleClass == VEHICLE_HELI;
    const bool isBike = (handlingFlags & 0x10000) != 0 || car->m_nVehicleClass == VEHICLE_BIKE;
    const bool isBoat = (car->m_nVehicleClass == VEHICLE_BOAT);
    const bool isCar = (car->m_nVehicleClass == VEHICLE_AUTOMOBILE) && !isPlane && !isHeli && !isBike;
    const bool isRemote = (car->m_nState == 10);
    constexpr int kTank = 162;
    constexpr int kFireTruck = 137;
    constexpr int kHydraulics = 142;
    constexpr int kRcBandit = 171;
    constexpr int kRcBaron = 194;
    constexpr int kRcRaider = 195;
    constexpr int kRcGoblin = 231;
    const int& dirWasLooking = cam->DirectionWasLooking;
    float& caMinDist = cam->m_fCA_MIN_DISTANCE;
    float& caMaxDist = cam->m_fCA_MAX_DISTANCE;
#else
    const unsigned int handlingFlags = car->m_pHandlingData ? static_cast<unsigned int>(car->m_pHandlingData->m_nModelFlags) : 0u;
    const bool isPlane = (car->m_nModelIndex == 126) || (handlingFlags & 0x40000) != 0;
    const bool isHeli = (handlingFlags & 0x20000) != 0 || car->m_nVehicleClass == VEHICLE_HELI;
    const bool isBike = (handlingFlags & 0x10000) != 0 || car->m_nVehicleClass == VEHICLE_BIKE;
    const bool isBoat = (car->m_nVehicleClass == VEHICLE_BOAT);
    const bool isCar = (car->m_nVehicleClass == VEHICLE_AUTOMOBILE) && !isPlane && !isHeli && !isBike;
    const bool isRemote = (car->m_nStatus == 10);
    constexpr int kTank = 122;
    constexpr int kFireTruck = 97;
    constexpr int kHydraulics = 135;
    constexpr int kRcBandit = 131;
    const int& dirWasLooking = cam->m_nDirectionWasLooking;
    float& caMinDist = cam->m_fCaMinDistance;
    float& caMaxDist = cam->m_fCaMaxDistance;
#endif

    CVector targetCoors = target;
    int camSetArrPos = 0;

    const bool canLookSideways = !isHeli
#ifdef GTAVC
        && car->m_nModelIndex != kRcBaron
#endif
        ;
    const bool lookBehindCar = !pad->DisablePlayerControls && pad->GetLookBehindForCar();
    const bool lookBehindPed = !pad->DisablePlayerControls && pad->GetLookBehindForPed();
    const bool lookLeft = canLookSideways && !pad->DisablePlayerControls && !lookBehindCar && pad->GetLookLeft();
    const bool lookRight = canLookSideways && !pad->DisablePlayerControls && !lookBehindCar && pad->GetLookRight();
    const bool lookingAround = lookBehindCar || lookBehindPed || lookLeft || lookRight;
    const bool nextDirectionIsForward = !lookingAround && (dirWasLooking == kLookingForward);

#ifdef GTAVC
    if (car->m_nModelIndex == kRcBandit || car->m_nModelIndex == kRcBaron)
        camSetArrPos = 5;
    else if (car->m_nModelIndex == kRcRaider || car->m_nModelIndex == kRcGoblin)
        camSetArrPos = 6;
    else
#else
    if (car->m_nModelIndex == kRcBandit)
        camSetArrPos = 5;
    else
#endif
    if (isBoat)
        camSetArrPos = 4;
    else if (isBike)
        camSetArrPos = 1;
    else if (isPlane)
        camSetArrPos = 3;
    else if (isHeli)
        camSetArrPos = 2;

    static constexpr float kCarCamSet[7][15] = {
        { 1.3f, 1.0f, 0.4f, 10.0f, 15.0f, 0.5f,  1.0f,  1.0f, 0.85f, 0.2f,  0.075f, 0.05f, 0.8f,  0.785398f,  1.5533431f }, // cars
        { 1.1f, 1.0f, 0.1f, 10.0f, 11.0f, 0.5f,  1.0f,  1.0f, 0.85f, 0.2f,  0.075f, 0.05f, 0.75f, 0.78539819f, 1.5533431f }, // bike
        { 1.1f, 1.0f, 0.2f, 10.0f, 15.0f, 0.05f, 0.05f, 0.0f, 0.9f,  0.05f, 0.01f,  0.05f, 1.0f,  0.17453294f, 1.2217305f }, // heli
        { 1.1f, 3.5f, 0.2f, 10.0f, 25.0f, 0.5f,  1.0f,  1.0f, 0.75f, 0.1f,  0.005f, 0.2f,  1.0f,  1.5533431f, 1.5533431f }, // plane
        { 1.3f, 1.0f, 0.4f, 10.0f, 15.0f, 0.5f,  1.0f,  0.0f, 0.9f,  0.05f, 0.005f, 0.05f, 1.0f,  0.34906587f, 1.2217305f }, // boat
        { 1.1f, 1.0f, 0.2f, 10.0f, 5.0f,  0.5f,  1.0f,  1.0f, 0.75f, 0.1f,  0.005f, 0.2f,  1.0f,  0.78539819f, 1.5533431f }, // rc cars
        { 1.1f, 1.0f, 0.2f, 10.0f, 5.0f,  0.5f,  1.0f,  1.0f, 0.75f, 0.1f,  0.005f, 0.2f,  1.0f,  0.34906587f, 1.2217305f }  // rc heli/planes
    };

    static constexpr float kZmOneAlphaOffset[5] = { 0.08f, 0.08f, 0.15f, 0.08f, 0.08f };
    static constexpr float kZmTwoAlphaOffset[5] = { 0.07f, 0.08f, 0.30f, 0.08f, 0.08f };
    static constexpr float kZmThreeAlphaOffset[5] = { 0.055f, 0.05f, 0.15f, 0.06f, 0.08f };

    const int alphaArrPos = (camSetArrPos > 4 ? (isPlane ? 3 : (isHeli ? 2 : 0)) : camSetArrPos);
    float zoomModeAlphaOffset = 0.0f;

    if (isHeli && isRemote) {
        zoomModeAlphaOffset = kZmTwoAlphaOffset[alphaArrPos];
    }
    else {
        switch (static_cast<int>(TheCamera.m_fCarZoomIndicator)) {
        case 1: zoomModeAlphaOffset = kZmOneAlphaOffset[alphaArrPos]; break;
        case 2: zoomModeAlphaOffset = kZmTwoAlphaOffset[alphaArrPos]; break;
        case 3: zoomModeAlphaOffset = kZmThreeAlphaOffset[alphaArrPos]; break;
        default: break;
        }
    }

    float colMaxZ = 0.9f;
    float colMinZ = -0.7f;
    float colMaxX = 1.0f;
    float colMinY = -2.1f;
    if (CColModel* carCol = GetVehicleColModelSafe(car)) {
        colMaxZ = carCol->m_boundBox.m_vecMax.z;
        colMinZ = carCol->m_boundBox.m_vecMin.z;
        colMaxX = carCol->m_boundBox.m_vecMax.x;
        colMinY = carCol->m_boundBox.m_vecMin.y;
    }
    const float approxCarLength = 2.0f * fabsf(colMinY);

    if (!isBike) {
        carCamBikeHeightMult = 0.0f;
    }
    else {
#ifdef GTAVC
        CPed* passenger0 = car->m_passengers[0];
#else
        CPed* passenger0 = car->m_apPassengers[0];
#endif
        if (passenger0) {
            if (carCamBikeHeightMult < 1.0f)
                carCamBikeHeightMult = std::min(1.0f, timeStep * 0.02f + carCamBikeHeightMult);
        }
        else if (carCamBikeHeightMult > 0.0f) {
            carCamBikeHeightMult = std::max(0.0f, carCamBikeHeightMult - timeStep * 0.02f);
        }
        colMaxZ += 0.4f * carCamBikeHeightMult;
    }

    float hackedZoomValue = TheCamera.m_fCarZoomValueSmooth;
#ifdef GTA3
    static constexpr float kCarZoomModesIII[15] = {
        -1.0f, -0.2f, -3.2f, 0.05f, -2.41f,
         1.0f,  1.4f,  0.65f, 1.9f,  6.49f,
         6.0f,  6.0f, 15.9f, 15.9f, 15.0f
    };
    const int zoomInd = static_cast<int>(TheCamera.m_fCarZoomIndicator);
    if (zoomInd == 3) {
        hackedZoomValue = kCarZoomModesIII[alphaArrPos + 2 * 5];
    }
    else if (zoomInd == 2) {
        hackedZoomValue = kCarZoomModesIII[alphaArrPos + 5] +
            (hackedZoomValue - 1.9f) * (kCarZoomModesIII[alphaArrPos + 10] - kCarZoomModesIII[alphaArrPos + 5]) / (3.9f - 1.9f);
    }
    else if (zoomInd == 1) {
        hackedZoomValue = kCarZoomModesIII[alphaArrPos] +
            (hackedZoomValue - 0.05f) * (kCarZoomModesIII[alphaArrPos + 5] - kCarZoomModesIII[alphaArrPos]) / (1.9f - 0.05f);
    }
    if (hackedZoomValue < kCarZoomModesIII[alphaArrPos])
        hackedZoomValue = kCarZoomModesIII[alphaArrPos];
#endif

    float newDistance = hackedZoomValue + kCarCamSet[camSetArrPos][1] + approxCarLength;

#ifdef GTAVC
    if (car->m_nModelIndex != kRcRaider && car->m_nModelIndex != kRcGoblin) {
        if (car->m_nModelIndex == kRcBaron)
            newDistance += 9.5f;
    }
    else {
        newDistance += 6.0f;
    }
#endif

    const float minDistForThisCar = approxCarLength * kCarCamSet[camSetArrPos][3];

    if (!isHeli || isRemote) {
        float radiusToStayOutside = colMaxZ * kCarCamSet[camSetArrPos][0] - kCarCamSet[camSetArrPos][2];
        if (radiusToStayOutside > 0.0f) {
            targetCoors.z += radiusToStayOutside;
            newDistance += radiusToStayOutside;
            zoomModeAlphaOffset += 0.3f / std::max(0.1f, newDistance) * radiusToStayOutside;
        }
    }
    else {
        targetCoors += car->GetUp() * (0.6f * colMaxZ);
    }

#ifdef GTAVC
    if (car->m_nModelIndex == kRcGoblin)
        zoomModeAlphaOffset += 0.178997f;
#endif

    float minDistForVehType = kCarCamSet[camSetArrPos][4];
    if (static_cast<int>(TheCamera.m_fCarZoomIndicator) == 1 && camSetArrPos < 2)
        minDistForVehType *= 0.65f;

    const float nextDistance = std::max(newDistance, minDistForVehType);
    caMaxDist = newDistance;
    caMinDist = 3.5f;

    if (cam->m_bResetStatics) {
        cam->m_fFOV = kDefaultFOV;
#ifdef GTA3
        if (TheCamera.m_bIdleOn)
            TheCamera.m_nTimeWeEnteredIdle = CTimer::m_snTimeInMilliseconds;
#endif
    }
    else {
        if (isCar || isBike) {
            float fwdSpeed = DotProduct(car->GetForward(), car->m_vecMoveSpeed);
            if (fwdSpeed > 0.4f)
                cam->m_fFOV += (fwdSpeed - 0.4f) * timeStep;
        }

        if (cam->m_fFOV > kDefaultFOV)
            cam->m_fFOV = powf(0.98f, timeStep) * (cam->m_fFOV - kDefaultFOV) + kDefaultFOV;

        if (cam->m_fFOV < kDefaultFOV)
            cam->m_fFOV = kDefaultFOV;
        else if (cam->m_fFOV > kDefaultFOV + 30.0f)
            cam->m_fFOV = kDefaultFOV + 30.0f;
    }

    if (lookBehindCar && (dirWasLooking == kLookingForward || !cam->m_bLookingBehind))
        TheCamera.m_bCamDirectlyInFront = true;

    if (!lookingAround && dirWasLooking != kLookingForward)
        TheCamera.m_bCamDirectlyBehind = true;

    if (cam->m_bResetStatics || TheCamera.m_bCamDirectlyBehind || TheCamera.m_bCamDirectlyInFront) {
        cam->m_bResetStatics = false;
        cam->m_bRotating = false;
        cam->m_bCollisionChecksOn = true;

#ifdef GTAVC
        if (!TheCamera.m_bJustCameOutOfGarage) {
#endif
            cam->m_fVerticalAngle = 0.0f;
            cam->m_fHorizontalAngle = VectorHeading(car->GetForward()) - kHalfPi;
            if (TheCamera.m_bCamDirectlyInFront)
                cam->m_fHorizontalAngle += kPi;
#ifdef GTAVC
        }
#endif

        cam->m_fBetaSpeed = 0.0f;
        cam->m_fAlphaSpeed = 0.0f;
        cam->m_fDistance = 1000.0f;

        cam->m_vecFront.x = -(cosf(cam->m_fHorizontalAngle) * cosf(cam->m_fVerticalAngle));
        cam->m_vecFront.y = -(sinf(cam->m_fHorizontalAngle) * cosf(cam->m_fVerticalAngle));
        cam->m_vecFront.z = sinf(cam->m_fVerticalAngle);

        carCamHistoryPosOne = targetCoors - cam->m_vecFront * nextDistance;
        carCamHistoryPosTwo = targetCoors - cam->m_vecFront * newDistance;
        carCamHistoryPoints = 0;

        if (!TheCamera.m_bJustCameOutOfGarage)
            cam->m_fVerticalAngle = -zoomModeAlphaOffset;
    }

    cam->m_vecFront = targetCoors - carCamHistoryPosOne;
    if (cam->m_vecFront.MagnitudeSqr() > 0.000001f)
        cam->m_vecFront.Normalize();
    else
        cam->m_vecFront = CVector(1.0f, 0.0f, 0.0f);

    float camRightHeading = VectorHeading(cam->m_vecFront) - kHalfPi;
    if (camRightHeading < -kPi)
        camRightHeading += kTwoPi;

    float velocityRightHeading = (car->m_vecMoveSpeed.Magnitude2D() <= 0.02f)
        ? camRightHeading
        : (VectorHeading(car->m_vecMoveSpeed) - kHalfPi);

    if (velocityRightHeading < camRightHeading - kPi)
        velocityRightHeading += kTwoPi;
    else if (velocityRightHeading > camRightHeading + kPi)
        velocityRightHeading -= kTwoPi;

    const float v70 = timeStep * kCarCamSet[camSetArrPos][10];
    const float v153 = timeStep * kCarCamSet[camSetArrPos][11];
    const float perpSpeed = (car->m_vecMoveSpeed - cam->m_vecFront * DotProduct(car->m_vecMoveSpeed, cam->m_vecFront)).Magnitude();
    float betaDelta = std::min(1.0f, v70 * perpSpeed) * (velocityRightHeading - camRightHeading);
    betaDelta = clamp(betaDelta, -v153, v153);

    float targetBeta = camRightHeading + betaDelta;
    if (targetBeta < cam->m_fHorizontalAngle - kHalfPi)
        targetBeta += kTwoPi;
    else if (targetBeta > cam->m_fHorizontalAngle + kPi)
        targetBeta -= kTwoPi;

    const float carPosChange = (targetCoors - carCamHistoryPosTwo).Magnitude();
    if (carPosChange < newDistance && newDistance > minDistForThisCar)
        newDistance = std::max(minDistForThisCar, carPosChange);

    float maxAlphaAllowed = kCarCamSet[camSetArrPos][13];

#ifdef GTAVC
    const unsigned char carWheelsOnGround = *reinterpret_cast<const unsigned char*>(reinterpret_cast<uintptr_t>(car) + 0x5C4);
    const unsigned char bikeWheelsOnGround = isBike ? *reinterpret_cast<const unsigned char*>(reinterpret_cast<uintptr_t>(car) + 0x4DC) : 0;
    const float heightAboveRoad = isCar ? *reinterpret_cast<const float*>(reinterpret_cast<uintptr_t>(car) + 0x530) : -colMinZ;
#else
    const unsigned char carWheelsOnGround = *reinterpret_cast<const unsigned char*>(reinterpret_cast<uintptr_t>(car) + 0x591);
    const unsigned char bikeWheelsOnGround = 4;
    const float heightAboveRoad = isCar ? *reinterpret_cast<const float*>(reinterpret_cast<uintptr_t>(car) + 0x50C) : -colMinZ;
#endif

    if (!isBike || bikeWheelsOnGround > 3) {
        if (!isHeli && (!isPlane || carWheelsOnGround)) {
            CVector out = CrossProduct(car->GetForward(), CVector(0.0f, 0.0f, 1.0f));
            if (out.MagnitudeSqr() > 0.000001f)
                out.Normalize();
            CVector v173 = CrossProduct(out, car->GetForward());
            if (v173.MagnitudeSqr() > 0.000001f)
                v173.Normalize();

            if (DotProduct(v173, cam->m_vecFront) > 0.0f) {
                const float carRightHeading = VectorHeading(car->GetForward()) - kHalfPi;
                const float v88 = asinf(clamp(fabsf(sinf(cam->m_fHorizontalAngle - carRightHeading)), 0.0f, 1.0f));
                const float safeMinY = std::max(0.1f, -colMinY);
                float v200;
                if (v88 <= atan2f(colMaxX, safeMinY))
                    v200 = (1.5f - colMinY) / std::max(0.01f, cosf(v88));
                else
                    v200 = (1.2f + colMaxX) / std::max(0.01f, cosf(std::max(0.0f, kHalfPi - v88)));

                maxAlphaAllowed = cosf(cam->m_fHorizontalAngle - carRightHeading) * atan2f(car->GetForward().z, car->GetForward().Magnitude2D())
                    + atan2f(targetCoors.z - car->GetPosition().z + heightAboveRoad, v200 * 1.2f);
                if (isCar && carWheelsOnGround > 1 && fabsf(DotProduct(car->m_vecTurnSpeed, car->GetForward())) < 0.05f) {
                    maxAlphaAllowed += cosf(cam->m_fHorizontalAngle - carRightHeading + kHalfPi) * atan2f(car->GetRight().z, car->GetRight().Magnitude2D());
                }
            }
        }
    }

    float targetAlpha = asinf(clamp(cam->m_vecFront.z, -1.0f, 1.0f)) - zoomModeAlphaOffset;
    if (targetAlpha > maxAlphaAllowed)
        targetAlpha = maxAlphaAllowed;
    else if (targetAlpha < -kCarCamSet[camSetArrPos][14])
        targetAlpha = -kCarCamSet[camSetArrPos][14];

    const float maxAlphaBlendAmount = timeStep * kCarCamSet[camSetArrPos][6];
    float targetAlphaBlendAmount = (1.0f - powf(kCarCamSet[camSetArrPos][5], timeStep)) * (targetAlpha - cam->m_fVerticalAngle);
    targetAlphaBlendAmount = clamp(targetAlphaBlendAmount, -maxAlphaBlendAmount, maxAlphaBlendAmount);

    // Decoupled right-stick camera control (D-Pad / Num4-5 are reserved for turrets).
    float stickX = 0.0f;
    float stickY = 0.0f;
    if (usingController) {
        short rx = pad->NewState.RightStickX;
        short ry = pad->NewState.RightStickY;
        if (abs(rx) > 4 || abs(ry) > 4) {
            stickX = -static_cast<float>(rx) * settings.rightAnalogStickSensitivityX;
            stickY = static_cast<float>(ry) * settings.rightAnalogStickSensitivityY;
            if (hasPadSettings && padSettings.InvertLook)
                stickY = -stickY;
#ifdef GTAVC
            if (*(bool*)0xA10AF7)
                stickY = -stickY;
#endif
        }
    }
    else if (!TheCamera.m_bUseMouse3rdPerson) {
        stickX = -static_cast<float>(pad->NewState.RightStickX);
        stickY = static_cast<float>(pad->NewState.RightStickY);
#ifdef GTAVC
        if (*(bool*)0xA10AF7)
            stickY = -stickY;
#endif
    }

    const float fovScale = cam->m_fFOV * 0.0125f;
    float xMovement = fabsf(stickX) * (fovScale * 0.071428575f) * stickX * 0.007f * 0.007f;
    float yMovement = fabsf(stickY) * (fovScale * 0.042857144f) * stickY * 0.007f * 0.007f;

    bool correctAlpha = true;
    if (!isCar || car->m_nModelIndex != kHydraulics) {
        correctAlpha = false;
    }
    else {
        xMovement = 0.0f;
        yMovement = 0.0f;
    }

    if (!nextDirectionIsForward) {
        xMovement = 0.0f;
        yMovement = 0.0f;
    }

    if (camSetArrPos == 0) {
        const short steerUD = pad->GetSteeringUpDown();
        if (fabsf(static_cast<float>(steerUD)) > 120.0f && car->m_pDriver) {
#ifdef GTAVC
            const unsigned int pedObj = *reinterpret_cast<const unsigned int*>(reinterpret_cast<uintptr_t>(car->m_pDriver) + 0x160);
            constexpr unsigned int kObjLeaveVeh = 16u;
#else
            const unsigned int pedObj = *reinterpret_cast<const unsigned int*>(reinterpret_cast<uintptr_t>(car->m_pDriver) + 0x164);
            constexpr unsigned int kObjLeaveVeh = 13u;
#endif
            if (pedObj != kObjLeaveVeh)
                yMovement += fabsf(static_cast<float>(steerUD)) * (cam->m_fFOV * 0.0125f * 0.042857144f) * static_cast<float>(steerUD) * 0.007f * 0.007f * 0.5f;
        }
    }

    if (yMovement > 0.0f)
        yMovement *= 0.5f;

    bool mouseChangesBeta = false;
    if (TheCamera.m_bUseMouse3rdPerson && !pad->DisablePlayerControls && nextDirectionIsForward) {
#ifdef GTAVC
        const bool mouseSteerDisabled = *(bool*)0x69C610;
#else
        const bool mouseSteerDisabled = *(bool*)0x60252C;
#endif
        const float mouseY = pad->NewMouseControllerState.y * 2.0f;
        const float mouseX = pad->NewMouseControllerState.x * -2.0f;

        if ((mouseX != 0.0f || mouseY != 0.0f) && mouseSteerDisabled) {
            yMovement = mouseY * fovScale * TheCamera.m_fMouseAccelHorzntal;
            xMovement = mouseX * fovScale * TheCamera.m_fMouseAccelHorzntal;
            cam->m_fBetaSpeed = 0.0f;
            cam->m_fAlphaSpeed = 0.0f;
            targetAlpha = cam->m_fVerticalAngle;
            carCamMouseSteps = 50.0f;
            mouseChangesBeta = true;
        }
        else if (carCamMouseSteps > 0.0f) {
            cam->m_fBetaSpeed = 0.0f;
            cam->m_fAlphaSpeed = 0.0f;
            yMovement = 0.0f;
            xMovement = 0.0f;
            targetAlpha = cam->m_fVerticalAngle;
            carCamMouseSteps = std::max(0.0f, carCamMouseSteps - timeStep);
            mouseChangesBeta = true;
        }
    }

    if (correctAlpha) {
        if (carCamPreviousMode != MODE_CAM_ON_A_STRING)
            carCamAlphaCorrected = false;

        if (!carCamAlphaCorrected && fabsf(zoomModeAlphaOffset + cam->m_fVerticalAngle) > 0.05f)
            yMovement = (-zoomModeAlphaOffset - cam->m_fVerticalAngle) * 0.05f;
        else
            carCamAlphaCorrected = true;
    }

    float alphaSpeedFromStickY = yMovement * kCarCamSet[camSetArrPos][12];
    const float betaSpeedFromStickX = xMovement * kCarCamSet[camSetArrPos][12];
    const float maxTurnSpeed = kCarCamSet[camSetArrPos][9];
    const float angleChangeStep = powf(kCarCamSet[camSetArrPos][8], timeStep);
    float targetBetaWithStickBlendAmount = betaSpeedFromStickX + (targetBeta - cam->m_fHorizontalAngle) / std::max(timeStep, 1.0f);
    targetBetaWithStickBlendAmount = clamp(targetBetaWithStickBlendAmount, -maxTurnSpeed, maxTurnSpeed);

    const float angleChangeStepLeft = 1.0f - angleChangeStep;
    cam->m_fBetaSpeed = targetBetaWithStickBlendAmount * angleChangeStepLeft + angleChangeStep * cam->m_fBetaSpeed;
    if (fabsf(cam->m_fBetaSpeed) < 0.0001f)
        cam->m_fBetaSpeed = 0.0f;

    cam->m_fHorizontalAngle += mouseChangesBeta ? betaSpeedFromStickX : (timeStep * cam->m_fBetaSpeed);

    if (TheCamera.m_bJustCameOutOfGarage)
        cam->m_fHorizontalAngle = CGeneral::GetATanOfXY(cam->m_vecFront.x, cam->m_vecFront.y) + kPi;

    cam->m_fHorizontalAngle = NormalizeAngle(cam->m_fHorizontalAngle);

    if (camSetArrPos <= 1 && targetAlpha < cam->m_fVerticalAngle && carPosChange >= newDistance) {
        if ((isCar && carWheelsOnGround > 1) || (isBike && bikeWheelsOnGround > 1))
            alphaSpeedFromStickY += (targetAlpha - cam->m_fVerticalAngle) * 0.075f;
    }

    cam->m_fAlphaSpeed = angleChangeStepLeft * alphaSpeedFromStickY + angleChangeStep * cam->m_fAlphaSpeed;
    float maxAlphaSpeed = maxTurnSpeed;
    if (alphaSpeedFromStickY > 0.0f)
        maxAlphaSpeed *= 0.5f;
    cam->m_fAlphaSpeed = clamp(cam->m_fAlphaSpeed, -maxAlphaSpeed, maxAlphaSpeed);
    if (fabsf(cam->m_fAlphaSpeed) < 0.0001f)
        cam->m_fAlphaSpeed = 0.0f;

    float alphaWithSpeedAccounted;
    if (mouseChangesBeta) {
        alphaWithSpeedAccounted = alphaSpeedFromStickY + targetAlpha;
        cam->m_fVerticalAngle += alphaSpeedFromStickY;
    }
    else {
        alphaWithSpeedAccounted = timeStep * cam->m_fAlphaSpeed + targetAlpha;
        cam->m_fVerticalAngle += targetAlphaBlendAmount;
    }

    const float minAlphaAllowed = -kCarCamSet[camSetArrPos][14];
    if (cam->m_fVerticalAngle > maxAlphaAllowed) {
        cam->m_fVerticalAngle = maxAlphaAllowed;
        cam->m_fAlphaSpeed = 0.0f;
    }
    else if (cam->m_fVerticalAngle < minAlphaAllowed) {
        cam->m_fVerticalAngle = minAlphaAllowed;
        cam->m_fAlphaSpeed = 0.0f;
    }

    if (fabsf(carCamLastAlpha - cam->m_fVerticalAngle) < 0.0001f)
        cam->m_fVerticalAngle = carCamLastAlpha;
    carCamLastAlpha = cam->m_fVerticalAngle;

    if (fabsf(carCamLastBeta - cam->m_fHorizontalAngle) < 0.0001f)
        cam->m_fHorizontalAngle = carCamLastBeta;
    carCamLastBeta = cam->m_fHorizontalAngle;

    cam->m_vecFront.x = -(cosf(cam->m_fHorizontalAngle) * cosf(cam->m_fVerticalAngle));
    cam->m_vecFront.y = -(sinf(cam->m_fHorizontalAngle) * cosf(cam->m_fVerticalAngle));
    cam->m_vecFront.z = sinf(cam->m_fVerticalAngle);
    GetVectorsReadyForRW();

    TheCamera.m_bCamDirectlyBehind = false;
    TheCamera.m_bCamDirectlyInFront = false;

    cam->m_vecSource = targetCoors - cam->m_vecFront * newDistance;
    cam->m_vecTargetCoorsForFudgeInter = targetCoors;
    carCamHistoryPosThree = carCamHistoryPosOne;

    const float historyAlpha = alphaWithSpeedAccounted + zoomModeAlphaOffset;
    const CVector historyDir(
        -(cosf(cam->m_fHorizontalAngle) * cosf(historyAlpha)),
        -(sinf(cam->m_fHorizontalAngle) * cosf(historyAlpha)),
        sinf(historyAlpha)
    );
    carCamHistoryPosOne = targetCoors - historyDir * nextDistance;
    carCamHistoryPosTwo = targetCoors - historyDir * newDistance;

    if (nextDirectionIsForward) {
        const float speedDecay = powf(0.99f, timeStep);
        carCamAvgSpeed = (speedDecay * carCamAvgSpeed) + ((1.0f - speedDecay) * car->m_vecMoveSpeed.Magnitude());

        CColPoint foundCol = {};
        CEntity* foundEnt = nullptr;
        CWorld::pIgnoreEntity = cam->m_pCamTargetEntity;
        if (CWorld::ProcessLineOfSight(targetCoors, cam->m_vecSource, foundCol, foundEnt, true, carCamAvgSpeed < 0.1f, false, true, false, true, false
#ifdef GTAVC
            , true
#endif
        )) {
            float obstacleTargetDist = (targetCoors - foundCol.m_vecPoint).Magnitude();
            const float obstacleCamDist = newDistance - obstacleTargetDist;
            if (!foundEnt || foundEnt->m_nType != ENTITY_TYPE_PED || obstacleCamDist <= 1.0f) {
                cam->m_vecSource = foundCol.m_vecPoint;
                if (obstacleTargetDist < 1.2f)
                    RwCameraSetNearClipPlane(Scene.m_pCamera, std::max(0.05f, obstacleTargetDist - 0.3f));
            }
            else {
                if (!CWorld::ProcessLineOfSight(foundCol.m_vecPoint, cam->m_vecSource, foundCol, foundEnt, true, carCamAvgSpeed < 0.1f, false, true, false, true, false
#ifdef GTAVC
                    , true
#endif
                )) {
                    RwCameraSetNearClipPlane(Scene.m_pCamera, std::min(0.9f, obstacleCamDist - 0.35f));
                }
                else {
                    obstacleTargetDist = (targetCoors - foundCol.m_vecPoint).Magnitude();
                    cam->m_vecSource = foundCol.m_vecPoint;
                    if (obstacleTargetDist < 1.2f)
                        RwCameraSetNearClipPlane(Scene.m_pCamera, std::max(0.05f, obstacleTargetDist - 0.3f));
                }
            }
        }
        CWorld::pIgnoreEntity = nullptr;

        float nearClip = RwCameraGetNearClipPlane(Scene.m_pCamera);
        float radius = tanf(cam->m_fFOV * 0.017453292f * 0.5f) * GetAspectRatio() * 1.1f;

        for (int i = 0;
            i <= 5 && CWorld::TestSphereAgainstWorld(cam->m_vecSource + cam->m_vecFront * nearClip, radius * nearClip, nullptr, true, true, false, true, false, false);
            i++) {
            const CVector surfaceCamDist = gaTempSphereColPoints[0].m_vecPoint - cam->m_vecSource;
            const CVector proj = cam->m_vecFront * DotProduct(surfaceCamDist, cam->m_vecFront);
            float clippedDist = (surfaceCamDist - proj).Magnitude() / std::max(0.001f, radius);
            clippedDist = clamp(clippedDist, 0.1f, nearClip);
            if (clippedDist < nearClip)
                RwCameraSetNearClipPlane(Scene.m_pCamera, clippedDist);
            if (clippedDist == 0.1f)
                cam->m_vecSource += (targetCoors - cam->m_vecSource) * 0.3f;

            nearClip = RwCameraGetNearClipPlane(Scene.m_pCamera);
            radius = tanf(cam->m_fFOV * 0.017453292f * 0.5f) * GetAspectRatio() * 1.1f;
        }
    }

    TheCamera.m_bCamDirectlyBehind = false;
    TheCamera.m_bCamDirectlyInFront = false;

    if (camSetArrPos == 5 && cam->m_vecSource.z < 1.0f)
        cam->m_vecSource.z = 1.0f;

#ifdef GTA3
    if (cam->m_vecSource.x > 11.0f && cam->m_vecSource.x < 91.0f) {
        if (cam->m_vecSource.y > -680.0f && cam->m_vecSource.y < -600.0f && cam->m_vecSource.z < 24.4f)
            cam->m_vecSource.z = 24.4f;
    }
#endif

    if (target.z >= -2.0f) {
        float waterZ = -6000.0f;
#ifdef GTAVC
        bool hasWater = plugin::CallAndReturn<bool, 0x5C2BE0, float, float, float, float*>(cam->m_vecSource.x, cam->m_vecSource.y, cam->m_vecSource.z, &waterZ);
#else
        bool hasWater = plugin::CallAndReturn<bool, 0x555440, float, float, float, float*>(cam->m_vecSource.x, cam->m_vecSource.y, cam->m_vecSource.z, &waterZ);
#endif
        if (hasWater && cam->m_vecSource.z < waterZ + 0.5f)
            cam->m_vecSource.z = waterZ + 0.5f;
    }

    cam->m_fDistanceBeforeChanges = newDistance;
    cam->m_vecFront = targetCoors - cam->m_vecSource;
    cam->m_vecSourceBeforeLookBehind = targetCoors + cam->m_vecFront;
    GetVectorsReadyForRW();

    // Rotate Rhino tank turret & Fire Truck water cannon smoothly toward the free camera (paused during Look Left/Right/Behind or manual input).
    if ((car->m_nModelIndex == kTank || car->m_nModelIndex == kFireTruck) &&
        settings.tankTurretFollowCamera && !pad->DisablePlayerControls) {
        const bool isFireTruck = (car->m_nModelIndex == kFireTruck);
        const bool manualTurret = usingController
            ? (pad->NewState.DPadLeft != 0 || pad->NewState.DPadRight != 0 ||
               (isFireTruck && (pad->NewState.DPadUp != 0 || pad->NewState.DPadDown != 0)))
            : (pad->GetCarGunLeftRight() != 0 || (isFireTruck && pad->GetCarGunUpDown() != 0));
        if (manualTurret) {
            tankManualTurretTimer = 1200.0f;
        }
        else if (tankManualTurretTimer > 0.0f) {
            tankManualTurretTimer -= timeStep * (1000.0f / 50.0f);
            if (tankManualTurretTimer < 0.0f)
                tankManualTurretTimer = 0.0f;
        }

        if (nextDirectionIsForward && tankManualTurretTimer <= 0.0f) {
            CAutomobile* autoVeh = static_cast<CAutomobile*>(car);
#ifdef GTAVC
            float& turretH = *reinterpret_cast<float*>(&autoVeh->fSpecialWepRotH);
            float& turretV = *reinterpret_cast<float*>(&autoVeh->fSpecialWepRotV);
#else
            float& turretH = autoVeh->m_fCarGunLR;
            float& turretV = autoVeh->m_fCarGunUD;
#endif
            const CVector localFront = Multiply3x3Transposed(cam->m_vecFront, car->GetMatrix());
            if (car->m_nModelIndex == kTank) {
                if (localFront.Magnitude2D() > 0.001f) {
                    float desiredRelAngle = atan2f(-localFront.x, localFront.y);
                    if (desiredRelAngle < 0.0f)
                        desiredRelAngle += kTwoPi;

                    float diff = NormalizeAngle(desiredRelAngle - turretH);
                    float maxStep = 0.045f * timeStep;
                    turretH += clamp(diff, -maxStep, maxStep);
                    while (turretH < 0.0f)
                        turretH += kTwoPi;
                    while (turretH >= kTwoPi)
                        turretH -= kTwoPi;
                }
            }
            else if (isFireTruck) {
                if (localFront.Magnitude2D() > 0.001f) {
                    float desiredH = atan2f(localFront.x, localFront.y);
                    float diffH = NormalizeAngle(desiredH - turretH);
                    float maxStepH = 0.055f * timeStep;
                    turretH = NormalizeAngle(turretH + clamp(diffH, -maxStepH, maxStepH));
                }

                float desiredV = clamp(atan2f(localFront.z, localFront.Magnitude2D()) + 0.25f, 0.05f, 0.30f);
                float diffV = desiredV - turretV;
                float maxStepV = 0.025f * timeStep;
                turretV = clamp(turretV + clamp(diffV, -maxStepV, maxStepV), 0.05f, 0.30f);
            }
        }
    }

    carCamPreviousMode = cam->m_nCamMode;
}

void CCamNew::Process_CrouchOffset(float& offset) {
    CPed* e = static_cast<CPed*>(cam->m_pCamTargetEntity);

    float end = 0.0f;
    if (e->bIsDucking) {
        float f = settings.modernCamera ? maxFOVModern : maxFOV;

        end = -0.5f;
        end += ((f - cam->m_fFOV) / minFOV * (f)) / 100.0f;
    }

    offset = interpF(offset, end, 0.1f * CTimer::ms_fTimeStep);
}

void CCamNew::GetVectorsReadyForRW() {
    if (!cam)
        return;

    CVector right;
    cam->m_vecUp = CVector(0.0f, 0.0f, 1.0f);
    if (cam->m_vecFront.Magnitude() < 0.001f)
        cam->m_vecFront = CVector(0.0f, 1.0f, 0.0f);
    cam->m_vecFront.Normalize();
    if (fabsf(cam->m_vecFront.x) < 0.001f && fabsf(cam->m_vecFront.y) < 0.001f) {
        cam->m_vecFront.x = 0.001f;
        cam->m_vecFront.y = 0.001f;
        cam->m_vecFront.Normalize();
    }
    right = CrossProduct(cam->m_vecFront, cam->m_vecUp);
    if (right.Magnitude() < 0.001f)
        right = CVector(1.0f, 0.0f, 0.0f);
    right.Normalize();
    cam->m_vecUp = CrossProduct(right, cam->m_vecFront);
    cam->m_vecUp.Normalize();
}

void CCamNew::Process_FOVLerp() {
    CPed* e = static_cast<CPed*>(cam->m_pCamTargetEntity);
    const eWeaponType weaponType = e->m_aWeapons[e->m_nCurrentWeapon].m_eWeaponType;
    CWeaponInfo* info = CWeaponInfo::GetWeaponInfo(weaponType);
    bool changeFov = true;
    if (TheCamera.m_nTransitionState == 0) {
#ifdef GTAVC
        if (weaponType == WEAPONTYPE_MINIGUN)
            changeFov = false;
#endif
        if (changeFov && info && (!info->m_bCanAimWithArm && info->m_bCanAim && info->m_fRange >= wepMinRange) && doFovChanges) {
            fovLerp = interpF(fovLerp, minFOV, 0.1f * CTimer::ms_fTimeStep);
        }
        else {
            float f = settings.modernCamera ? maxFOVModern : maxFOV;
            fovLerp = interpF(fovLerp, f, 0.1f * CTimer::ms_fTimeStep);
        }
    }

    cam->m_fFOV = fovLerp;
    doFovChanges = false;
}
