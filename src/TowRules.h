#pragma once

#include "LiftRules.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <span>

// A tow truck's hook (catalog `hook.tow`), the engine-free half (Tow.inl drives it): the nearer end of a parked vehicle hangs on
// the hook and its other axle rolls behind. Its body is keyframed, as one on a crane is (LiftRules.h), so what makes it a towed
// car is here: the rolling axle only ever goes the way its wheels point. Game units, seconds, radians; headings FO4's.
namespace vehicles::tow {

enum class Refusal : std::uint8_t { kNone, kNotTowable, kTooHeavy, kTooBig, kTrailer, kCarried, kRidden };

// `box`: its bounds. `carried`: on a ferry, a trailer, a ship or another hook.
inline Refusal RefusalOf(const Hook& hook, const Config& load, const Box& box, bool ridden, bool carried)
{
    if (load.wheels.size() < 3 || !load.leanNode.empty() || load.boat || load.airship || load.mech || load.plane || load.rotor || load.hover || load.rider.sidecar)
        return Refusal::kNotTowable;
    if (load.trailer) return Refusal::kTrailer;
    if (load.physics.mass > hook.tow->maxMass) return Refusal::kTooHeavy;
    if (box.max.x - box.min.x > hook.maxWidth || box.max.z - box.min.z > hook.maxHeight) return Refusal::kTooBig;
    if (carried) return Refusal::kCarried;
    return ridden ? Refusal::kRidden : Refusal::kNone;
}

// Where a load is held and rolls, in its own frame: `attach` on its bumper, `lifted` and `axle` the ground under the axle that
// leaves it and the one that stays (z: the tyres' foot), half the `track` to either side.
struct Rig {
    Vec3 attach, lifted, axle;
    float track = 0, radius = 0;
    bool front = true;
};

// Bumper height over the ground.
inline constexpr float kAttachHeight = 45.0F;

// `hubs`: its wheels' centres, its frame; none on a wreck that lost its nodes, which goes by its bounds.
inline Rig RigOf(const Box& box, std::span<const Vec3> hubs, float foot, float radius, bool front)
{
    float low = std::lerp(box.min.y, box.max.y, 0.2F), high = std::lerp(box.min.y, box.max.y, 0.8F), track = (box.max.x - box.min.x) * 0.4F;
    if (hubs.size() >= 3) {
        const auto [a, b] = std::ranges::minmax(hubs, {}, &Vec3::y);
        const float middle = (a.y + b.y) * 0.5F;
        // A pair of axles close together rolls about its middle.
        std::array<float, 2> sum{};
        std::array<int, 2> count{};
        track = 0;
        for (const auto& hub : hubs) {
            sum[hub.y > middle] += hub.y;
            ++count[hub.y > middle];
            track = std::max(track, std::abs(hub.x));
        }
        if (count[0] && count[1]) low = sum[0] / float(count[0]), high = sum[1] / float(count[1]);
    }
    const float bumper = front ? box.max.y : box.min.y;
    return {.attach = {0, bumper, foot + std::min(kAttachHeight, (box.max.z - foot) * 0.5F)}, .lifted = {0, front ? high : low, foot},
        .axle = {0, front ? low : high, foot}, .track = std::max(track, 1.0F), .radius = std::max(radius, 1.0F), .front = front};
}

// How far a towed vehicle may be turned from straight behind the truck before its nose meets the truck's tail, and how much of
// that one may be when it is hooked.
inline constexpr float kMostFold = 55.0F * kDegToRad, kMostCrooked = 40.0F * kDegToRad;
// How far off the hook (across the ground) its bumper may be to be hooked.
inline constexpr float kHookReach = 130.0F;
// How far over it: a raised boom holds the hook some 160 over the ground.
inline constexpr float kHookHeight = 250.0F;
// Tyres and springs even out the ground under the rolling axle at this rate (1/s).
inline constexpr float kSettles = 10.0F;

// The way from its rolling end to the hook, from its heading.
inline float PullHeading(const Rig& rig, float heading) { return rig.front ? heading : heading + kPi; }

inline float Fold(const Rig& rig, float heading, float truck) { return std::remainder(PullHeading(rig, heading) - truck, 2.0F * kPi); }

enum class Fit : std::uint8_t { kFits, kFar, kCrooked };
inline Fit FitOf(const Rig& rig, Vec3 at, const Basis& axes, Vec3 hook, float truck)
{
    const Vec3 off = at + axes.Apply(rig.attach) - hook;
    if (std::hypot(off.x, off.y) > kHookReach || std::abs(off.z) > kHookHeight) return Fit::kFar;
    return std::abs(Fold(rig, UprightHeading(axes), truck)) <= kMostCrooked ? Fit::kFits : Fit::kCrooked;
}

struct Towed {
    Rig rig;
    // Where the ground under its rolling axle is, and what its bumper still is from the hook.
    Vec3 axle, lag;
    float heading = 0, spin = 0;
    // The ground's height under the left and right rolling wheel.
    std::optional<std::array<float, 2>> ground;
};

inline Towed Take(const Rig& rig, Vec3 at, const Basis& axes, Vec3 hook)
{
    return {.rig = rig, .axle = at + axes.Apply(rig.axle), .lag = at + axes.Apply(rig.attach) - hook, .heading = UprightHeading(axes)};
}

// Straight behind the truck, for one that was moved with it (fast travel, a door, the unstuck key).
inline Towed Behind(const Rig& rig, Vec3 hook, float truck)
{
    const Vec3 back = RotateZ(-truck).Apply({0, -std::abs(rig.attach.y - rig.axle.y), 0});
    return {.rig = rig, .axle = hook + back, .heading = std::remainder(rig.front ? truck : truck - kPi, 2.0F * kPi)};
}

// The rolling wheels' feet, across the ground, for the picks under them.
inline std::array<Vec3, 2> Feet(const Towed& t)
{
    const Vec3 right = RotateZ(-t.heading).Apply({t.rig.track, 0, 0});
    return {t.axle - right, t.axle + right};
}

struct Pulled {
    lift::Stand stand;
    // Its lifted wheels are back on the ground.
    bool down = false;
};

// One frame. `ground`: under Feet's two; `under`: under its lifted axle. None (off an edge): level
// with the hook, so it goes down with its truck.
inline Pulled Step(Towed& t, Vec3 hook, float truck, std::array<std::optional<float>, 2> ground, std::optional<float> under, float dt)
{
    const float far = t.lag.Length(), step = lift::kHoistSpeed * dt;
    t.lag = far > step ? t.lag * ((far - step) / far) : Vec3{};
    Vec3 held = hook + t.lag;

    const float level = held.z - t.rig.attach.z + t.rig.axle.z;
    std::array<float, 2> now = t.ground.value_or(std::array{ground[0].value_or(t.axle.z), ground[1].value_or(t.axle.z)});
    const float ease = 1.0F - std::exp(-kSettles * dt);
    for (std::size_t i = 0; i < 2; ++i) now[i] += (ground[i].value_or(level) - now[i]) * ease;
    t.ground = now;
    const float foot = (now[0] + now[1]) * 0.5F;
    // The boom cannot push its bumper lower than it is with its wheels down.
    const float share = (t.rig.attach.y - t.rig.axle.y) / (t.rig.lifted.y - t.rig.axle.y);
    const float lowest = foot + (under.value_or(foot) - foot) * share + t.rig.attach.z - t.rig.lifted.z;
    const bool down = held.z <= lowest;
    held.z = std::max(held.z, lowest);

    // The axle follows the hook along the line between them, never sideways: a tractrix.
    const Vec3 last = t.axle, line = held - t.axle;
    const float turned = std::hypot(line.x, line.y) > 1.0F ? Heading(line) : PullHeading(t.rig, t.heading);
    const float pull = truck + std::clamp(std::remainder(turned - truck, 2.0F * kPi), -kMostFold, kMostFold);
    t.heading = std::remainder(t.rig.front ? pull : pull - kPi, 2.0F * kPi);

    // Its bumper on the hook and its rolling tyres on the ground.
    const Vec3 onGround{0, t.rig.axle.y, 0}, bumper{0, t.rig.attach.y, t.rig.attach.z - t.rig.axle.z};
    const float pitch = HitchPitch({0, 0, held.z - foot}, bumper, onGround);
    const float roll = std::atan2(now[0] - now[1], 2.0F * t.rig.track);
    const Basis axes = Compose(RotateZ(-t.heading), Compose(RotateX(pitch), RotateY(roll)));
    const Vec3 at = held - axes.Apply(t.rig.attach);
    t.axle = at + axes.Apply(t.rig.axle);

    const Vec3 ahead = RotateZ(-t.heading).Apply({0, 1, 0});
    t.spin = std::remainder(t.spin + Dot(t.axle - last, ahead) / t.rig.radius, 2.0F * kPi);
    return {{at, t.heading, axes}, down};
}

// The boom (Config::lift's 0 up to 1 down): down to take or to set down, else where it carries, else up.
inline float BoomTarget(const Hook::Tow& tow, bool reaching, bool loaded) { return reaching ? 1.0F : loaded ? tow.carry : 0.0F; }

// The truck did not drive there: it was moved.
inline bool Moved(float moved, float dt) { return lift::Jumped(moved, dt); }
}
