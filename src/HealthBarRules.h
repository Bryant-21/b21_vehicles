#pragma once

#include <optional>
#include <span>

// The health bar of the vehicle an enemy rides ([Vehicles] bEnemyVehicleHealthBar, HealthBar.cpp): who draws it, and where it
// goes under FO4's own enemy health bar. Pure rules.
namespace vehicles::healthbar {

enum class Drawer { kNone, kOurs, kFusionHud };

inline constexpr bool ConfirmHullHit(bool hostile, bool player, bool destroyed, bool hasSource, bool hasProjectile)
{
    return hostile && player && !destroyed && (hasSource || hasProjectile);
}

// Fusion HUD hides FO4's enemy bar and draws its own elsewhere, so where it is loaded ours is never drawn: not beside its
// own, nor with one too old to draw a vehicle's. `takesVehicles`: whether its FUSIONHUD_Actor has the field; none until it
// has asked.
inline constexpr Drawer DrawerOf(bool on, bool fusionHud, std::optional<bool> takesVehicles)
{
    if (!on) return Drawer::kNone;
    if (!fusionHud) return Drawer::kOurs;
    return takesVehicles.value_or(false) ? Drawer::kFusionHud : Drawer::kNone;
}

// A clip of the HUD movie in its parent.
struct Clip {
    float x = 0, y = 0, scaleX = 1, scaleY = 1, alpha = 1;
    bool visible = true;
};

// A clip's corner on the movie's 1280 x 720 stage.
struct Place {
    float x = 0, y = 0, scale = 1, alpha = 1;
};

// `chain`: the clip first, then each parent up to the root. None while any of them is hidden.
inline std::optional<Place> PlaceOf(std::span<const Clip> chain)
{
    if (chain.empty()) return std::nullopt;
    float x = 0, y = 0, scaleX = 1, scaleY = 1, alpha = 1;
    for (const auto& clip : chain) {
        if (!clip.visible) return std::nullopt;
        x = clip.x + x * clip.scaleX;
        y = clip.y + y * clip.scaleY;
        scaleX *= clip.scaleX;
        scaleY *= clip.scaleY;
        alpha *= clip.alpha;
    }
    if (!(alpha > 0) || !(scaleX > 0) || !(scaleY > 0)) return std::nullopt;
    return Place{x, y, scaleX, alpha};
}

}
