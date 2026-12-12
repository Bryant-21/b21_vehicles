#pragma once

#include "VehicleRules.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <vector>

// A broadside: the view looks out to a side and the battery on it fires its guns in a ripple, each a cannonball square
// to the hull. Pure math (chassis frame: +X right, +Y ahead, +Z up, game units); Vehicles.cpp does the firing.
namespace vehicles::broadside {

inline constexpr float kBearDeg = 60, kMinElevationDeg = -10, kMaxElevationDeg = 30, kClearance = 30;

// `view` (Bearing, Elevation) is the world camera direction.
// The side the level view points out of, within kBearDeg of abeam; a view ahead or astern, or straight up, has none.
inline std::optional<Side> Bearing(const Basis& chassis, Vec3 view)
{
    const Vec3 local = chassis.ApplyInverse(view);
    const float level = std::hypot(local.x, local.y);
    if (level < 1e-4F) return std::nullopt;
    if (std::atan2(std::abs(local.y), std::abs(local.x)) > kBearDeg * kDegToRad) return std::nullopt;
    return local.x < 0 ? Side::kPort : Side::kStarboard;
}

// The view's pitch above the chassis' deck (its X-Y plane) on the side it looks to, radians. So a level view fires level
// in the world however the ship is heeled or pitched, as GunDirection raises the shot about the chassis' forward axis.
inline float Elevation(const Basis& chassis, Vec3 view)
{
    const Vec3 local = chassis.ApplyInverse(view);
    return std::clamp(std::atan2(local.z, std::abs(local.x)), kMinElevationDeg * kDegToRad, kMaxElevationDeg * kDegToRad);
}

inline float SideSign(Side side) { return side == Side::kPort ? -1.0F : 1.0F; }

inline Vec3 GunDirection(const Basis& chassis, Side side, float elevation)
{
    return chassis.Apply({SideSign(side) * std::cos(elevation), 0, std::sin(elevation)});
}

// Moved out sideways, not along the shot, so the ball clears the hull whatever its elevation or the ship's heel.
inline Vec3 BallStart(const Basis& chassis, Vec3 origin, Vec3 port, Side side, float halfBeam)
{
    port.x = SideSign(side) * (halfBeam + kClearance);
    return origin + chassis.Apply(port);
}

inline Vec3 BallVelocity(Vec3 direction, float muzzleSpeed, Vec3 shipVelocity) { return direction * muzzleSpeed + shipVelocity; }

// The guns that should have fired `sinceStart` seconds in: the first at 0, the last at `rippleSeconds`.
inline std::size_t GunsDue(float sinceStart, std::size_t guns, float rippleSeconds)
{
    if (sinceStart < 0 || guns == 0) return 0;
    if (guns == 1 || rippleSeconds <= 0 || sinceStart >= rippleSeconds) return guns;
    return std::min(guns, static_cast<std::size_t>(sinceStart / rippleSeconds * static_cast<float>(guns - 1)) + 1);
}

// The ball's positions every `step` seconds from `from` until `maxLength` units of path; the last point may pass it by up
// to one step. `gravity` is in game units/s^2 (a PROJ's gravity multiplier x 9.8 m/s^2 x kHavokToGame).
inline std::vector<Vec3> BallPath(Vec3 from, Vec3 velocity, float gravity, float step, float maxLength)
{
    std::vector<Vec3> path{from};
    if (step <= 0) return path;
    float length = 0;
    for (std::size_t i = 0; i < 100000 && length < maxLength; ++i) {
        velocity = velocity - kUp * (gravity * step);
        const Vec3 next = path.back() + velocity * step;
        length += (next - path.back()).Length();
        path.push_back(next);
    }
    return path;
}

}  // namespace vehicles::broadside
