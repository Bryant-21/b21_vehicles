#pragma once

#include "BroadsideRules.h"
#include "RiderRules.h"
#include "VehicleRules.h"

#include <algorithm>
#include <cmath>
#include <limits>

// Missiles lobbed from upright tubes (a catalog weapon with `lob`): a shot opens its tube's hatch, climbs straight out of
// it, turns over and comes down where the view's way and pitch say. Pure math in game units and seconds; Vehicles.cpp does the firing.
namespace vehicles::missile {

// A guided missile's velocity one step on (command to line of sight): turned from its way toward `to` by at most
// `maxTurn` radians in the plane of the two, its speed kept. Already within the turn it heads straight at `to`.
inline Vec3 SteerToward(Vec3 velocity, Vec3 at, Vec3 to, float maxTurn)
{
    const float speed = velocity.Length(), reach = (to - at).Length();
    if (speed <= 0 || reach <= 1e-3F || maxTurn <= 0) return velocity;
    const Vec3 way = velocity * (1.0F / speed), want = (to - at) * (1.0F / reach);
    const float angle = std::acos(std::clamp(Dot(way, want), -1.0F, 1.0F));
    if (angle <= maxTurn) return want * speed;
    const Vec3 side = Cross(way, want);
    // Dead behind it the plane is any: it turns up over the top (or sideways when it flies straight up or down).
    const Vec3 axis = side.Length() > 1e-5F ? Unit(side) : Unit(Cross(way, std::abs(way.z) < 0.99F ? kUp : kRight));
    return AxisRotation(axis, maxTurn).Apply(way) * speed;
}

// A hatch takes kHatchSeconds to open its kHatchDeg, and stays open kHatchHold after its missile has left.
inline constexpr float kHatchSeconds = 1.2F, kHatchHold = 2.5F, kHatchDeg = 100.0F;

struct Hatch {
    float open = 0;  // 0 shut .. 1
    float hold = 0;  // seconds before it shuts
};

// One frame of a hatch; `wanted`: its missile is to leave.
inline Hatch StepHatch(Hatch h, bool wanted, float dt)
{
    h.hold = std::max(0.0F, h.hold - dt);
    const float step = dt / kHatchSeconds;
    h.open = std::clamp(h.open + (wanted || h.hold > 0 ? step : -step), 0.0F, 1.0F);
    return h;
}

// Eased at both ends.
inline float HatchAngle(float open) { return kHatchDeg * kDegToRad * open * open * (3.0F - 2.0F * open); }

// The blast's outer radius (B21_Veh_SubNuke's), the least a missile comes down past the vehicle's own bounds, and the
// farthest from its tube (714 m: far past the loaded cells, where the blast is only seen).
inline constexpr float kBlastReach = 2048.0F, kSafeMargin = kBlastReach + 500.0F, kLobRange = 50000.0F;
// The vehicle sails on while its shortest shot is in the air: that much farther ahead of it.
inline constexpr float kShortFlight = 6.0F;

// Where the view from `eye` comes down on `height(at)`, the surface under a place: kLobRange off over the horizon.
template <class Height>
Vec3 SeenAt(Vec3 eye, Vec3 look, Height&& height)
{
    constexpr float kStep = 1024.0F;
    const float flat = std::hypot(look.x, look.y);
    if (flat < 1e-3F) return eye;
    const Vec3 way = look * (1.0F / flat);
    float over = std::max(1.0F, eye.z - height(eye));
    for (float s = kStep; s < kLobRange + kStep; s += kStep) {
        const Vec3 at = eye + way * s;
        const float left = at.z - height(at);
        if (left <= 0) return eye + way * std::min(s - kStep + kStep * over / (over - left), kLobRange);
        over = left;
    }
    return eye + way * kLobRange;
}

// Where a missile from `from` comes down at the height `down`: at `seen`, what the view along `view` is on, but at least
// kSafeMargin outside `box` and at most kLobRange off (all in the chassis' level frame, `velocity` too).
inline Vec3 LobTarget(const Box& box, Vec3 from, Vec3 view, Vec3 seen, float down, Vec3 velocity = {})
{
    Vec3 way{view.x, view.y, 0};
    way = way.Length() > 1e-3F ? way * (1.0F / way.Length()) : kForward;
    const auto out = [](float at, float low, float high, float w) {
        return std::abs(w) < 1e-4F ? std::numeric_limits<float>::max() : ((w > 0 ? high : low) - at) / w;
    };
    // The view's own line passes beside the tube.
    const float ahead = Dot(seen - from, way);
    const Vec3 beside = seen - way * ahead;
    const float edge = std::min(out(beside.x, box.min.x, box.max.x, way.x), out(beside.y, box.min.y, box.max.y, way.y));
    const float least = std::max(0.0F, edge) + kSafeMargin + std::max(0.0F, Dot(velocity, way)) * kShortFlight;
    const float range = std::clamp(ahead, least, std::max(least, kLobRange));
    return {beside.x + way.x * range, beside.y + way.y * range, down};
}

// A ballistic missile's way from its tube's mouth to `target`: straight up, over, and straight down, `climb` the height
// of the curve's two middle points over its ends (a cubic Bezier: the top is 3/4 of that up).
struct Flight {
    Vec3 from, target;
    float climb = 0, seconds = 1;
};

// The share of the range it climbs, what it climbs at any range and at most, and the seconds it takes by the square root of
// its way's length (game units): 5 s for the nearest, 11 s for the farthest.
inline constexpr float kClimbShare = 0.5F, kClimbLeast = 3000.0F, kClimbMost = 14000.0F, kPace = 0.0413F;
inline Flight FlightTo(Vec3 from, Vec3 target)
{
    const float range = std::hypot(target.x - from.x, target.y - from.y), climb = std::min(kClimbShare * range + kClimbLeast, kClimbMost);
    return {from, target, climb, std::sqrt(range + 1.5F * climb) * kPace};
}

// Where it is `age` seconds after it left: slow out of the tube, four to five times as fast at the target (kSlowStart of
// its mean pace at first). Held at the target from then on.
inline constexpr float kSlowStart = 0.35F;
inline Vec3 FlightAt(const Flight& f, float age)
{
    const float s = std::clamp(age / f.seconds, 0.0F, 1.0F), u = s * (kSlowStart + (1.0F - kSlowStart) * s), v = 1.0F - u;
    return f.from * (v * v * v) + (f.from + kUp * f.climb) * (3.0F * v * v * u) + (f.target + kUp * f.climb) * (3.0F * v * u * u) + f.target * (u * u * u);
}

// The velocity that keeps one at `at` on its way: the way's own, and what it is off by made good at kHoldRate (1/s). Past
// the target (nothing stopped it there) it goes on straight down.
inline constexpr float kHoldRate = 5.0F;
inline Vec3 FlightVelocity(const Flight& f, float age, Vec3 at)
{
    constexpr float kStep = 1.0F / 60.0F;
    if (age >= f.seconds - kStep) return kUp * -(3.0F * f.climb * (2.0F - kSlowStart) / f.seconds);
    return (FlightAt(f, age + kStep) - FlightAt(f, age)) * (1.0F / kStep) + (FlightAt(f, age) - at) * kHoldRate;
}

// With nothing hit, whether one at the height `z` is to go off where it is: coming down on the water (`water` its surface), past
// its way's end where the land is not loaded (nothing there can be hit), else once it has had kFallSeconds to fall on it.
inline constexpr float kFallSeconds = 2.0F;
inline bool GoesOff(const Flight& f, float age, bool loaded, float z, float water)
{
    return (age > f.seconds / 2 && z <= water) || age >= f.seconds + (loaded ? kFallSeconds : 0.0F);
}

// Its attitude flying along `way`: the nose (+Y) on it, level across the way to the target, so straight up and down are
// as any other.
inline Basis FlightAxes(const Flight& f, Vec3 way)
{
    const Vec3 nose = way * (1.0F / std::max(1e-3F, way.Length()));
    const float heading = Heading({f.target.x - f.from.x, f.target.y - f.from.y, 0});
    const Vec3 right = RotateZ(-heading).Apply(kRight);
    return {right, nose, Cross(right, nose)};
}
}
