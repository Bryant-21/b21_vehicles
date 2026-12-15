#pragma once

#include "VehicleRules.h"

#include <algorithm>
#include <cmath>

// A sweeper's vacuum (catalog `vacuum`, Vehicles.cpp UpdateVacuum): the fire key switches it on and off; while on, loose
// items ahead are drawn to its mouth and go into the trunk there, and the dead near the mouth are emptied into it.
// Places in game units, the vehicle's frame (+X right, +Y forward, +Z up); speeds in Havok's m/s.
namespace vehicles::vacuum {

// Items are looked for this often; those found are drawn every frame.
inline constexpr float kScanSeconds = 0.25F;
// The most drawn at once: a pile comes in a few scans.
inline constexpr std::size_t kMostDrawn = 40;
// An item this near the mouth is in; a body this near is emptied.
inline constexpr float kTaken = 45.0F, kBodyReach = 120.0F;
// How far behind the mouth it still draws from: what the nose has just driven over.
inline constexpr float kBehind = 60.0F;
// An item's speed toward the mouth, at the reach and at the mouth.
inline constexpr float kFarSpeed = 1.5F, kNearSpeed = 7.0F;
// What running it adds to the engine's load (FuelRules.h).
inline constexpr float kLoad = 0.2F;

// From `at` to the nearest point of the mouth, which is `halfWidth` wide to either side.
inline Vec3 ToMouth(const Vacuum& v, Vec3 at)
{
    return {v.mouth.x + std::clamp(at.x - v.mouth.x, -v.halfWidth, v.halfWidth) - at.x, v.mouth.y - at.y, v.mouth.z - at.z};
}

inline bool InReach(const Vacuum& v, Vec3 at) { return at.y > v.mouth.y - kBehind && ToMouth(v, at).Length() < v.reach; }

// The velocity (vehicle's frame, on top of the vehicle's own) of an item `gap` (ToMouth) from the mouth.
inline Vec3 DrawVelocity(const Vacuum& v, Vec3 gap)
{
    const float distance = gap.Length();
    if (distance < 1.0F) return {};
    const float near = 1.0F - std::clamp(distance / v.reach, 0.0F, 1.0F);
    return gap * ((kFarSpeed + (kNearSpeed - kFarSpeed) * near) / distance);
}
}
