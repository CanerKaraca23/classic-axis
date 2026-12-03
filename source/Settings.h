#pragma once

enum eLockOnTargetType {
    TARGET_DEFAULT,
    TARGET_SA,
    TARGET_LCS
};

class Settings {
public:
    bool forceAutoAim;
    int lockOnTargetType;
    bool showTriangleForMouseRecruit;
    std::string walkKey;
    bool storiesAimingCoords;
    float cameraCrosshairMultX;
    float cameraCrosshairMultY;
    float aimOffsetX;
    float aimOffsetY;
    bool storiesPointingArm;
    float rightAnalogStickSensitivityX;
    float rightAnalogStickSensitivityY;
    bool zoomForAssaultRifles;
    bool modernCamera;
    bool moveWhileAiming;
    int aimMovementSpeed;
    bool sprintWhileAiming;
    bool thirdPersonRPG;
    bool vehicleFreeCam;
    bool tankTurretFollowCamera;

#ifdef GTA3
    std::string crouchKey;
#endif

public:
    void Read();
};

extern Settings settings;