#pragma once

#include "RollRules.h"

// The front-wheel hop (catalog `hop_height`, C / left-stick click): a press with the front axle's wheels and a rear one on the ground
// kicks the chassis' pitch up about its rear wheels, as a rider pulling a wheelie, so the front axle rises `hop_height`
// and comes back down on its wheels. The kick is a velocity change, so the mass never enters; it is found by running the
// pivot forward under gravity, Havok's spin damper and the roll-over assist (RollRules.h), which would otherwise eat
// most of a short vehicle's hop. A two-wheeler (`lean_node`) goes up whole instead, both wheels off the ground (Leap).
// Pure math in Havok units (metres, seconds, radians).
namespace vehicles::hop {

// From one hop until the next may start: it is back on its wheels by then, so hops cannot climb on each other.
inline constexpr float kCooldownSeconds = 1.5F;
// The most it pitches up: a short wheelbase lifts its front less, far short of tipping over backwards.
inline constexpr float kMaxPitchDeg = 15.0F;
// A shorter wheelbase (metres) does not hop.
inline constexpr float kMinWheelbase = 0.3F;

// C / left-stick click hop a vehicle that hops (Hops, VehicleRules.h): no vehicle that hops binds them otherwise, the stick
// click being only a second forward boost on a boost vehicle, which does not hop. Not X: the controls panel would draw it
// as the gamepad's X (PadKeyOf).
inline Control MapHopButton(Device device, std::uint32_t code)
{
    const bool hop = (device == Device::kKeyboard && code == codes::kC) || (device == Device::kGamepad && code == codes::kLStick);
    return hop ? Control::kHop : MapButton(device, code);
}

// The chassis seen from its rear axle's contact, in the chassis frame (metres): the front axle ahead of it, and the
// centre of mass ahead of it and over it.
struct Pivot {
    float wheelbase = 0, ahead = 0, over = 0;
};

// What turns the chassis back down: its pitch inertia per kg (m^2), gravity with the extra gravity (m/s^2 down), Havok's
// spin damper (Physics) and the roll-over assist, with `frontWheels` of its `wheels` off the ground.
struct Body {
    float unitInertiaPitch = 1.0F, gravity = 9.8F;
    float normalSpinDamping = 0.0F, collisionSpinDamping = 4.0F, collisionThreshold = 1.0F;
    Reorient reorient;
    std::size_t frontWheels = 2, wheels = 4;
};

// The chassis' pitch rate (rad/s about its right axis, nose up) and its centre of mass's climb (m/s along its up): the
// turn about the rear contact.
struct Kick {
    float pitchRate = 0, climb = 0;
};

inline constexpr float kStep = 1.0F / 120.0F;

struct Arc {
    float peak = 0, peakPitch = 0, landed = 0;
};

// The front axle's highest rise (metres), the most it pitched (radians) and when it was down again (seconds; 0: not
// within 5 s) after a kick of `pitchRate`.
inline Arc Run(float pitchRate, const Pivot& p, const Body& b)
{
    const float inertia = b.unitInertiaPitch + p.ahead * p.ahead + p.over * p.over;
    roll::LiftWatch lift;
    Arc arc;
    float angle = 0, rate = pitchRate;
    for (int i = 1; i <= int(5.0F / kStep); ++i) {
        rate -= b.gravity * (p.ahead * std::cos(angle) - p.over * std::sin(angle)) / inertia * kStep;
        const bool fast = rate * rate > b.collisionThreshold * b.collisionThreshold;
        rate *= std::max(0.0F, 1.0F - kStep * (fast ? b.collisionSpinDamping : b.normalSpinDamping));
        const Basis chassis = RotateX(angle);
        const auto down = lift.Down(b.wheels - std::min(b.frontWheels, b.wheels), b.wheels, kStep);
        rate += Dot(roll::Nudge(b.reorient, chassis, chassis.c0 * rate, down, b.wheels, kStep), chassis.c0);
        angle += rate * kStep;
        if (angle <= 0) {
            arc.landed = float(i) * kStep;
            break;
        }
        arc.peak = std::max(arc.peak, p.wheelbase * std::sin(angle));
        arc.peakPitch = std::max(arc.peakPitch, angle);
    }
    return arc;
}

// The kick that lifts the front axle `height` (capped at kMaxPitchDeg of pitch); none for a wheelbase too short or a
// centre of mass not ahead of the rear axle.
inline std::optional<Kick> KickFor(float height, const Pivot& p, const Body& b)
{
    if (!(height > 0) || p.wheelbase < kMinWheelbase || !(p.ahead > 0) || !(b.gravity > 0) || !(b.unitInertiaPitch > 0)) return std::nullopt;
    const float target = std::min(height, p.wheelbase * std::sin(kMaxPitchDeg * kDegToRad));
    float lo = 0, hi = 20.0F;
    if (Run(hi, p, b).peak < target) return std::nullopt;
    for (int i = 0; i < 24; ++i) {
        const float mid = 0.5F * (lo + hi);
        (Run(mid, p, b).peak < target ? lo : hi) = mid;
    }
    return Kick{hi, hi * p.ahead};
}

// A two-wheeler's hop: the climb (m/s) to add to `climbing`, what it already climbs at, for it to rise `height` under
// `gravity`. One thrown up by a bump gets only the rest.
inline float Leap(float height, float gravity, float climbing)
{
    return height > 0 && gravity > 0 ? std::max(0.0F, std::sqrt(2.0F * gravity * height) - std::max(0.0F, climbing)) : 0.0F;
}

}
