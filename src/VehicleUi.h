#pragma once

#include "ReticleRules.h"
#include "UiLook.h"
#include "VehicleRules.h"

#include "fusionui/HudElements.h"

#include <array>
#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// The driving HUD (Fusion UI overlay, FO76 look): the gauges in the layout the vehicle's HudKind picks (the dial: a
// speedometer with the RPM ring and the gear, the fuel dial grown out of it, health and boost arcs on its left, the
// weapon's magazine on its right; bars; a walker's reactor; a flight panel; a creature's card; a boat's knots dial),
// the turret reticle and the controls panel.
namespace vehicles::ui {

struct View {
    // Fusion HUD's scheme and highlight (settings::HudLook), which the FO76 inks follow.
    Look look;
    HudKind kind = HudKind::kDial;
    // garage::DisplayName: the player's name for it, else its own.
    std::string name;
    float speedKmh = 0;
    // TopSpeedKmh: what the speedometer's scale reaches past.
    float topSpeedKmh = 130;
    // Fusion HUD's units are imperial: the speed in MPH (SpeedShown).
    bool imperial = false;
    // The vehicle's health, 0..1; none = no health meter (health is off).
    std::optional<float> health;
    // Its most hit points (Config::health), shown with the health as numbers; 0 = as a share ([Vehicles] bHealthNumbers).
    std::uint32_t healthMax = 0;
    // Its fuel's charge, 0..1 (0: none); none = no fuel meter (fuel is off).
    std::optional<float> fuel;
    // At the burn of the last few seconds, until the tank or core is spent (fuel::SecondsLeft); none while nothing burns.
    std::optional<float> fuelSeconds;
    // What the meter says it burns (fuel::MeterName).
    std::string fuelName = "FUSION CORE";
    // Its icon (fuel::IconKey; none for an item fuel), on the empty-fuel warning.
    const char* fuelIcon = "fuel.core";
    // Out of fuel and pedalled on (catalog `pedal_fallback`): the fuel dial says PEDAL and no warning flashes.
    bool pedalling = false;
    // Nuclear Winter's engine temperature (fuel::Cold): heat 0..1 and the anti-freeze level 0..1; none = no gauge.
    std::optional<float> engineHeat, antifreeze;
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
    // Its shield's charge, 0..1, shown where the boost's is; none = no shield.
    std::optional<float> shield;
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
    // Seconds until the next shot is in (a per-barrel gun's next barrel); none while it is.
    std::optional<float> reloadSeconds;
    // It drops bombs: the magazine's icon is a bomb.
    bool bombs = false;
    // The weapon switch is on the hook: `weapon` names it, and there is no magazine.
    bool hook = false;
    bool aiming = false;
    // World point on the turret barrel's line: the reticle is drawn where it projects. None = no reticle.
    std::optional<std::array<float, 3>> aimPoint;
    // Where the shots' cone (the bloom) reaches square to the line at the aim point: the reticle opens to it. None: rest size.
    std::optional<std::array<float, 3>> reticleEdge;
    reticle::Style crosshair = reticle::Style::kRing;
    // The gun's own reticle picture (Weapon::crosshair), drawn in place of `crosshair`.
    std::filesystem::path crosshairFile;
    // A gun sight that is up (Weapon::sight): its reticle (a PNG or DDS file; empty: a drawn one) covers the view, at the
    // aim point; `zoom` is shown beside it.
    struct Sight {
        std::filesystem::path reticle;
        float zoom = 1.0F;
    };
    std::optional<Sight> sight;
    bool headlights = false;
    // The chassis' pitch (nose up) and bank (right wing down) in degrees, and its height over the ground in metres (flight).
    float pitchDeg = 0, bankDeg = 0;
    std::optional<float> altitude;
    // Degrees clockwise from north.
    float headingDeg = 0;
    // A submarine's metres under the surface and what it is built to dive to; none for any other vehicle.
    std::optional<float> depth, ratedDepth;
    // A walker's hurled nuke (a `hurled` weapon) and the spares carried for it.
    enum class Nuke : std::uint8_t { kNone, kReady, kReloading, kOut };
    Nuke nuke = Nuke::kNone;
    int nukeSpares = 0;
    // Seconds left of a survey pulse, 0 = none.
    float survey = 0;
    // What the land key does here right now, in a hint at the bottom of the screen. Empty = none.
    std::string landHint;
    bool gamepad = false;
    // The controls panel: key, what it does. Empty = no panel.
    bool controlsOnly = false;
    std::vector<std::pair<std::string, std::string>> controls;
    // [Vehicles] sControlsPanel: always shown, for a few seconds after getting in, or never.
    enum class ControlsShown : std::uint8_t { kAlways, kContextual, kHidden };
    ControlsShown controlsShown = ControlsShown::kAlways;
};

// kGameDataReady. With `hudElements`, the speedometer and the controls panel are HUD elements the player can move, scale
// and hide in Fusion HUD's layout editor; without, both stay where they always were.
void Register(const FUSIONUI_HudElementsApi* hudElements = nullptr);
// Fusion Framework's move mode for players without Fusion HUD's layout editor: the element's preview to drag, then save
// or cancel. Any thread.
bool CanMove();
void MoveSpeedometer();
void MoveControls();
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
    std::string name;
    Look look;
};
// None hides it. Any thread.
void ShowTargetBar(const std::optional<TargetBar>& bar);
// One line in the middle of the screen, driving or not, until called with an empty one. Any thread.
void Announce(std::string text, const Look& look);

}
