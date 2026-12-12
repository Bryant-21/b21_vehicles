#pragma once

#include "RiderRules.h"

// The roll-over assist (catalog `reorient`, [Vehicles] bRollAssist): each driven
// frame the chassis' angular velocity gets a nudge that turns its up toward the world's, about its roll axis and a
// little about its pitch axis, damped on those two rates only so the steering's yaw is left alone. Weak on all its
// wheels near level, so driving and climbing feel as before; stronger as it tips or its wheels leave the ground; in the
// air it levels the chassis so a jump lands on the wheels. Pure math in Havok units (radians, seconds).
namespace vehicles::roll {

// Share of the catalog strength with every wheel down and the chassis near level.
inline constexpr float kLevelShare = 0.1F;
// On the ground the share ramps from kLevelShare to all of it as the roll goes from onset to full (degrees); pitch the
// same past a steep climb's, so a hill is not pushed nose-down.
inline constexpr float kRollOnsetDeg = 20.0F, kRollFullDeg = 50.0F, kPitchOnsetDeg = 35.0F, kPitchFullDeg = 60.0F;
// Pitch's weight against roll's: a little on the ground, more in the air (to land on all the wheels).
inline constexpr float kGroundPitch = 0.25F, kAirPitch = 0.6F;
// Tilt from upright (degrees) over which it lets go: on its side or roof the vehicle is the unstuck key's.
inline constexpr float kLetGoFromDeg = 70.0F, kLetGoDeg = 100.0F;
// A load hitch's frame time would overshoot the damping.
inline constexpr float kMaxStep = 0.1F;

// Wheels count as off the ground only once some have been off this long: a short-travel vehicle's tyres (the
// tractors', the forklift's, the bicycle's) leave it for a frame or two on every bump, and the share would jump with them.
inline constexpr float kLiftSeconds = 0.1F;
struct LiftWatch {
    float off = 0;
    // How many of `wheels` to count as down this frame: all of them until some have been off kLiftSeconds.
    std::size_t Down(std::size_t down, std::size_t wheels, float dt)
    {
        off = down >= wheels ? 0.0F : off + dt;
        return off >= kLiftSeconds ? down : wheels;
    }
};

inline float Ramp(float x, float from, float to) { return std::clamp((x - from) / (to - from), 0.0F, 1.0F); }

// The signed angle (radians, right-handed about `axis`, a unit chassis axis) that turns the chassis' `up` onto the
// world's up seen across that axis, times how level the axis lies: about a standing axis no
// turn brings up nearer, and the angle there flips with every wobble.
inline float AngleAbout(Vec3 axis, Vec3 up)
{
    const Vec3 across = kUp - axis * Dot(kUp, axis);
    return across.Length() * std::atan2(Dot(Cross(up, across), axis), Dot(up, across));
}

// The change of the chassis' angular velocity (world axes, rad/s) over `dt` seconds: `chassis` its axes, `spin` its
// angular velocity (world axes), `down` of its `wheels` on the ground.
inline Vec3 Nudge(const Reorient& tuning, const Basis& chassis, Vec3 spin, std::size_t down, std::size_t wheels, float dt)
{
    const float tilt = std::acos(std::clamp(chassis.c2.z, -1.0F, 1.0F)) / kDegToRad;
    const float hold = 1.0F - Ramp(tilt, kLetGoFromDeg, kLetGoDeg);
    if (hold <= 0 || dt <= 0 || wheels == 0) return {};
    dt = std::min(dt, kMaxStep);
    const float roll = AngleAbout(chassis.c1, chassis.c2), pitch = AngleAbout(chassis.c0, chassis.c2);
    float rollShare = 1.0F, pitchShare = kAirPitch;
    if (down > 0) {
        const float lifted = float(wheels - std::min(down, wheels)) / float(wheels);
        const auto share = [&](float angle, float onset, float full) {
            return kLevelShare + (1.0F - kLevelShare) * std::max(lifted, Ramp(std::abs(angle) / kDegToRad, onset, full));
        };
        rollShare = share(roll, kRollOnsetDeg, kRollFullDeg);
        pitchShare = kGroundPitch * share(pitch, kPitchOnsetDeg, kPitchFullDeg);
    }
    const auto about = [&](Vec3 axis, float angle, float share) {
        return axis * (share * (tuning.strength * angle - tuning.damping * Dot(spin, axis)) * dt);
    };
    return (about(chassis.c1, roll, rollShare) + about(chassis.c0, pitch, pitchShare)) * hold;
}

}
