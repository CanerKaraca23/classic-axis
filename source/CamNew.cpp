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
    carCamManualTimer = 0.0f;
    carCamSmoothedDist = 0.0f;
    prevCarTarget = nullptr;
    wasCarCamLookingAround = false;
    carCamZoomExtra = 0.0f;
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

void CCamNew::Process_FollowCar(CCam* activeCam, CVector const& target, float targetOrient) {
    if (activeCam)
        cam = activeCam;
    if (!cam || !cam->m_pCamTargetEntity || cam->m_pCamTargetEntity->m_nType != ENTITY_TYPE_VEHICLE)
        return;

    ResetPedCamState();

    CVehicle* car = static_cast<CVehicle*>(cam->m_pCamTargetEntity);
    CPad* pad = CPad::GetPad(0);
    const bool usingController = pXboxPad && pXboxPad->HasPadInHands();

    CMatrix& mat = car->GetMatrix();
    CVector fwd = mat.up;
    float vehicleHeading = (fwd.x == 0.0f && fwd.y == 0.0f) ? targetOrient : CGeneral::GetATanOfXY(fwd.x, fwd.y);

    bool isBike = false;
    bool isBoat = (car->m_nVehicleClass == VEHICLE_BOAT);
    bool isHeli = (car->m_nVehicleClass == VEHICLE_HELI);
    bool isPlane = false;
#ifdef GTAVC
    const bool isTank = (car->m_nModelIndex == 162);
    const bool isFireTruck = (car->m_nModelIndex == 137);
    isBike = (car->m_nVehicleClass == VEHICLE_BIKE);
    if (car->m_pHandlingData) {
        if (car->m_pHandlingData->uFlags & 0x20000)
            isHeli = true;
        if (car->m_pHandlingData->uFlags & 0x40000)
            isPlane = true;
    }
#else
    const bool isTank = (car->m_nModelIndex == 122);
    const bool isFireTruck = (car->m_nModelIndex == 97);
    if (car->m_nModelIndex == 126) // Dodo
        isPlane = true;
#endif

    // Compute bounding-box dimensions so trucks/tanks/boats get appropriate framing.
    float vehLength = 4.2f;
    float vehHeight = 1.6f;
    if (CColModel* col = GetVehicleColModelSafe(car)) {
        CVector size = col->m_boundBox.m_vecMax - col->m_boundBox.m_vecMin;
        if (size.y > 0.5f)
            vehLength = size.y;
        if (size.z > 0.5f)
            vehHeight = size.z;
    }

    float baseDist = std::max(4.4f, vehLength * 1.15f + 1.0f);
    float targetZOffset = std::max(0.55f, vehHeight * 0.42f);
    float idealPitch = -DegToRad(9.0f);
    float baseFOV = settings.modernCamera ? maxFOVModern : maxFOV;

    if (isBike) {
        baseDist = std::max(3.7f, vehLength * 1.35f + 0.7f);
        targetZOffset = 0.65f;
        idealPitch = -DegToRad(11.0f);
    }
    else if (isBoat) {
        baseDist = std::max(6.0f, vehLength * 1.1f + 1.8f);
        targetZOffset = std::max(0.8f, vehHeight * 0.45f);
        idealPitch = -DegToRad(12.0f);
    }
    else if (isHeli || isPlane) {
        baseDist = std::max(7.2f, vehLength * 1.25f + 1.5f);
        targetZOffset = std::max(0.9f, vehHeight * 0.35f);
        idealPitch = -DegToRad(12.0f);
    }

    float targetZoomExtra = 0.0f;
    if (TheCamera.m_bUseScriptZoomValueCar) {
        targetZoomExtra = clamp(TheCamera.m_fCarZoomValueScript, 0.0f, 4.0f);
    }
    else if (TheCamera.m_fCarZoomIndicator <= 1.5f) {
        targetZoomExtra = 0.0f;
    }
    else if (TheCamera.m_fCarZoomIndicator <= 2.5f) {
        targetZoomExtra = 1.6f;
    }
    else {
        targetZoomExtra = 3.4f;
    }
    bool isNewCar = (cam->m_bResetStatics || prevCarTarget != cam->m_pCamTargetEntity);
    if (isNewCar)
        carCamZoomExtra = targetZoomExtra;
    else
        interpF(carCamZoomExtra, targetZoomExtra, std::min(1.0f, 0.18f * CTimer::ms_fTimeStep));
    float desiredDist = baseDist + carCamZoomExtra;
#ifdef GTAVC
    cam->m_fCA_MIN_DISTANCE = desiredDist;
    cam->m_fCA_MAX_DISTANCE = desiredDist;
#else
    cam->m_fCaMinDistance = desiredDist;
    cam->m_fCaMaxDistance = desiredDist;
#endif

    targetCoords = target;
    targetCoords.z += targetZOffset;

    if (isNewCar) {
        cam->m_fHorizontalAngle = vehicleHeading;
        cam->m_fVerticalAngle = idealPitch;
        cam->m_bResetStatics = false;
        carCamManualTimer = 0.0f;
        carCamSmoothedDist = desiredDist;
        wasCarCamLookingAround = false;
        prevCarTarget = cam->m_pCamTargetEntity;
    }

    // Speed-based FOV boost on land vehicles.
    float speedMag = car->m_vecMoveSpeed.Magnitude();
    float targetFOV = baseFOV;
    if (!isBoat && !isHeli && !isPlane) {
        float speedNorm = clamp((speedMag - 0.15f) / 0.85f, 0.0f, 1.0f);
        targetFOV = baseFOV + speedNorm * 14.0f;
    }
    if (!(cam->m_fFOV >= 40.0f && cam->m_fFOV <= 100.0f))
        cam->m_fFOV = baseFOV;
    interpF(cam->m_fFOV, targetFOV, std::min(1.0f, 0.1f * CTimer::ms_fTimeStep));

    bool canLookSideways = !isHeli
#ifdef GTAVC
        && car->m_nModelIndex != 194
#endif
        ;
    bool lookBehind = !pad->DisablePlayerControls && pad->GetLookBehindForCar();
    bool lookLeft = canLookSideways && !pad->DisablePlayerControls && !lookBehind && pad->GetLookLeft();
    bool lookRight = canLookSideways && !pad->DisablePlayerControls && !lookBehind && pad->GetLookRight();
    bool lookingAround = lookBehind || lookLeft || lookRight;

    bool manualInput = false;
    if (!lookingAround && !pad->DisablePlayerControls) {
        if (wasCarCamLookingAround) {
            cam->m_fHorizontalAngle = vehicleHeading;
            cam->m_fVerticalAngle = idealPitch;
            carCamManualTimer = 0.0f;
        }

        float lookLeftRight = 0.0f;
        float lookUpDown = 0.0f;
        float betaOffset = 0.0f;
        float alphaOffset = 0.0f;

        if (usingController) {
            // Read right stick directly (decoupled from D-Pad turret controls).
            short rx = pad->NewState.RightStickX;
            short ry = pad->NewState.RightStickY;
            if (abs(rx) > 4 || abs(ry) > 4) {
                lookLeftRight = static_cast<float>(-rx);
                float ySign = (hasPadSettings && padSettings.InvertLook) ? 1.0f : -1.0f;
                lookUpDown = ySign * static_cast<float>(ry);
                betaOffset = lookLeftRight * 0.01f * (1.0f / 20.0f) * cam->m_fFOV / 80.0f * CTimer::ms_fTimeStep * settings.rightAnalogStickSensitivityX;
                alphaOffset = lookUpDown * 0.01f * (0.6f / 20.0f) * cam->m_fFOV / 80.0f * CTimer::ms_fTimeStep * settings.rightAnalogStickSensitivityY;
                manualInput = true;
            }
        }
        else {
#ifdef GTAVC
            const bool mouseSteerDisabled = *(bool*)0x69C610;
#else
            const bool mouseSteerDisabled = *(bool*)0x60252C;
#endif
            float mouseX = pad->NewMouseControllerState.x;
            float mouseY = pad->NewMouseControllerState.y;
            if (mouseSteerDisabled && (mouseX != 0.0f || mouseY != 0.0f)) {
                betaOffset = (-1.8f * mouseX) * TheCamera.m_fMouseAccelHorzntal * baseFOV / 80.0f;
                alphaOffset = (2.8f * mouseY) * TheCamera.m_fMouseAccelVertical * baseFOV / 80.0f;
                manualInput = true;
            }
        }

        if (manualInput) {
            cam->m_fHorizontalAngle += betaOffset;
            cam->m_fVerticalAngle += alphaOffset;
            cam->m_bRotating = false;
            carCamManualTimer = 2200.0f;
        }
        else if (carCamManualTimer > 0.0f) {
            carCamManualTimer -= CTimer::ms_fTimeStep * (1000.0f / 50.0f);
            if (carCamManualTimer < 0.0f)
                carCamManualTimer = 0.0f;
        }

        if ((isTank || isFireTruck) && settings.tankTurretFollowCamera && pad->GetCarGunFired()) {
            if (carCamManualTimer < 1500.0f)
                carCamManualTimer = 1500.0f;
        }
    }

    wasCarCamLookingAround = lookingAround;

    if (TheCamera.m_bCamDirectlyBehind) {
        cam->m_fHorizontalAngle = vehicleHeading;
        cam->m_fVerticalAngle = idealPitch;
        carCamManualTimer = 0.0f;
        TheCamera.m_bCamDirectlyBehind = false;
    }

    if (TheCamera.m_bCamDirectlyInFront) {
        cam->m_fHorizontalAngle = vehicleHeading + static_cast<float>(M_PI);
        cam->m_fVerticalAngle = idealPitch;
        carCamManualTimer = 0.0f;
        TheCamera.m_bCamDirectlyInFront = false;
    }

    if (!lookingAround) {
        // Gently re-center behind the vehicle while driving at GTA SA pace when free look is idle.
        float forwardSpeed = DotProduct(car->m_vecMoveSpeed, fwd);
        if (!manualInput && carCamManualTimer <= 0.0f && forwardSpeed > 0.02f) {
            float alignTarget = vehicleHeading;
            if (car->m_vecMoveSpeed.Magnitude2D() > 0.08f) {
                float velAngle = CGeneral::GetATanOfXY(car->m_vecMoveSpeed.x, car->m_vecMoveSpeed.y);
                float diffToFwd = NormalizeAngle(velAngle - vehicleHeading);
                if (fabsf(diffToFwd) < DegToRad(65.0f))
                    alignTarget = velAngle;
            }
            float delta = NormalizeAngle(alignTarget - cam->m_fHorizontalAngle);
            float speedFactor = clamp((forwardSpeed - 0.03f) / 0.65f, 0.0f, 1.0f);
            float centerRate = std::min(0.05f, (0.008f + speedFactor * 0.022f) * CTimer::ms_fTimeStep);
            cam->m_fHorizontalAngle += delta * centerRate;
            interpF(cam->m_fVerticalAngle, idealPitch, std::min(0.035f, 0.015f * CTimer::ms_fTimeStep));
        }

        cam->m_fHorizontalAngle = NormalizeAngle(cam->m_fHorizontalAngle);
        cam->m_fVerticalAngle = clamp(cam->m_fVerticalAngle, -DegToRad(60.0f), DegToRad(8.0f));
    }

    float renderHorAngle = cam->m_fHorizontalAngle;
    float renderVerAngle = lookingAround ? idealPitch : cam->m_fVerticalAngle;

    // Rotate Rhino tank turret & Fire Truck water cannon smoothly toward the free camera (never during Look Left/Right/Behind).
    if ((isTank || isFireTruck) && settings.tankTurretFollowCamera && !pad->DisablePlayerControls) {
        bool manualTurret = usingController
            ? (pad->NewState.DPadLeft != 0 || pad->NewState.DPadRight != 0 ||
               (isFireTruck && (pad->NewState.DPadUp != 0 || pad->NewState.DPadDown != 0)))
            : (pad->GetCarGunLeftRight() != 0 || (isFireTruck && pad->GetCarGunUpDown() != 0));
        if (manualTurret) {
            tankManualTurretTimer = 1200.0f;
        }
        else if (tankManualTurretTimer > 0.0f) {
            tankManualTurretTimer -= CTimer::ms_fTimeStep * (1000.0f / 50.0f);
            if (tankManualTurretTimer < 0.0f)
                tankManualTurretTimer = 0.0f;
        }

        if (!lookingAround && tankManualTurretTimer <= 0.0f) {
            CAutomobile* autoVeh = static_cast<CAutomobile*>(car);
#ifdef GTAVC
            float& turretH = *reinterpret_cast<float*>(&autoVeh->fSpecialWepRotH);
            float& turretV = *reinterpret_cast<float*>(&autoVeh->fSpecialWepRotV);
#else
            float& turretH = autoVeh->m_fCarGunLR;
            float& turretV = autoVeh->m_fCarGunUD;
#endif
            CVector desiredWorldDir(cosf(cam->m_fHorizontalAngle), sinf(cam->m_fHorizontalAngle), 0.0f);
            float localX = DotProduct(desiredWorldDir, mat.right);
            float localY = DotProduct(desiredWorldDir, mat.up);

            if (isTank) {
                float desiredRelAngle = atan2f(-localX, localY);
                if (desiredRelAngle < 0.0f)
                    desiredRelAngle += 2.0f * static_cast<float>(M_PI);

                float diff = NormalizeAngle(desiredRelAngle - turretH);
                float maxStep = 0.045f * CTimer::ms_fTimeStep;
                turretH += clamp(diff, -maxStep, maxStep);
                while (turretH < 0.0f)
                    turretH += 2.0f * static_cast<float>(M_PI);
                while (turretH >= 2.0f * static_cast<float>(M_PI))
                    turretH -= 2.0f * static_cast<float>(M_PI);
            }
            else if (isFireTruck) {
                // FireTruckControl uses +sin(rotH) and clamps vertical pitch to [0.05f, 0.30f].
                float desiredH = atan2f(localX, localY);
                float diffH = NormalizeAngle(desiredH - turretH);
                float maxStepH = 0.055f * CTimer::ms_fTimeStep;
                turretH = NormalizeAngle(turretH + clamp(diffH, -maxStepH, maxStepH));

                float desiredV = clamp(cam->m_fVerticalAngle + 0.25f, 0.05f, 0.30f);
                float diffV = desiredV - turretV;
                float maxStepV = 0.025f * CTimer::ms_fTimeStep;
                turretV = clamp(turretV + clamp(diffV, -maxStepV, maxStepV), 0.05f, 0.30f);
            }
        }
    }

    cam->m_vecFront = CVector(cosf(renderVerAngle) * cosf(renderHorAngle), cosf(renderVerAngle) * sinf(renderHorAngle), sinf(renderVerAngle));
    cam->m_vecSource = targetCoords - cam->m_vecFront * desiredDist;
    cam->m_vecSourceBeforeLookBehind = targetCoords + cam->m_vecFront;

    if (!lookingAround) {
        // Keep vehicle camera above the vehicle underside and water surface.
        float minCamZ = car->GetPosition().z - 0.10f;
        if (cam->m_vecSource.z < minCamZ)
            cam->m_vecSource.z = minCamZ;

        float waterZ = 0.0f;
#ifdef GTAVC
        bool hasWater = plugin::CallAndReturn<bool, 0x5C2BE0, float, float, float, float*>(cam->m_vecSource.x, cam->m_vecSource.y, cam->m_vecSource.z, &waterZ);
#else
        bool hasWater = plugin::CallAndReturn<bool, 0x555440, float, float, float, float*>(cam->m_vecSource.x, cam->m_vecSource.y, cam->m_vecSource.z, &waterZ);
#endif
        if (hasWater && cam->m_vecSource.z < waterZ + 0.6f)
            cam->m_vecSource.z = waterZ + 0.6f;

        // Collision avoidance along ray from target to desired camera position.
        CColPoint colPoint = {};
        CEntity* hitEntity = nullptr;
        CWorld::pIgnoreEntity = car;
        if (CWorld::ProcessLineOfSight(targetCoords, cam->m_vecSource, colPoint, hitEntity, true, true, false, true, false, false, false
#ifdef GTAVC
        , false
#endif
        )) {
#ifdef GTAVC
            const CVector& hitNormal = colPoint.m_vNormal;
#else
            const CVector& hitNormal = colPoint.m_vecNormal;
#endif
            if (hitNormal.z > 0.65f) {
                cam->m_vecSource.z = std::max(cam->m_vecSource.z, colPoint.m_vecPoint.z + 0.35f);
                if (CWorld::ProcessLineOfSight(targetCoords, cam->m_vecSource, colPoint, hitEntity, true, true, false, true, false, false, false
#ifdef GTAVC
                    , false
#endif
                )) {
                    cam->m_vecSource = colPoint.m_vecPoint + hitNormal * 0.25f;
                }
            }
            else {
                cam->m_vecSource = colPoint.m_vecPoint + hitNormal * 0.25f;
            }
        }
        CWorld::pIgnoreEntity = nullptr;

        float actualDist = (targetCoords - cam->m_vecSource).Magnitude();
        if (carCamSmoothedDist <= 0.0f || actualDist < carCamSmoothedDist) {
            carCamSmoothedDist = actualDist;
        }
        else {
            float t = std::min(1.0f, 0.14f * CTimer::ms_fTimeStep);
            interpF(carCamSmoothedDist, actualDist, t);
            if (actualDist > 0.01f) {
                CVector dirFromTarget = (cam->m_vecSource - targetCoords);
                dirFromTarget *= (carCamSmoothedDist / actualDist);
                cam->m_vecSource = targetCoords + dirFromTarget;
            }
        }
    }
    else {
        carCamSmoothedDist = desiredDist;
    }

    RwCameraSetNearClipPlane(Scene.m_pCamera, std::min(0.9f, std::max(0.1f, carCamSmoothedDist - 0.35f)));

    cam->m_fDistanceBeforeChanges = desiredDist;
    cam->m_vecTargetCoorsForFudgeInter = targetCoords;
    cam->m_vecFront = targetCoords - cam->m_vecSource;
    if (cam->m_vecFront.Magnitude() < 0.001f)
        cam->m_vecFront = CVector(cosf(renderHorAngle), sinf(renderHorAngle), 0.0f);
    GetVectorsReadyForRW();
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
