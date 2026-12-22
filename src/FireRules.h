#pragma once

#include "VehicleRules.h"

#include <algorithm>
#include <optional>

// A badly damaged vehicle burns (Fire.cpp places the fire): below `share` of its health it carries a vanilla fire with
// its crackle, until it is repaired above that or, wrecked, for a last kWreckSeconds. Pure rules.
namespace vehicles::fire {
// [Vehicles] fCriticalFire: the share of its health below which a vehicle burns. Above the engine's own burn stage
// (kFirePercent, 20%), which takes a vehicle down to its wreck in kBurnSeconds: from 25% to 20% it burns and keeps
// going; under 20% it burns down.
inline constexpr float kDefaultShare = 0.25F;
// A burning vehicle that is wrecked keeps its fire this long over the explosion, then the char shader is left.
inline constexpr float kWreckSeconds = 8.0F;

struct Symptoms {
    bool steam = false, sparks = false, smoke = false;
    float severity = 0, fuelUse = 1.0F;
};

inline Symptoms SymptomsOf(const Config& c, std::optional<float> condition, bool leaks)
{
    if (!c.fuel || c.fuelType == fuel::Type::kFood || IsCreature(c) || !condition || *condition <= 0 || *condition >= 0.65F) return {};
    const bool liquid = c.fuelType == fuel::Type::kCoolant || c.fuelType == fuel::Type::kOil;
    const bool smoke = *condition < kSmokePercent / 100.0F;
    const float severity = std::clamp((0.5F - *condition) / (0.5F - kFirePercent / 100.0F), 0.0F, 1.0F);
    return {.steam = liquid && !smoke, .sparks = !liquid || smoke, .smoke = smoke, .severity = severity,
        .fuelUse = 1.0F + (leaks && liquid ? 0.15F * severity : 0.0F)};
}

// One burning vehicle's state between frames: how long its wreck has left to burn, none until it is wrecked.
struct Burning {
    std::optional<float> wreckLeft;
};

// Whether a vehicle in `condition` (Condition(): none with health off or for anything else, 0 a wreck) starts to burn.
inline bool Ignites(float share, std::optional<float> condition) { return condition && *condition > 0.0F && *condition < share; }

// One frame of a burning vehicle: false once its fire goes out (repaired to `share` or above, health off, gone, or
// wrecked kWreckSeconds ago).
inline bool KeepsBurning(Burning& b, float share, std::optional<float> condition, float delta)
{
    if (!condition || *condition >= share) return false;
    if (*condition > 0.0F) {
        b.wreckLeft.reset();
        return true;
    }
    if (!b.wreckLeft) b.wreckLeft = kWreckSeconds;
    *b.wreckLeft -= delta;
    return *b.wreckLeft > 0.0F;
}

// Which vanilla fire and how big, from the vehicle's object bounds: under kSmallLength it is the small fire, else the
// medium one, each scaled from the length it suits (a coupe's for the medium) and kept within kMinScale..kMaxScale.
inline constexpr float kSmallLength = 300.0F, kSmallFits = 200.0F, kMediumFits = 500.0F, kMinScale = 0.6F, kMaxScale = 1.8F;
struct Size {
    bool small;
    float scale;
};
inline Size SizeFor(const Box& box)
{
    const float length = std::max(box.max.x - box.min.x, box.max.y - box.min.y);
    const bool small = length < kSmallLength;
    return {small, std::clamp(length / (small ? kSmallFits : kMediumFits), kMinScale, kMaxScale)};
}

// Where the fire sits, chassis space: the middle of the bounds, kHeight of the way up (about the bonnet's top on a car),
// so the flames come up through the body and over the roof.
inline constexpr float kHeight = 0.6F;
inline Vec3 SeatOf(const Box& box)
{
    const Vec3 middle = box.Middle();
    return {middle.x, middle.y, box.min.z + (box.max.z - box.min.z) * kHeight};
}
}
