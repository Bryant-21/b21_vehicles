#pragma once

#include "PlaneRules.h"
#include "RiderRules.h"
#include "RotorRules.h"
#include "VehicleRules.h"

#include <optional>
#include <vector>

// The door guns companions, and the player, man (the catalog's `gunners`), without the game.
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

// A bomb bay (a gun with `drop`): its chute gives a bomb a push across of at most this (game units/s) on top of the ship's own velocity,
// so a bombardier can put one on a target a little off the ship's track, hovering or not.
inline constexpr float kMaxToss = 400.0F;

// The velocity (world, game units/s) that lands a bomb let go at `from`, the ship moving at `ship`, on `target` under `g`: it falls at
// least plane::kMinDropSpeed and the time it takes is the lead. None while the push across that needs is over kMaxToss.
inline std::optional<Vec3> BombRelease(Vec3 from, Vec3 ship, Vec3 target, float g)
{
    const float vz = std::min(ship.z, -plane::kMinDropSpeed);
    const float t = plane::FallTime(from.z - target.z, vz, g);
    if (t <= 0) return std::nullopt;
    const Vec3 v{(target.x - from.x) / t, (target.y - from.y) / t, vz};
    if (std::hypot(v.x - ship.x, v.y - ship.y) > kMaxToss) return std::nullopt;
    return v;
}

// Where the gunner stands (chassis frame) behind grips whose middle is at `grips`, facing the way the gun is turned.
inline Vec3 Stand(const DoorGun& gun, Vec3 grips, float yaw)
{
    const Vec3 at = grips - Compose(Door(gun), RotateZ(-yaw)).c1 * gun.stand;
    return {at.x, at.y, gun.floor};
}

// Over where the gunner stands: the eye of the stance (Gunner.hkx; its head is 12.3 higher than the seated driver's).
inline constexpr float kEye = kSeatedEye + 12.3F;

// Where the switch key takes the player from gun `at` (none: the driver's seat): the next of the guns they can take, and
// past the last the driver's seat.
inline std::optional<std::size_t> NextSeat(const std::vector<bool>& free, std::optional<std::size_t> at)
{
    for (std::size_t i = at ? *at + 1 : 0; i < free.size(); ++i)
        if (free[i]) return i;
    return std::nullopt;
}

// Keep the measured motion through a seat change. Replaying held keys would keep accelerating or turning.
struct Course {
    float heading = 0, speed = 0, climb = 0, throttle = 0;

    float Turn(float facing) const { return std::clamp(2.0F * std::remainder(heading - facing, 2.0F * kPi), -1.0F, 1.0F); }
    float Lift(float up, float down) const { return std::clamp(climb / (climb < 0 ? down : up), -1.0F, 1.0F); }

    rotor::Controls Rotor(float facing, const RotorFlight& flight) const
    {
        const bool boost = speed > flight.cruise && flight.boost > flight.cruise;
        const float full = boost ? flight.boost : speed < 0 ? flight.cruise * rotor::kReverseShare : flight.cruise;
        return {std::clamp(speed / full, -1.0F, 1.0F), Turn(facing), Lift(flight.climb, flight.sink), boost};
    }

    AnalogInput Drive(float facing, float along) const
    {
        if (std::abs(speed) < 0.5F) return {};
        const float steer = Turn(facing) * (speed < 0 ? -1.0F : 1.0F);
        return {steer, std::clamp((along - speed) * 0.5F, -1.0F, 1.0F)};
    }
};

// Plan route in a vertibird (Vehicles.cpp StepRoute): a companion flies it while the player rides at a door gun or, with
// no gun to man, in the passenger seat. A person may fly it (not Dogmeat, a super mutant or a robot), from a gun's place
// in power armor too (BoardGunners), but power armor never sits in the passenger seat (RideOf).
inline bool MayPilot(bool person, bool powerArmor, bool doorGuns) { return person && (doorGuns || !powerArmor); }

// The vehicle menu has Plan route, with Fusion Map loaded, for an airship anywhere and for a vertibird landed and parked.
inline bool OffersRoute(bool airship, bool vertibird, bool landed, bool destroyed, bool map)
{
    return map && !destroyed && (airship || (vertibird && landed));
}

// Within this of the destination across the ground (game units) the companion lands.
inline constexpr float kRouteLandReach = 400.0F;

// Only the player at the gun answers these keys. The companion has the wheel.
inline bool WorksAtGun(Control control)
{
    switch (control) {
    case Control::kExit:
    case Control::kAimDownSights:
    case Control::kFire:
    case Control::kTogglePov:
    case Control::kZoomIn:
    case Control::kZoomOut:
    case Control::kSurvey:
    case Control::kHeadlights:
    case Control::kHorn:
    case Control::kGunSeat: return true;
    default: return false;
    }
}

}
