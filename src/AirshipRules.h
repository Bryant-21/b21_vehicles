#pragma once

#include "RiderRules.h"

// Flying an airship (a catalog vehicle with `airship`: the Prydwen). It has no wheels and no Havok vehicle: each
// frame the plugin moves its reference and 3D root by this model (FlyAirship), and the engine moves its keyframed hull
// body after the root, which carries whoever stands on its decks. It stays level:
// - W / S held speed it up and slow it, then back it off (Shift: to its `boost` speed), at `accel`; with neither it
//   keeps its way, and it brakes short of what it moves toward;
// - U is the emergency stop: it brakes to a stop by itself, harder than S, unless W or S is pressed;
// - Space / Ctrl climb and descend at a held rate, never down through the ground under it; with neither it holds
//   its height; L stops it and lands it where it is;
// - A / D turn it at a held yaw rate, its way coming round after the bow.
// m/s and seconds; distances (`height`, `ahead`) in metres.
namespace vehicles::airship {

// The telegraph (the share of its speed asked for) runs from astern at kAstern to full ahead.
inline constexpr float kAstern = -0.25F;
// It stops this many metres short of what is ahead of its bow (or astern of its stern going astern).
inline constexpr float kStandOff = 15.0F;
// Nothing in the picks' reach.
inline constexpr float kClear = 1e9F;

struct State {
    float speed = 0;  // along the heading
    float drift = 0;  // across it, to the right
    float climb = 0;  // up
    float yaw = 0;    // rad/s; turning right (clockwise from above) is positive, as a heading grows
    float Way() const { return std::hypot(speed, drift); }
};

struct Controls {
    float telegraph = 0;  // kAstern .. 1
    float turn = 0;       // -1 left .. 1 right
    float climb = 0;      // -1 down .. 1 up
    bool fast = false;    // at its `boost` speed (Shift), if it has one
    bool coast = false;   // flown by hand or left to drift: it keeps its way; otherwise it brakes to the telegraph and goes where it points
    bool stop = false;    // the emergency stop
};

// The airship's keys over an aircraft's (`mapped`): Space climbs as in every aircraft; the unstuck no airship has
// (U, D-pad down) stops it. P and D-pad up plan a route.
inline Control MapAirshipButton(Device device, std::uint32_t code, Control mapped)
{
    if (device == Device::kKeyboard && code == codes::kU) return Control::kStop;
    if ((device == Device::kKeyboard && code == codes::kP) || (device == Device::kGamepad && code == codes::kDpadUp)) return Control::kRoute;
    return device == Device::kGamepad && code == codes::kDpadDown ? Control::kStop : mapped;
}

// W / S held: -1 (S) .. 1 (W) as the telegraph.
inline float Telegraph(float forward) { return std::clamp(forward, kAstern, 1.0F); }

// How far ahead (metres) the obstacle picks reach at `speed`: its stopping distance at `accel` and the stand-off.
inline float PickReach(float speed, const Airship& a) { return speed * speed / (2.0F * a.accel) + 2.0F * kStandOff; }

// 1/s: how fast the air brings its way round onto its heading after a turn.
inline constexpr float kSwing = 0.25F;
// With no key it comes to rest from this many m/s, so it can be stopped by hand.
inline constexpr float kRest = 1.0F;

// The emergency stop brakes this many times harder than S.
inline constexpr float kStopBrake = 2.0F;
// Slower than this (m/s) with no one at the helm, it has stopped.
inline constexpr float kStopped = 0.05F;

// The way it is asked to make (m/s). Coasting, W only ever speeds it up and S slows it.
inline float SpeedAsked(const State& s, const Controls& c, float top)
{
    const float asked = c.telegraph * top;
    if (!c.coast) return asked;
    if (c.telegraph == 0) return std::abs(s.speed) < kRest ? 0.0F : s.speed;
    return asked > 0 ? std::max(asked, s.speed) : std::min(asked, s.speed);
}

// One frame: `height` is how far the ground is under the root, `ahead` how far the first obstacle is in the way it
// moves (kClear: none in reach).
inline State Fly(State s, const Controls& c, const Airship& a, float height, float ahead, float dt)
{
    // No faster than it can still stop from at `accel` in the room left before the stand-off.
    const float most = std::sqrt(2.0F * a.accel * std::max(ahead - kStandOff, 0.0F));
    const float top = c.fast && a.boost > a.cruise ? a.boost : a.cruise;
    if (!c.stop) s.speed = Approach(s.speed, std::clamp(SpeedAsked(s, c, top), -most, most), a.accel * dt);
    s.climb = Approach(s.climb, c.climb >= 0 ? c.climb * a.climb : c.climb * a.sink, a.vertical * dt);
    if (s.climb < 0 && dt > 0) s.climb = std::max(s.climb, -std::max(height, 0.0F) / dt);
    s.yaw = Approach(s.yaw, c.turn * a.yawRate, a.yawAccel * dt);
    if (c.stop) {
        const float way = s.Way(), left = way > 0 ? Approach(way, 0.0F, kStopBrake * a.accel * dt) / way : 0.0F;
        s.speed *= left;
        s.drift *= left;
        return s;
    }
    if (!c.coast) {
        s.drift = Approach(s.drift, 0.0F, a.accel * dt);
        return s;
    }
    // The bow turns under its way, which then swings round onto the heading at the same speed.
    const float turned = s.yaw * dt, way = s.Way();
    const float along = s.speed * std::cos(turned) + s.drift * std::sin(turned);
    s.drift = (s.drift * std::cos(turned) - s.speed * std::sin(turned)) * std::exp(-kSwing * dt);
    s.speed = std::copysign(std::sqrt(std::max(way * way - s.drift * s.drift, 0.0F)), along);
    if (way > most) {
        const float held = Approach(way, most, a.accel * dt) / way;
        s.speed *= held;
        s.drift *= held;
    }
    return s;
}

// The props' turn this frame (radians): at `rpm` at full ahead or astern, idling at kIdle of it.
inline constexpr float kIdle = 0.2F;
inline float PropTurn(float rpm, float telegraph, float dt)
{
    return rpm / 60.0F * 2.0F * std::numbers::pi_v<float> * std::max(kIdle, std::abs(telegraph)) * dt;
}

// Degrees a second the engine pods tilt at.
inline constexpr float kJetRate = 20.0F;

// A planned route (Fusion Map's destination pick), flown with no one at the helm: at its own height, or kRouteHeight
// over the highest ground under and ahead of it if that is higher, it turns to the destination, flies there and comes
// down until its deck (the root) is on the ground. A destination in another worldspace is reached by a jump (the
// plugin's: a loading screen) once it has climbed to kCruiseHeight; it arrives at that height and carries on from there.
enum class Leg : std::uint8_t { kClimb, kJump, kCruise, kDescend, kArrived };
inline constexpr float kRouteHeight = 40.0F, kCruiseHeight = 150.0F;
// Called by a signal grenade it hovers this far over the smoke, its gondola (10 m under the deck) clear of the ground.
inline constexpr float kSignalHeight = 20.0F;
// Within kArriveRadius of the destination and slower than kArriveSpeed it comes down, and it is down on the ground
// once there, or within kLanded of it and sinking slower than kStill (held by the ground: Fly's floor).
inline constexpr float kArriveRadius = 25.0F, kArriveSpeed = 0.5F, kLanded = 0.5F, kStill = 0.05F;
inline bool Landed(float height, const State& s) { return height <= 0.0F || (height < kLanded && s.climb > -kStill); }

// The land key's climb (its telegraph is 0): level, or down as Ctrl asks, until slower than kArriveSpeed, then down.
inline float LandClimb(float asked, const State& s) { return std::abs(s.speed) > kArriveSpeed ? std::min(asked, 0.0F) : -1.0F; }
// The climb is asked for in full kHeightBand off the height it holds.
inline constexpr float kHeightBand = 20.0F;
// Off course by more than this it turns before it flies on.
inline constexpr float kOffCourse = 30.0F * std::numbers::pi_v<float> / 180.0F;

struct Course {
    Leg leg;
    Controls controls;
    float room = kClear;  // how far it may still go before it must stop: the destination's distance
};

// The turn toward `error` radians off course: no faster a yaw rate than it can still stop from at `yawAccel`
// within the error, as the speed is held to its room.
inline float TurnToward(float error, const Airship& a)
{
    const float rate = std::sqrt(2.0F * a.yawAccel * std::abs(error));
    return std::copysign(std::min(1.0F, rate / a.yawRate), error);
}

// One frame of the route. `offset` is the destination less the root (m; only x and y are used, and none of it when
// the destination is in another worldspace: `here` false), `height` the ground's depth under the root, `rise` how far
// the highest ground under and ahead of it stands over that, `s` its motion.
inline Course Pilot(Leg leg, Vec3 offset, bool here, float heading, float height, float rise, const State& s, const Airship& a)
{
    const float distance = here ? std::hypot(offset.x, offset.y) : 0.0F;
    const float error = std::remainder(std::atan2(offset.x, offset.y) - heading, 2.0F * std::numbers::pi_v<float>);
    const float turn = here && distance > kArriveRadius ? TurnToward(error, a) : 0.0F;
    const float cruise = here ? kRouteHeight : kCruiseHeight;
    const float hold = std::clamp((cruise + std::max(rise, 0.0F) - height) / kHeightBand, here ? 0.0F : -1.0F, 1.0F);
    switch (leg) {
    case Leg::kClimb:
        if (height >= cruise - 0.5F * kHeightBand) return Pilot(here ? Leg::kCruise : Leg::kJump, offset, here, heading, height, rise, s, a);
        return {leg, {0.0F, turn, 1.0F}, 0.0F};
    case Leg::kJump: return {leg, {0.0F, 0.0F, hold}, 0.0F};
    case Leg::kCruise:
        if (distance < kArriveRadius && std::abs(s.speed) < kArriveSpeed) return Pilot(Leg::kDescend, offset, here, heading, height, rise, s, a);
        return {leg, {std::abs(error) < kOffCourse ? 1.0F : 0.0F, turn, hold}, distance};
    case Leg::kDescend:
        if (Landed(height, s)) return {Leg::kArrived, {}, 0.0F};
        return {leg, {0.0F, 0.0F, -1.0F}, 0.0F};
    case Leg::kArrived: break;
    }
    return {Leg::kArrived, {}, 0.0F};
}
}
