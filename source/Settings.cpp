#include "plugin.h"
#include "Settings.h"

Settings settings;

void Settings::Read() {
#ifdef GTA3
    plugin::config_file config(PLUGIN_PATH("ClassicAxisFixedIII.ini"));
#else
    plugin::config_file config(PLUGIN_PATH("ClassicAxisFixedVC.ini"));
#endif

    forceAutoAim = config["ForceAutoAim"].asBool(false);
    lockOnTargetType = config["LockOnTargetType"].asInt(TARGET_SA);
    showTriangleForMouseRecruit = config["ShowTriangleForMouseRecruit"].asBool(true);
    walkKey = config["WalkKey"].asString("LALT");
    storiesAimingCoords = config["StoriesAimingCoords"].asBool(false);
    cameraCrosshairMultX = config["CameraCrosshairMultX"].asFloat(0.53f);
    cameraCrosshairMultY = config["CameraCrosshairMultY"].asFloat(0.4f);
    aimOffsetX = config["AimOffsetX"].asFloat(0.2f);
    aimOffsetY = config["AimOffsetY"].asFloat(0.0f);
    storiesPointingArm = config["StoriesPointingArm"].asBool(false);
    rightAnalogStickSensitivityX = config["RightAnalogStickSensitivityX"].asFloat(1.0f);
    rightAnalogStickSensitivityY = config["RightAnalogStickSensitivityY"].asFloat(1.0f);
    zoomForAssaultRifles = config["ZoomForAssaultRifles"].asBool(true);
    modernCamera = config["ModernCamera"].asBool(false);
    moveWhileAiming = config["MoveWhileAiming"].asBool(true);
    aimMovementSpeed = config["AimMovementSpeed"].asInt(1);
    sprintWhileAiming = config["SprintWhileAiming"].asBool(false);
    thirdPersonRPG = config["ThirdPersonRPG"].asBool(true);
    vehicleFreeCam = config["VehicleFreeCam"].asBool(true);
    tankTurretFollowCamera = config["TankTurretFollowCamera"].asBool(true);
#ifdef GTA3
    crouchKey = config["CrouchKey"].asString("C");
#endif
}
