#pragma once

#include "RiderRules.h"

#include <limits>
#include <span>

// Raiders who walk a boat's deck (catalog `boat.walks`; Vehicles.cpp CarryPassengers), without the game: each keeps to a
// path along the deck, walks to a spot on it, stops there to shoot, then goes on to another. Chassis frame, game units.
namespace vehicles::deckwalk {

using Path = std::vector<Vec3>;

// What the walk clips cover in a second (132 units in 34 frames): the soles stay where they are put down.
inline constexpr float kWalkSpeed = 116.5F;
// How long they stop at a spot; between two on one path, also as far as one goes at the least; and how far off the nearest spot to
// whom they shoot at they may stop.
inline constexpr float kStayShortest = 5.0F, kStayLongest = 11.0F, kApart = 90.0F, kStroll = 260.0F;
// Radians a second they turn. A clip that does not start in this many seconds: they stay.
inline constexpr float kTurnRate = 5.0F, kStallSeconds = 3.0F;
inline constexpr std::size_t kPerPath = 2;

inline float LengthOf(const Path& path)
{
    float length = 0;
    for (std::size_t i = 1; i < path.size(); ++i) length += (path[i] - path[i - 1]).Length();
    return length;
}

struct Step {
    Vec3 at, way;
};

inline Step AlongPath(const Path& path, float along)
{
    for (std::size_t i = 1; i < path.size(); ++i) {
        const Vec3 leg = path[i] - path[i - 1];
        const float length = leg.Length();
        if (along <= length || i + 1 == path.size()) return {path[i - 1] + leg * std::clamp(along / length, 0.0F, 1.0F), Unit(Vec3{leg.x, leg.y, 0})};
        along -= length;
    }
    return {};
}

// How far along the path is nearest `to`, seen from above.
inline float NearestAlong(const Path& path, Vec3 to)
{
    float best = 0, off = std::numeric_limits<float>::max(), gone = 0;
    for (std::size_t i = 1; i < path.size(); ++i) {
        const Vec3 leg = path[i] - path[i - 1], from = to - path[i - 1];
        const float length = leg.Length(), share = std::clamp((from.x * leg.x + from.y * leg.y) / (leg.x * leg.x + leg.y * leg.y), 0.0F, 1.0F);
        const Vec3 miss = from - leg * share;
        if (const float away = std::hypot(miss.x, miss.y); away < off) {
            off = away;
            best = gone + share * length;
        }
        gone += length;
    }
    return best;
}

struct Walker {
    std::size_t path = 0;
    float at = 0, to = 0, wait = 0, stalled = 0;
    // The way they face (radians clockwise from the bow).
    float facing = 0;
    bool walking = false;
};

// One frame. `others`: whoever else is on the path. `target`: whom they shoot at. `stepping`: the walk clip plays. `roll`, `stay`: 0 up to 1.
inline void Walk(Walker& w, const Path& path, std::span<const Walker* const> others, std::optional<Vec3> target, bool stepping, float roll, float stay, float dt)
{
    const auto stop = [&] {
        w.walking = false;
        w.stalled = 0;
        w.wait = std::lerp(kStayShortest, kStayLongest, stay);
    };
    if (!w.walking && (w.wait -= dt) <= 0) {
        // They never pass each other, on a deck as wide as one of them.
        float low = 0, high = LengthOf(path);
        for (const auto* other : others) {
            if (other->at < w.at) low = std::max(low, std::max(other->at, other->to) + kApart);
            else high = std::min(high, std::min(other->at, other->to) - kApart);
        }
        w.to = low > high ? w.at : std::clamp(target ? NearestAlong(path, *target) + (2.0F * roll - 1.0F) * kStroll : low + (high - low) * roll, low, high);
        if (std::abs(w.to - w.at) < kApart) {
            w.to = w.at;
            stop();
        } else {
            w.walking = true;
        }
    }
    const auto here = AlongPath(path, w.at);
    std::optional<Vec3> look;
    if (w.walking) look = here.way * std::copysign(1.0F, w.to - w.at);
    else if (target) look = *target - here.at;
    float off = 0;
    if (look && std::hypot(look->x, look->y) > 1.0E-3F) {
        off = std::remainder(std::atan2(look->x, look->y) - w.facing, 2.0F * kPi);
        const float turn = std::clamp(off, -kTurnRate * dt, kTurnRate * dt);
        w.facing = std::remainder(w.facing + turn, 2.0F * kPi);
        off -= turn;
    }
    if (!w.walking) return;
    if (!stepping) {
        if ((w.stalled += dt) > kStallSeconds) {
            w.to = w.at;
            stop();
        }
        return;
    }
    w.stalled = 0;
    // Round a corner they turn first.
    if (std::abs(off) > 1.0F) return;
    const float left = w.to - w.at, step = kWalkSpeed * dt;
    w.at += std::clamp(left, -step, step);
    if (std::abs(left) <= step) stop();
}

}
