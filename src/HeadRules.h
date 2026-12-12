#pragma once

#include "RiderRules.h"

// First-person head sway ([Vehicles] bHeadSway, on by default): the driver's head, which is the view, rides the
// third-person rider's springs (StepSway on the felt acceleration, the catalog's rider.looseness x fRiderLooseness) at
// a lean of its own, smaller than any catalog's body lean. Pure math; Vehicles.cpp moves the seat by the shift and
// turns the first-person camera by the nod and roll.
namespace vehicles {

// Degrees the head leans per g felt in the seat (LeanFor: away from a turn's centre, forward under braking at 0.6 of it).
inline constexpr float kHeadDegPerG = 4.0F;
// The head leans with the upper body, about the hips this far under the eye (game units, about 70 cm).
inline constexpr float kHeadPivot = 50.0F;
// The most the head nods or rolls on its own (a hard crash would otherwise throw the view about).
inline constexpr float kHeadTurnMax = 5.0F * kDegToRad;
// A rider keeps the head nearer level than a leaning two-wheeler: the view rolls this share of the bike's lean.
inline constexpr float kHeadFollowsLean = 0.5F;

struct Head {
    // The eye's move from the seat's place (seat axes: x right, y forward, z up; game units).
    Vec3 shift;
    // Radians: the nod, positive forward (the view drops); the roll, positive with the top of the head to the right.
    float nod = 0, roll = 0;
};

// The acceleration the head sways on. A two-wheeler's rider leans with the bike, so its turns press them into the
// seat instead of throwing the head sideways.
inline Vec3 HeadFelt(Vec3 felt, bool leans) { return leans ? Vec3{0, felt.y, felt.z} : felt; }

// The head on sway `s`, riding a two-wheeler leaned `bodyLean` (radians, as AxisRotation about forward; the seat, and
// so the eye, already lean with it).
inline Head HeadOf(const Sway& s, float bodyLean)
{
    const float nod = std::clamp(s.lean.pitch, -kHeadTurnMax, kHeadTurnMax);
    const float roll = std::clamp(s.lean.roll, -kHeadTurnMax, kHeadTurnMax);
    return {{std::sin(roll) * kHeadPivot, std::sin(nod) * kHeadPivot, s.bounce}, nod, roll + bodyLean * kHeadFollowsLean};
}

// The view's turn in the seat's axes: rolled about forward, nodded about right.
inline Basis HeadTurn(const Head& h) { return Compose(AxisRotation(kForward, h.roll), AxisRotation(kRight, -h.nod)); }

// bSmoothCamera: the first-person eye takes hills and leans but not each bump. It follows the chassis' tilt and height at
// kSteadyRate (1/s); the height keeps its climb rate, so a long slope does not leave it behind. It stays within
// kSteadyReach (game units) of where it sits, and starts anew when the vehicle is suddenly kSteadyLost away.
inline constexpr float kSteadyRate = 3.0F, kSteadyReach = 6.0F, kSteadyLost = 200.0F;
struct SteadyView {
    Vec3 up{0, 0, 1};
    float height = 0, climb = 0;
    bool started = false;
};

inline void StepSteady(SteadyView& v, Vec3 up, float height, float delta)
{
    if (!std::exchange(v.started, true) || std::abs(height - v.height) > kSteadyLost) {
        v = {up, height, 0.0F, true};
        return;
    }
    const float step = std::clamp(delta, 0.0F, 0.1F);
    v.up = Unit(v.up + (up - v.up) * (1.0F - std::exp(-kSteadyRate * step)));
    v.height += v.climb * step;
    const float miss = height - v.height;
    v.height = std::clamp(v.height + miss * 2.0F * kSteadyRate * step, height - kSteadyReach, height + kSteadyReach);
    v.climb += miss * kSteadyRate * kSteadyRate * step;
}

// The chassis turned upright to `up`, its way kept.
inline Basis Steadied(const Basis& chassis, Vec3 up) { return Compose(ArcRotation(chassis.c2, up), chassis); }

}
