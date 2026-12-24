#pragma once

#include "BoatRules.h"

#include <array>
#include <optional>

// How an NPC steers a boat (NpcBoat.inl), without the game: it goes for its target through water deep and open enough for
// the hull, circles it at gun range so the crew along the sides can shoot, and never heads for what it cannot stop short
// of. Game units (70 a metre), seconds and km/h.
namespace vehicles::npcboat {

// The way is felt along this many bearings (fixed in the world, clockwise from north), this far from the hull's middle.
inline constexpr int kBearings = 16;
inline constexpr float kFeel = 3000.0F;
// A long hull has to see farther: this many times its half length.
inline constexpr float kFeelLengths = 3.6F;
inline float Feel(const Boat& b) { return std::max(kFeel, kFeelLengths * b.halfLength); }
// Clear distance along each.
using Rooms = std::array<float, kBearings>;
// How old one of them may be, one being felt a frame.
inline constexpr float kStale = 0.5F;

inline Vec3 BearingWay(int i)
{
    const float angle = 2.0F * kPi * static_cast<float>(i) / static_cast<float>(kBearings);
    return {std::sin(angle), std::cos(angle), 0};
}

// The clear distance toward `way`: its bearing's, or the shorter of the two it lies between.
inline float RoomTo(const Rooms& rooms, Vec3 way)
{
    float at = std::atan2(way.x, way.y) / (2.0F * kPi) * static_cast<float>(kBearings);
    if (at < 0) at += static_cast<float>(kBearings);
    const int i = static_cast<int>(at) % kBearings, next = (i + 1) % kBearings;
    const float past = at - std::floor(at);
    // On a bearing, a neighbour that meets the side of a dock is no obstacle.
    return past < 0.3F ? rooms[i] : past > 0.7F ? rooms[next] : std::min(rooms[i], rooms[next]);
}

// It circles this far off its target, and heads straight for one farther than kApproach.
inline constexpr float kOrbit = 1600.0F, kApproach = 2200.0F;
// Kept between either end of the hull and whatever is in its way.
inline constexpr float kMargin = 250.0F;
// Astern: a hull runs on well aft of its waterline.
inline constexpr float kSternMargin = 500.0F;
// Clear water wanted past each side: the stern swings out as it turns away from a shore.
inline constexpr float kBeside = 300.0F;
// Backed off, it goes ahead again with this much before its nose.
inline constexpr float kRoomToTurn = 1200.0F;
// More for a long hull, which swings wide: this many times its half length.
inline constexpr float kTurnLengths = 2.5F;
inline float RoomToTurn(const Boat& b) { return std::max(kRoomToTurn, kTurnLengths * b.halfLength); }
// Short of room both ahead and astern, it still makes this much way for the rudder to bite.
inline constexpr float kCreepKmh = 6.0F;
// No faster than the trawler, whatever the boat could do: with more way on, a speedboat ran up the shore.
inline constexpr float kMostKmh = 30.0F;
// Seconds without closing in or a line of sight before it patrols instead, and how long it does.
inline constexpr float kLostSeconds = 20.0F, kPatrolSeconds = 40.0F, kPatrolShare = 0.5F;
// Seconds held still under power before it tries the other way, how long it then backs, and the tries before the crew
// leaves it.
inline constexpr float kStuckSeconds = 4.0F, kBackSeconds = 5.0F, kStillKmh = 2.0F, kFreeKmh = 8.0F;
inline constexpr int kTries = 6;
// The other way round the target has to be this much better, and this long after the last change.
inline constexpr float kOtherWay = 0.4F, kOtherWaySeconds = 6.0F;

struct Brain {
    float side = 1;  // 1 round the target clockwise, seen from above
    float sideWait = 0, lost = 0, patrol = 0, nearest = 1e9F, stuck = 0, backing = 0, turn = 0;
    int tries = 0;
    // The way it last chose.
    Vec3 way;
    // It backs because something its bearings do not show holds it.
    bool held = false;
};

struct Situation {
    Vec3 forward;
    float alongKmh = 0;
    // The way to the target; none = nobody to go for.
    std::optional<Vec3> toTarget;
    // Someone aboard has a clear line to it.
    bool sight = false;
};

struct Controls {
    float steer = 0, throttle = 0;
};

inline bool GivesUp(const Brain& b) { return b.tries >= kTries; }

// The speed (km/h) from which it still stops within `room` by going astern: the hull's own drag does most of it.
inline float StopsFrom(const Boat& b, float room)
{
    if (room <= 0) return 0;
    const float top = b.topSpeedKmh / 3.6F, scale = top * top / (2.0F * b.thrust);
    return std::min(b.topSpeedKmh, 3.6F * top * std::sqrt(boat::kAsternShare * (std::exp(room * kGameToHavok / scale) - 1.0F)));
}

struct Choice {
    Vec3 way;
    float score = -10.0F;
};

// The bearing that best serves `wanted`: a free one near it, rather one it is on or chose last.
inline Choice BestWay(const Rooms& rooms, const Boat& b, Vec3 wanted, Vec3 forward, Vec3 last)
{
    Choice best;
    for (int i = 0; i < kBearings; ++i) {
        const Vec3 way = BearingWay(i);
        const float free = std::min(1.0F, (RoomTo(rooms, way) - b.halfLength - kMargin) / 1500.0F);
        // Turned from in time: it needs most of kRoomToTurn to come round.
        const float late = 2.0F * std::max(0.0F, 0.8F - free);
        const float score = free <= 0 ? free - 3.0F : Dot(way, wanted) + 1.2F * free - late + 0.25F * Dot(way, forward) + 0.3F * Dot(way, last);
        if (score > best.score) best = {way, score};
    }
    return best;
}

// The way it wants to go: at the target from afar, else round it on `side`, in or out toward kOrbit.
inline Vec3 WantedWay(Vec3 toTarget, float side)
{
    const float distance = toTarget.Length();
    const Vec3 at = Unit(toTarget);
    if (distance > kApproach) return at;
    return Unit(Vec3{-at.y, at.x, 0} * side + at * std::clamp((distance - kOrbit) / 600.0F, -1.0F, 1.0F));
}

inline Controls Step(Brain& brain, const Situation& s, const Rooms& rooms, const Boat& b, float dt)
{
    brain.sideWait = std::max(0.0F, brain.sideWait - dt);
    if (std::abs(s.alongKmh) > kFreeKmh) brain.tries = 0;

    if (s.toTarget && brain.patrol <= 0) {
        const float distance = s.toTarget->Length();
        const bool closing = distance < brain.nearest - 100.0F;
        if (closing || s.sight) {
            brain.nearest = std::min(brain.nearest, distance);
            brain.lost = 0;
        } else if ((brain.lost += dt) > kLostSeconds) {
            brain.patrol = kPatrolSeconds;
        }
    }
    if (s.sight) brain.patrol = 0;
    if (brain.patrol > 0 && (brain.patrol -= dt) <= 0) {
        brain.patrol = 0;
        brain.nearest = 1e9F;
        brain.lost = 0;
    }
    const bool patrols = !s.toTarget || brain.patrol > 0;

    Choice choice;
    if (patrols) {
        choice = BestWay(rooms, b, s.forward, s.forward, brain.way);
    } else {
        choice = BestWay(rooms, b, WantedWay(*s.toTarget, brain.side), s.forward, brain.way);
        if (brain.sideWait <= 0 && s.toTarget->Length() <= kApproach) {
            const auto other = BestWay(rooms, b, WantedWay(*s.toTarget, -brain.side), s.forward, brain.way);
            if (other.score > choice.score + kOtherWay) {
                choice = other;
                brain.side = -brain.side;
                brain.sideWait = kOtherWaySeconds;
            }
        }
    }
    brain.way = choice.way;

    // Radians to the right of the nose. Nearly about, it turns the short way if there is
    // room, else by the freer side, and sticks to it.
    float error = std::atan2(s.forward.y * choice.way.x - s.forward.x * choice.way.y, Dot(s.forward, choice.way));
    const Vec3 right{s.forward.y, -s.forward.x, 0};
    if (std::abs(error) < 0.5F * kPi) brain.turn = 0;
    else {
        if (brain.turn == 0) {
            const float starboard = RoomTo(rooms, right), port = RoomTo(rooms, right * -1.0F);
            brain.turn = std::min(starboard, port) > RoomToTurn(b) ? std::copysign(1.0F, error) : starboard >= port ? 1.0F : -1.0F;
        }
        error = brain.turn * std::abs(error);
    }

    const float run = s.alongKmh / 3.6F * kHavokToGame * kStale;
    const float nose = RoomTo(rooms, s.forward) - b.halfLength - kMargin - std::max(0.0F, run),
                tail = RoomTo(rooms, s.forward * -1.0F) - b.halfLength - kSternMargin + std::min(0.0F, run);
    // No room to come about for a way that lies behind: it goes there astern.
    const bool backsOut = brain.turn != 0 && tail > 0 && std::max(RoomTo(rooms, right), RoomTo(rooms, right * -1.0F)) < RoomToTurn(b);
    if (backsOut) error = std::atan2(s.forward.x * choice.way.y - s.forward.y * choice.way.x, -Dot(s.forward, choice.way));
    const float top = std::min(b.topSpeedKmh, kMostKmh);
    const bool creeps = nose <= 0 && tail <= 0;
    const float creep = RoomTo(rooms, s.forward) >= RoomTo(rooms, s.forward * -1.0F) ? kCreepKmh : -kCreepKmh;
    const float allowed = std::min(creeps ? creep : StopsFrom(b, nose), patrols ? top * kPatrolShare : top);
    brain.backing = std::max(0.0F, brain.backing - dt);
    if (brain.backing <= 0) {
        brain.held = false;
        if (nose <= 0 && tail > 0) brain.backing = kBackSeconds;
    }
    if (!brain.held && (tail <= 0 || nose > RoomToTurn(b))) brain.backing = 0;
    if (backsOut) brain.backing = std::max(brain.backing, 1.0F);

    Controls out;
    if (brain.backing > 0) {
        const float speed = brain.held ? top : std::min(top, StopsFrom(b, tail));
        out.throttle = std::clamp((-speed - s.alongKmh) / 3.0F, -1.0F, 1.0F);
    } else {
        // The rudder bites from 40 % of the top speed: turned well away, it goes no faster than that.
        const float turning = std::abs(error) > 1.0F ? top * 0.55F : top;
        const float speed = std::min(allowed, turning);
        out.throttle = std::clamp((speed - s.alongKmh) / 3.0F, -1.0F, 1.0F);
    }
    out.steer = std::clamp(error * 2.0F, -1.0F, 1.0F);
    // Astern the rudder turns it the other way.
    if (s.alongKmh < -0.5F) out.steer = -out.steer;

    if (std::abs(out.throttle) > 0.2F && std::abs(s.alongKmh) < kStillKmh) {
        if ((brain.stuck += dt) >= kStuckSeconds) {
            brain.stuck = 0;
            ++brain.tries;
            brain.held = brain.backing <= 0;
            brain.backing = brain.held ? kBackSeconds : 0.0F;
        }
    } else {
        brain.stuck = 0;
    }
    return out;
}

// Whether a boat at `from` with `room` clear toward `to` gets its crew into range of it.
inline bool ReachesFrom(Vec3 from, Vec3 to, float room)
{
    return Vec3{to.x - from.x, to.y - from.y, 0}.Length() - room <= kApproach;
}

}
