#pragma once

#include "UiLook.h"

#include <array>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// The driving HUD (Fusion UI overlay, FO76 look): one gauge cluster (speedometer with the RPM ring and the gear, the
// fuel dial grown out of it, health and boost arcs on its left, the weapon's magazine on its right), the turret
// reticle and the controls panel.
namespace vehicles::ui {

struct View {
    // Fusion HUD's scheme and highlight (settings::HudLook), which the FO76 inks follow.
    Look look;
    // garage::DisplayName: the player's name for it, else its own.
    std::string name;
    float speedKmh = 0;
    // TopSpeedKmh: what the speedometer's scale reaches past.
    float topSpeedKmh = 130;
    // Fusion HUD's units are imperial: the speed in MPH (SpeedShown).
    bool imperial = false;
    // The vehicle's health, 0..1; none = no health meter (health is off).
    std::optional<float> health;
    // Its fuel's charge, 0..1 (0: none); none = no fuel meter (fuel is off).
    std::optional<float> fuel;
    // What the meter says it burns (fuel::MeterName).
    std::string fuelName = "FUSION CORE";
    // Its icon (fuel::IconKey; none for an item fuel), on the empty-fuel warning.
    const char* fuelIcon = "fuel.core";
    // Out of fuel and pedalled on (catalog `pedal_fallback`): the fuel dial says PEDAL and no warning flashes.
    bool pedalling = false;
    // God mode runs an empty tank (fuel::Burn), so no empty-fuel warning.
    bool godMode = false;
    float rpm = 0, maxRpm = 0;
    // Where the RPM ring turns red: the gearbox's upshift.
    float redlineRpm = 0;
    // 'P', 'R', 'N' (no physics: the vehicle is not built) or 'D', and the gear, 1-based, shown in D.
    char selector = 'N';
    int gear = 0;
    // A meter (and, for the weapon, the reticle) shows only on a vehicle that has the thing.
    bool hasBoost = false, hasWeapon = false;
    // 0..1.
    float boost = 0;
    bool boosting = false;
    float power = 0;
    std::string weapon;
    // Rounds (shots, bombs) a full meter holds; the player's reserve for a gun on limited ammo; refilling now.
    int capacity = 1;
    std::optional<int> reserve;
    std::string ammo;
    bool reloading = false;
    // It drops bombs: the magazine's icon is a bomb.
    bool bombs = false;
    bool aiming = false;
    // World point on the turret barrel's line: the reticle is drawn where it projects. None = no reticle.
    std::optional<std::array<float, 3>> aimPoint;
    bool headlights = false;
    // Seconds left of a survey pulse, 0 = none.
    float survey = 0;
    // What the land key does here right now, in a hint at the bottom of the screen. Empty = none.
    std::string landHint;
    bool gamepad = false;
    // The controls panel: key, what it does. Empty = no panel.
    std::vector<std::pair<std::string, std::string>> controls;
};

// kGameDataReady.
void Register();
// Shows the overlay with `view`. Any thread.
void Show(View view);
// Any thread.
void Hide();
// The health of the vehicle an enemy rides, under FO4's own enemy health bar.
struct TargetBar {
    // The stock bar's corner on the HUD movie's 1280 x 720 stage, its scale and opacity.
    float x = 0, y = 0, scale = 1, alpha = 1;
    // 0..1.
    float health = 1;
    // As ImGui packs IM_COL32; 0 the HUD colour.
    std::uint32_t ink = 0;
};
// None hides it. Any thread.
void ShowTargetBar(const std::optional<TargetBar>& bar);
// One line in the middle of the screen, driving or not, until called with an empty one. Any thread.
void Announce(std::string text, const Look& look);

}
