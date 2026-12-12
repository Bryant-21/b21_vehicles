#pragma once

#include "RiderRules.h"
#include "VehicleRules.h"

#include <optional>
#include <vector>

// The door guns companions man (the catalog's `gunners`), without the game.
namespace vehicles::gunner {

inline constexpr Aim kRate{150.0F * kDegToRad, 110.0F * kDegToRad};
// How near its target the barrel must point before the gunner fires, and how far a round strays.
inline constexpr float kOnTarget = 4.0F * kDegToRad, kSpread = 1.2F * kDegToRad;
// Seconds between looks round for a target.
inline constexpr float kLookSeconds = 0.3F;
inline constexpr float kSpinPerSecond = 20.0F;

// The door's axes (its line out along +Y) in the chassis'.
inline Basis Door(const DoorGun& gun) { return RotateZ(-gun.facingDeg * kDegToRad); }

// The aim at `local` (from the muzzle, the door's axes), or none past the gun's arc.
inline std::optional<Aim> AimInArc(Vec3 local, const HullArc& arc)
{
    const Aim aim = AimAngles(local), held = HullGunAim(aim, arc);
    if (aim.yaw != held.yaw || aim.pitch != held.pitch) return std::nullopt;
    return aim;
}

inline GunAim Step(GunAim gun, Aim target, float dt)
{
    // An arc never goes round the back, so the yaw never takes the short way there.
    Slew(gun.at.yaw, gun.rate.yaw, target.yaw, kRate.yaw, dt, false);
    Slew(gun.at.pitch, gun.rate.pitch, target.pitch, kRate.pitch, dt, false);
    return gun;
}

inline bool OnTarget(Aim at, Aim target) { return std::hypot(at.yaw - target.yaw, at.pitch - target.pitch) < kOnTarget; }

// Where the gunner stands (chassis frame) behind grips whose middle is at `grips`, facing the way the gun is turned.
inline Vec3 Stand(const DoorGun& gun, Vec3 grips, float yaw)
{
    const Vec3 at = grips - Compose(Door(gun), RotateZ(-yaw)).c1 * gun.stand;
    return {at.x, at.y, gun.floor};
}

}
