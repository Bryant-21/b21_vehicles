#pragma once

#include "VehicleRules.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string_view>

// The aiming reticle's shape by weapon type, and its bloom: the cone a vehicle gun's shots stray in, which opens as it
// fires, moves and turns and settles when still. The HUD draws the same cone the shots use.
namespace vehicles::reticle {

enum class Style : std::uint8_t { kRing, kCross, kCannon, kMissile, kFlame, kBomb, kDot };
// Catalog `crosshair` and [Vehicles] sReticleStyle names, in Style's order.
inline constexpr std::array<std::string_view, 7> kStyleNames{"ring", "cross", "cannon", "missile", "flame", "bomb", "dot"};

inline std::optional<Style> StyleNamed(std::string_view name)
{
    for (std::size_t i = 0; i < kStyleNames.size(); ++i)
        if (name == kStyleNames[i]) return static_cast<Style>(i);
    return std::nullopt;
}

// A catalog `crosshair` that names no style is a picture under Data (PNG or DDS).
inline bool IsPicture(std::string_view crosshair) { return !crosshair.empty() && !StyleNamed(crosshair); }

// Seconds between shots at or under which a gun is a machine gun, and from which it is a cannon.
inline constexpr float kMachineGunShotSeconds = 0.3F, kCannonShotSeconds = 1.0F;

// `shotSeconds`: the gun's time between shots (its `shot_seconds`, else its WEAP's attack delay).
inline Style StyleOf(const Weapon& w, float shotSeconds)
{
    if (const auto named = StyleNamed(w.crosshair)) return *named;
    if (w.stream) return Style::kFlame;
    if (w.drop) return Style::kBomb;
    if (w.lob || w.hurled || w.guidedTurnDegPerS) return Style::kMissile;
    if (w.shell || !w.warheads.empty() || w.reloadSeconds > 0 || shotSeconds >= kCannonShotSeconds) return Style::kCannon;
    if (shotSeconds <= kMachineGunShotSeconds) return Style::kCross;
    return Style::kRing;
}

// The cone (full angle from the line to its edge, degrees) at rest and fully bloomed, the bloom one shot adds (0..1)
// and how fast it settles (bloom per second): a gun that fires faster than it settles opens all the way.
struct Spread {
    float restDeg = 0, maxDeg = 0, kick = 0, settlePerS = 1;
};

inline Spread SpreadOf(Style style)
{
    switch (style) {
    case Style::kCross: return {0.4F, 3.0F, 0.12F, 0.6F};
    case Style::kCannon: return {0.15F, 1.5F, 1.0F, 0.8F};
    case Style::kMissile: return {0.3F, 2.0F, 0.5F, 1.0F};
    case Style::kFlame: return {1.5F, 4.0F, 0.08F, 0.8F};
    // A bomb falls from the vehicle's own velocity.
    case Style::kBomb: return {};
    default: return {0.3F, 2.5F, 0.3F, 1.2F};
    }
}

// Moving at kFullMoveSpeed (m/s) holds the bloom at kMoveBloom, the guns turning at kFullTurnDegPerS at kTurnBloom; it
// opens toward that at kOpenPerS.
inline constexpr float kFullMoveSpeed = 20.0F, kMoveBloom = 0.5F, kFullTurnDegPerS = 60.0F, kTurnBloom = 0.5F, kOpenPerS = 3.0F;
// Aimed down the sight or with the aim key the cone is this much of the hip's.
inline constexpr float kAimedCone = 0.5F;

inline float StepBloom(float bloom, const Spread& s, bool fired, float speed, float turnDegPerS, float delta)
{
    const float moving = std::min(1.0F, speed / kFullMoveSpeed) * kMoveBloom + std::min(1.0F, turnDegPerS / kFullTurnDegPerS) * kTurnBloom;
    bloom = bloom > moving ? std::max(moving, bloom - s.settlePerS * delta) : std::min(moving, bloom + kOpenPerS * delta);
    return std::clamp(bloom + (fired ? s.kick : 0.0F), 0.0F, 1.0F);
}

inline float ConeDeg(float bloom, const Spread& s, bool aiming)
{
    return (s.restDeg + (s.maxDeg - s.restDeg) * std::clamp(bloom, 0.0F, 1.0F)) * (aiming ? kAimedCone : 1.0F);
}

// Any unit vector square to `direction` (a unit vector).
inline Vec3 Square(Vec3 direction)
{
    const Vec3 across = std::abs(direction.z) < 0.99F ? kUp : kRight;
    const Vec3 side{direction.y * across.z - direction.z * across.y, direction.z * across.x - direction.x * across.z, direction.x * across.y - direction.y * across.x};
    return side * (1.0F / side.Length());
}

// `direction` (a unit vector) strayed within a cone of `coneDeg`: `u`, `v` uniform in [0, 1), spread evenly over the
// cone's disc.
inline Vec3 Stray(Vec3 direction, float coneDeg, float u, float v)
{
    if (coneDeg <= 0) return direction;
    const Vec3 a = Square(direction);
    const Vec3 b{direction.y * a.z - direction.z * a.y, direction.z * a.x - direction.x * a.z, direction.x * a.y - direction.y * a.x};
    const float off = std::tan(coneDeg * kDegToRad) * std::sqrt(u), turn = 2.0F * kPi * v;
    const Vec3 out = direction + a * (off * std::cos(turn)) + b * (off * std::sin(turn));
    return out * (1.0F / out.Length());
}

}  // namespace vehicles::reticle
