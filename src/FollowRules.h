#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <span>

#include "MechRules.h"

// A mech following the player on its own (Follow.inl): where it walks, when it lights the jetpack, whom it fights and when
// it speaks. Game units and seconds; headings clockwise seen from above, as the game's.
namespace vehicles::follow {

// It stops this near the player, sets off again past kWalkFrom and runs past kRunFrom. He is 890 high: nearer, his steps
// would be on the player.
inline constexpr float kStopNear = 1100.0F, kWalkFrom = 1700.0F, kRunFrom = 3500.0F;
// Past this, in another worldspace or unloaded, it is put behind the player (Warps).
inline constexpr float kWarpFrom = 9000.0F;
// Off the way to the player by more than this, it turns on the spot before walking.
inline constexpr float kTurnOnSpot = 0.6F;
// Seconds of a detour round what stopped it: turning away on the spot, then walking straight on.
inline constexpr float kDetourTurn = 1.2F, kDetourWalk = 1.8F;
// Seconds without getting kProgress nearer before it is stuck: the jetpack, if fitted, and after kStuckWarp a warp.
inline constexpr float kStuckSeconds = 8.0F, kStuckWarp = 16.0F, kProgress = 200.0F;
// The jetpack: lit for the player this far above it within kJetReach, held at least kJetHold so the ignition is not a
// stomp, and while airborne until it is kJetOver above the player; never under kJetCharge of its meter.
inline constexpr float kJetRise = 250.0F, kJetReach = 4000.0F, kJetHold = 0.6F, kJetOver = 300.0F, kJetCharge = 0.5F;

struct Situation {
    float distance = 0;        // to the player, level
    float rise = 0;            // the player's height over it
    float bearing = 0;         // the player's way off its heading, radians, right positive
    mech::Stop stop = mech::Stop::kNone;  // what stopped it last frame
    bool jetpack = false;      // fitted (BoostsUp)
    float charge = 0;          // its boost meter, 0-1
    bool airborne = false;
};

struct Orders {
    float ahead = 0, turn = 0;  // as the keys: 1 ahead, 1 right
    bool run = false, jet = false, warp = false;
};

struct Brain {
    bool walking = false;
    // A detour under way: its side (1 right) and its seconds so far; under 0 none.
    float detour = -1;
    float side = 1;
    float nearest = 0, sinceProgress = 0;
    float jetHeld = 0;
};

// Whether a stop in its way calls for the jetpack: a rise or wall with the player well above, or a drop, a gap or water
// with the player across it no lower than it can step down.
inline bool JetFor(const Situation& s)
{
    if (!s.jetpack || s.airborne || s.charge < kJetCharge || s.distance > kJetReach) return false;
    switch (s.stop) {
    case mech::Stop::kRise:
    case mech::Stop::kWall: return s.rise > kJetRise;
    case mech::Stop::kDrop:
    case mech::Stop::kNoGround:
    case mech::Stop::kWater: return s.rise > -mech::kDrop;
    default: return false;
    }
}

inline Orders Step(Brain& b, const Situation& s, float dt)
{
    Orders o;
    if (!b.walking && s.distance > kWalkFrom) {
        b.walking = true;
        b.nearest = s.distance;
        b.sinceProgress = 0;
    } else if (b.walking && s.distance < kStopNear && !s.airborne) {
        b = {};
        return o;
    }
    if (!b.walking) return o;

    if (s.distance < b.nearest - kProgress) {
        b.nearest = s.distance;
        b.sinceProgress = 0;
    } else if (!s.airborne) b.sinceProgress += dt;
    const bool stuck = b.sinceProgress > kStuckSeconds;
    if (b.sinceProgress > kStuckWarp) {
        o.warp = true;
        b.sinceProgress = 0;
        b.nearest = s.distance;
    }

    // The jetpack: lit for what stops it (or once stuck), held through the ignition, then on while it still has to climb.
    if (b.jetHeld > 0) b.jetHeld += dt;
    else if (JetFor(s) || (stuck && s.jetpack && !s.airborne && s.charge >= kJetCharge)) b.jetHeld = dt;
    o.jet = b.jetHeld > 0 && (b.jetHeld < kJetHold || (s.airborne && s.rise > -kJetOver && s.charge > 0));
    if (!o.jet) b.jetHeld = 0;

    const float toward = std::clamp(s.bearing * 3.0F, -1.0F, 1.0F);
    if (s.airborne || o.jet) {
        o.ahead = 1;
        o.turn = toward;
        b.detour = -1;
        return o;
    }
    if (s.stop != mech::Stop::kNone && b.detour < 0) {
        // Round it on the side the player is on; again at once on the same side, so it follows a wall.
        b.side = s.bearing >= 0 ? 1.0F : -1.0F;
        b.detour = 0;
    }
    if (b.detour >= 0) {
        b.detour += dt;
        if (b.detour < kDetourTurn) o.turn = b.side;
        else if (s.stop == mech::Stop::kNone) o.ahead = 1;
        else b.detour = 0;
        if (b.detour >= kDetourTurn + kDetourWalk) b.detour = -1;
        return o;
    }
    if (std::abs(s.bearing) > kTurnOnSpot) {
        o.turn = s.bearing > 0 ? 1.0F : -1.0F;
        return o;
    }
    o.ahead = 1;
    o.turn = toward;
    o.run = s.distance > kRunFrom;
    return o;
}

// It is put behind the player instead of walking: unloaded, in another worldspace, or too far behind.
inline bool Warps(bool loaded, bool sameWorld, float distance) { return !loaded || !sameWorld || distance > kWarpFrom; }

// --- Fighting ---------------------------------------------------------------------------------------------

// Whom it shoots at, within kFightRange; the target it has is kept while within kKeep times the nearest one.
inline constexpr float kFightRange = 6000.0F, kKeep = 1.5F;
// The bomb only at a target this far from it and kBombClear from the player and their companions (its blast is 1024).
inline constexpr float kBombFrom = 2000.0F, kBombClear = 1600.0F;

struct Candidate {
    float distance = 0;
    bool hostile = false;   // hostile to the player
    bool friendly = false;  // the player, a companion or a team member
    bool settler = false;
    bool dead = false;
    bool seen = false;      // nothing solid between its eyes and them
};

inline bool Targetable(const Candidate& c) { return c.hostile && !c.friendly && !c.settler && !c.dead && c.seen && c.distance <= kFightRange; }

// `throwing`: it winds up a bomb for `current`, and keeps it even while something hides it.
inline std::optional<std::size_t> Choose(std::span<const Candidate> candidates, std::optional<std::size_t> current, bool throwing = false)
{
    if (throwing && current && *current < candidates.size()) {
        auto mark = candidates[*current];
        mark.seen = true;
        if (Targetable(mark)) return current;
    }
    std::optional<std::size_t> nearest;
    for (std::size_t i = 0; i < candidates.size(); ++i)
        if (Targetable(candidates[i]) && (!nearest || candidates[i].distance < candidates[*nearest].distance)) nearest = i;
    if (current && *current < candidates.size() && Targetable(candidates[*current]) && nearest &&
        candidates[*current].distance <= candidates[*nearest].distance * kKeep)
        return current;
    return nearest;
}

// `friendNearest`: the nearest of the player and their companions to the target.
inline bool Bombs(float targetDistance, float friendNearest) { return targetDistance >= kBombFrom && friendNearest >= kBombClear; }

// A bomb in hand goes back: the wind-up takes 3 s, in which the target may die (`targetDistance` 0) or a friend walk up to it.
// One that came nearer than kBombLeast would be thrown over, at whoever stands behind it.
inline constexpr float kBombLeast = 1500.0F;
inline bool PutsBack(float targetDistance, float friendNearest) { return targetDistance < kBombLeast || friendNearest < kBombClear; }

// --- Voice ------------------------------------------------------------------------------------------------

// A line on spotting a new enemy (at least kGap after the last), every 12-25 s in a fight and every 45-90 s otherwise.
inline constexpr float kGap = 6.0F;

struct Barks {
    float since = 0, next = 20.0F;

    // `roll` 0-1, a new one each call. True: say a line now.
    bool Step(float dt, bool spotted, bool fighting, float roll)
    {
        since += dt;
        if (!(spotted && since >= kGap) && since < next) return false;
        since = 0;
        next = fighting || spotted ? 12.0F + 13.0F * roll : 45.0F + 45.0F * roll;
        return true;
    }
};

}
