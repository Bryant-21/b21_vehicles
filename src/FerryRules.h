#pragma once

#include "RiderRules.h"
#include "VehicleRules.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <optional>
#include <utility>
#include <vector>

// A car ferry (a catalog `boat` with a `ferry`), the engine-free half (Ferry.inl drives it). Like an airship it has no Havok
// vehicle: the plugin moves its keyframed hull, so its deck is as solid as a pier and carries walkers and parked vehicles.
// It rides level at its draft. It keeps its way with no key held, until S, something in its way or a lowered ramp stops it.
// Game units in the model's frame, its origin on the keel; m/s, rad/s and degrees where named.
namespace vehicles::ferry {

struct Motion {
    float speed = 0;  // along the bow; negative astern
    float yaw = 0;    // turning right is positive
};

struct Controls {
    float throttle = 0, rudder = 0;  // -1..1: ahead, right
    bool powered = true;
    bool held = false;  // a ramp is down, or someone drives on its deck
};

// From slower than kRest (m/s) with no key it comes to rest. Held, it brakes kHoldBrake times as hard; without power it drifts to a stop.
inline constexpr float kRest = 0.3F, kAstern = 0.7F, kHoldBrake = 2.0F, kDrift = 0.15F;
// Seconds from no turn to all of it.
inline constexpr float kTurnSeconds = 2.0F;

inline float TopSpeed(const Boat& b) { return b.topSpeedKmh / 3.6F; }
inline float TurnRate(const Boat& b) { return b.turnDegPerS * std::numbers::pi_v<float> / 180.0F; }

// How far on (game units along the bow, radians to the right) it would come to rest if it stopped now, and a little more:
// where its way must be clear for it to go on as it is, or as asked from rest.
struct Look {
    float ahead = 0, turn = 0;
};
inline Look LookAhead(const Motion& m, const Controls& c, const Boat& b)
{
    constexpr float kMargin = 8.0F, kTurnMargin = 0.01F;
    const auto way = [](float moving, float asked) { return moving != 0 ? std::copysign(1.0F, moving) : asked != 0 ? std::copysign(1.0F, asked) : 0.0F; };
    const float along = way(m.speed, c.held ? 0.0F : c.throttle), round = way(m.yaw, c.held ? 0.0F : c.rudder);
    return {along * (m.speed * m.speed / (2.0F * b.thrust) * kHavokToGame + kMargin), round * (m.yaw * m.yaw * kTurnSeconds / (2.0F * TurnRate(b)) + kTurnMargin)};
}

inline Motion Step(Motion m, const Controls& c, const Boat& b, bool clearAhead, bool clearTurn, float dt)
{
    const float top = TopSpeed(b), throttle = c.powered ? std::clamp(c.throttle, -1.0F, 1.0F) : 0.0F;
    float asked = std::abs(m.speed) < kRest ? 0.0F : m.speed, rate = b.thrust;
    if (throttle > 0) asked = std::max(m.speed, throttle * top);
    if (throttle < 0) asked = std::min(m.speed, throttle * kAstern * top);
    // S stops it first: it goes astern only from rest.
    if (throttle * m.speed < 0) asked = 0;
    if (!c.powered) asked = 0, rate *= kDrift;
    if (c.held) asked = 0, rate = b.thrust * kHoldBrake;
    if (!clearAhead) asked = 0, rate = std::max(rate, b.thrust);
    m.speed = Approach(m.speed, asked, rate * dt);
    const float turn = c.held || !c.powered ? 0.0F : std::clamp(c.rudder, -1.0F, 1.0F) * TurnRate(b);
    m.yaw = clearTurn ? Approach(m.yaw, turn, TurnRate(b) / kTurnSeconds * dt) : 0.0F;
    return m;
}

// How far from its origin what stands on it may be.
inline float Reach(const Boat& b) { return std::hypot(b.halfLength, b.halfBeam, b.ferry->deckMax.z) + 1400.0F; }

// Points round the hull where the ground, a pier or anything else may stand no higher than `at.z` over the keel: what is
// under its flat bottom and its raised ends, which may run a little aground, and off each end what is higher than its
// deck, so a ramp has the room to lie on it. `way`: only the ones toward the bow (1) or the stern (-1); 0 all.
inline constexpr float kAground = 25.0F, kEndRoom = 200.0F;
inline std::vector<Vec3> HullPoints(const Boat& b, int way = 0)
{
    constexpr float kApart = 200.0F, kOverDeck = 8.0F;
    const auto& f = *b.ferry;
    std::vector<Vec3> points;
    const auto add = [&](float x, float y, float z) {
        if (way == 0 || y * float(way) > 0) points.push_back({x, y, z});
    };
    const auto line = [](float half, auto&& at) {
        const int count = static_cast<int>(std::ceil(2.0F * half / kApart));
        for (int i = 0; i <= count; ++i) at(-half + 2.0F * half * float(i) / float(count));
    };
    line(f.flatLength, [&](float y) {
        add(-b.halfBeam, y, kAground);
        add(b.halfBeam, y, kAground);
    });
    for (const float end : {-1.0F, 1.0F}) {
        line(0.8F * b.halfBeam, [&](float x) {
            add(x, end * f.flatLength, kAground);
            add(x, end * b.halfLength, kAground + f.endRise);
            add(x, end * (b.halfLength + kEndRoom), f.deckMax.z + kOverDeck);
        });
    }
    return points;
}

// How badly the hull would stand in what is round it: the sum of how far `ground(x, y)` (over the keel, none where nothing is
// met) is over each point. It may move where that is nothing, or no worse than where it is: one already aground can get off.
template <class Ground>
float Trouble(const std::vector<Vec3>& points, Ground&& ground)
{
    float sum = 0;
    for (const auto& p : points)
        if (const std::optional<float> height = ground(p.x, p.y)) sum += std::max(0.0F, *height - p.z);
    return sum;
}

// --- Ramps ---
// Degrees a ramp stands at raised, hangs at furthest down, and lies at most up onto something; and how fast it moves.
inline constexpr float kRampUp = 55.0F, kRampDown = -25.0F, kRampHighest = 20.0F, kRampDegPerS = 14.0F;
inline constexpr float kTruckRampUp = 85.0F, kTruckRampDown = -36.0F;

// Where a ramp is measured against what is under it: shares of its length, and across it.
inline constexpr std::array<float, 3> kRampAlong{0.5F, 0.8F, 1.0F}, kRampAcross{-0.8F, 0.0F, 0.8F};

// The angle (degrees) a ramp of `length` comes to rest at: on the highest of `heights`, each row's ground over the hinge
// (none: nothing met) its share of the length out, averaged across it. With nothing in reach it lies on the water, `water`
// under the hinge. None: what is there is too high.
inline std::optional<float> RampRest(float length, float water, const std::array<std::array<std::optional<float>, 3>, 3>& heights)
{
    float rest = kRampDown;
    for (std::size_t i = 0; i < heights.size(); ++i) {
        float sum = 0;
        int met = 0;
        for (const auto& h : heights[i])
            if (h) sum += *h, ++met;
        if (met == 0) continue;
        rest = std::max(rest, std::atan2(sum / float(met), kRampAlong[i] * length) * 180.0F / std::numbers::pi_v<float>);
    }
    if (rest > kRampHighest) return std::nullopt;
    return rest > kRampDown ? rest : -std::asin(std::clamp(water / length, 0.0F, 1.0F)) * 180.0F / std::numbers::pi_v<float>;
}

// A truck ramp has to land on both tracks. Its tip follows a circle, so sample again at the shorter horizontal reach.
template <class Height>
std::optional<float> TruckRampRest(const Trailer::Carry::Ramp& r, Height&& ground)
{
    constexpr float kMaxStep = 14.0F;
    float angle = 0;
    for (int pass = 0; pass < 2; ++pass) {
        const float reach = r.length * std::cos(angle);
        float highest = -r.length, lowest = r.length;
        for (const float x : kRampAcross) {
            const auto at = ground(r.halfWidth * x, reach);
            if (!at) return std::nullopt;
            highest = std::max(highest, *at);
            lowest = std::min(lowest, *at);
        }
        if (highest - lowest > kMaxStep) return std::nullopt;
        angle = std::asin(std::clamp(highest / r.length, -1.0F, 1.0F));
        if (angle < kTruckRampDown * kDegToRad || angle > kRampHighest * kDegToRad) return std::nullopt;
    }
    for (const float x : kRampAcross)
        for (const float along : {0.25F, 0.5F, 0.8F}) {
            const auto at = ground(r.halfWidth * x, r.length * std::cos(angle) * along);
            if (at && *at > r.length * std::sin(angle) * along + 3.0F) return std::nullopt;
        }
    return angle / kDegToRad;
}

// --- What stands on it ---

// What it carries once parked on its deck: every vehicle that stands on the ground, a mech, aircraft on their gear and wrecks too.
inline bool Carries(const Config& c) { return !c.boat && !c.airship; }

// Whether a vehicle whose origin is at `at` (the ferry's frame) is aboard.
inline bool OnDeck(const Ferry& f, Vec3 at)
{
    constexpr float kUnder = 40.0F, kOver = 130.0F;
    return at.x > f.deckMin.x && at.x < f.deckMax.x && at.y > f.deckMin.y && at.y < f.deckMax.y && at.z > f.deckMax.z - kUnder && at.z < f.deckMax.z + kOver;
}

// Whether any of a vehicle's footprint (`box` at `at`, turned by `axes`, the ferry's frame) is on the lowered ramp `r`.
inline bool OnRamp(const Ferry& f, const FerryRamp& r, const Box& box, Vec3 at, const Basis& axes)
{
    const float end = r.hinge.y > 0 ? 1.0F : -1.0F;
    return std::ranges::any_of(FootprintSamples(box), [&](Vec3 s) {
        const Vec3 p = at + axes.Apply({s.x, s.y, box.min.z}) - r.hinge;
        return std::abs(p.x) < f.rampHalfWidth && p.y * end > 0 && p.y * end < f.rampLength && std::abs(p.z) < f.rampLength;
    });
}

// The deck's height over a point (the ferry's frame) that is over it and under `from`: what the picks that leave
// keyframed hulls out do not see. None beside it, and where its houses stand.
inline std::optional<float> DeckUnder(const Ferry& f, float x, float y, float from)
{
    if (from < f.deckMax.z || x < f.deckMin.x || x > f.deckMax.x || y < f.deckMin.y || y > f.deckMax.y) return std::nullopt;
    if (x > f.houseMin.x && x < f.houseMax.x && y > f.houseMin.y && y < f.houseMax.y) return std::nullopt;
    return f.deckMax.z;
}

}
