#pragma once
#include "CCam.h"

#define GINPUT_COMPILE_CROSSCOMPATIBLE_VERSION
#include "GInputAPI.h"

enum {
    TYPE_WALKAROUND,
    TYPE_STRAFE,
};

enum {
#ifdef GTA3
    LAST_CAM_MODE = MODE_HELI_CANNON_1ST_PERSON,
#else
    LAST_CAM_MODE = MODE_CAMERA,
#endif
    MODE_PLACEHOLDER = LAST_CAM_MODE,
    MODE_AIMWEAPON,
};

class CCamNew {
public:
    CCam* cam;
    CVector targetCoords;
    bool cameraInput;
    std::vector<CEntity*> vecEntities;
    float previousPedZoomIndicator;
    float fovLerp;
    bool doFovChanges;
    float duckOffset;

    CVector prevFollowSource;
    bool hasPrevFollowSource;
    CEntity* prevFollowTarget;
    float smoothedFollowDist;

    CVector carCamHistoryPosOne;
    CVector carCamHistoryPosTwo;
    CVector carCamHistoryPosThree;
    int carCamHistoryPoints;
    float carCamLastBeta;
    float carCamLastAlpha;
    float carCamMouseSteps;
    float carCamAvgSpeed;
    bool carCamAlphaCorrected;
    float carCamBikeHeightMult;
    int carCamPreviousMode;
    float tankManualTurretTimer;
    GINPUT_PAD_SETTINGS padSettings;
    bool hasPadSettings;

public:
    CCamNew();
    ~CCamNew();
    void ResetPedCamState();
    void ResetCarCamState();
    void Process_FollowPed(CCam* activeCam, CVector const&, float targetOrient, float, float);
    void Process_AimWeapon(CCam* activeCam, CVector const&, float targetOrient, float, float);
    void Process_FollowCar(CCam* activeCam, CVector const& target, float targetOrient);
    void Process_AvoidCollisions(float length);
    void Process_CrouchOffset(float &offset);
    void GetVectorsReadyForRW();
    void Process_FOVLerp();
};

extern float previousHorAngle;
extern float previousVerAngle;
extern bool camUseCurrentAngle;
extern class IGInputPad* pXboxPad;

extern const float minFOV;
extern const float maxFOV;
extern std::unique_ptr<CCamNew> CamNew;
