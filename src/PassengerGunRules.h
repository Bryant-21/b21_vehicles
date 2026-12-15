#pragma once

#include "GunnerRules.h"
#include "RideGunRules.h"

#include <optional>
#include <span>

// Companions firing their own pistols from their seats (Vehicles.cpp PassengerGun, the catalog's seats[].gun), without the
// game. Game units; a seat's axes are its facing's (SeatFacing).
namespace vehicles::passengergun {

// How far they shoot, as raiders from the saddle do.
inline constexpr float kRange = 3000.0F;
// The shoulder the arm reaches from, over a seated rider's origin.
inline constexpr Vec3 kShoulder{12.0F, 0.0F, 72.0F};
// How near a shot may pass someone else aboard, seen from above.
inline constexpr float kBodyRadius = 22.0F;

// The aim at `local` (from the shoulder, the seat's axes), or none outside the seat's arc or the arm's reach up and down.
inline std::optional<Aim> AimInSeat(Vec3 local, const SeatGun& gun)
{
    const Aim aim = AimAngles(local);
    if (aim.yaw < gun.fromDeg * kDegToRad || aim.yaw > gun.toDeg * kDegToRad || aim.pitch < -ridegun::kAimDown || aim.pitch > ridegun::kAimUp) return std::nullopt;
    return aim;
}

// Whether a shot from `from` to `to` passes clear of everyone else aboard, whose origins are `others` (chassis frame).
inline bool ClearOfRiders(Vec3 from, Vec3 to, std::span<const Vec3> others)
{
    const Vec3 way{to.x - from.x, to.y - from.y, 0};
    const float length = way.Length();
    if (length < 1.0F) return false;
    return std::ranges::none_of(others, [&](Vec3 body) {
        const Vec3 off{body.x - from.x, body.y - from.y, 0};
        const float along = std::clamp(Dot(off, way) / length, 0.0F, length);
        return (off - way * (along / length)).Length() < kBodyRadius;
    });
}

}
