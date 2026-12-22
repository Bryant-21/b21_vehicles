#pragma once

#include "VehicleRules.h"

namespace vehicles::settings {
struct CameraModel {
    FormKey key;
    std::string name;
};
struct CameraAdjustments {
    Vec3 offset;
    float fov = 0;
};

// Snapshot the loaded furniture on the game thread before registering the settings page.
std::vector<CameraModel> CameraModels();
CameraAdjustments CameraFor(const FormKey& model, bool select = false);
}
