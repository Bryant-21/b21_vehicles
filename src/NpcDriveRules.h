#pragma once

#include "GunnerRules.h"
#include "VehicleRules.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <utility>

// An NPC driving a ground vehicle (Vehicles.cpp NpcDrive.inl): where it heads and how it works the pedal and the bars.
// It pursues its target straight, with feelers ahead and to the sides for walls, and backs off what it is stuck on: FO4's
// pathfinding plans walks for actors on their feet (it has no road data, and a restrained rider walks nowhere), while
// a vehicle chasing a moving target replans every frame anyway. After kReversesOnFoot tries a stuck follower (a team
// member) gets off and the engine's own AI, with its navmesh, takes them on from there; a hostile rider keeps trying.
// Game units (70 a metre) and km/h unless said; headings and turns are radians, right positive.
namespace vehicles::npcdrive {

// Close enough to circle a target on foot, and far enough again to ride after it.
inline constexpr float kCircleEnter = 1800.0F, kCircleLeave = 2600.0F;
// A target faster than this is ridden alongside rather than circled.
inline constexpr float kCircleTargetKmh = 25.0F;
// The circle's radius (each rider one step wider than the one before), its speed, and how far round it ahead each rider
// aims, which brings it onto the circle.
inline constexpr float kCircleRadius = 900.0F, kCircleRadiusStep = 150.0F, kCircleKmh = 45.0F, kCircleLead = 0.6F;
// With someone on foot to ram (Situation::ram), a circling rider goes for them every kChargeEvery seconds (each a slot's kChargeStagger later):
// out to kRunUp first, as from the circle they are inside its turning circle, then through them kChargeKmh over the
// circle's speed, until past them within kPassed or kChargeSeconds have gone.
inline constexpr float kChargeEvery = 9.0F, kChargeStagger = 2.0F, kChargeSeconds = 14.0F, kChargeKmh = 20.0F, kRunUp = 1500.0F, kPassed = 500.0F;
// A rider whose guns are fixed to the hull (HullGun) makes gun runs instead of circling: at the target's side, firing
// while it is ahead, past it kRunAside off and on out to kRunOut, then round again. Every kRamRun-th run goes through
// someone on foot instead.
inline constexpr float kRunOut = 2300.0F, kRunAside = 300.0F;
inline constexpr int kRamRun = 2;
// Someone on foot this near a rider may be rammed, and the most of a person's health an NPC's ram takes: the raiders'
// monowheel's spikes would kill at once.
inline constexpr float kRamReach = 3000.0F, kRamMost = 0.5F;
// This near and facing them (cosine), a ram keeps to its line: whoever moves off it is missed, and the rider goes on past
// and comes round for another.
inline constexpr float kCommit = 700.0F, kCommitCos = 0.95F;
// Riders closing on a target spread across its path, this far apart at kSpreadFrom and closing up to it.
inline constexpr float kSpread = 300.0F, kSpreadFrom = 3000.0F;
// Riding after a target, each unit behind it adds this much speed over its own.
inline constexpr float kCatchUpKmhPerUnit = 0.03F;
// Off the nose by this much, the bars are at full lock; at kSharpTurn the speed is down to kSharpTurnShare of what it
// was asked, never under kTurnKmh.
inline constexpr float kFullLock = 0.5F, kSharpTurn = 1.2F, kSharpTurnShare = 0.3F, kTurnKmh = 20.0F;
// km/h off the asked speed for full pedal or full brake.
inline constexpr float kPedalKmh = 15.0F;
// Under this the brake would back it up instead.
inline constexpr float kCreepKmh = 4.0F;
// Pushing on the pedal under kStuckKmh for kStuckSeconds is stuck: it backs off for kReverseSeconds, then turns away at
// full lock for kTurnAwaySeconds at kTurnAwayKmh, first to the clearer side and each time after to the other. Then it
// tries its way again. kReversesOnFoot of those without kFreeSeconds of riding between them, and a follower gets off
// (GivesUp; hostile riders never do).
inline constexpr float kStuckKmh = 3.0F, kStuckSeconds = 1.5F, kReverseSeconds = 2.0F, kTurnAwaySeconds = 1.5F, kTurnAwayKmh = 15.0F;
inline constexpr float kFreeSeconds = 4.0F, kFreeKmh = 15.0F;
inline constexpr int kReversesOnFoot = 4;
// The feelers: their spread off the nose and how long they are (seconds of travel, within limits); the whiskers further
// out to each side, kWhiskerShare as long, keep it off walls it rides along.
inline constexpr float kFeelerAngle = 0.4F, kFeelerSeconds = 1.5F, kFeelerMin = 400.0F, kFeelerMax = 2000.0F;
inline constexpr float kWhiskerAngle = 1.0F, kWhiskerShare = 0.4F;
// How hard a blocked feeler turns the bars away from it.
inline constexpr float kAvoidAhead = 1.5F, kAvoidSide = 0.8F, kAvoidWhisker = 0.5F;
// A wall ahead holds the speed to what reaches it in kFeelerSeconds: the cap meets the speed where the wall leaves the
// feeler, so slowing never lets it speed up again. Never under kWallKmh, which pushes on into the wall to be stuck.
inline constexpr float kWallKmh = 8.0F;

// What an NPC can drive: a ground vehicle the Havok vehicle alone moves. A bike may have a dog cart (it tows none here);
// treads run only under the player's.
inline bool Rideable(const Config& c)
{
    return !c.plane && !c.rotor && !c.boat && !c.hover && !c.airship && !c.mech && !c.skidSteer && c.tracks.empty() &&
        (!c.trailer || c.trailer->dog) && !c.wheels.empty();
}

// A gun an NPC driver fires: barrels of its own on the hull, shot straight (a turret turns only under the player's drive).
inline bool HullGun(const Weapon& w) { return !w.muzzles.empty() && !w.drop && !w.lob && !w.broadside; }

enum class Mode { kPursue, kCircle };

// Each feeler's clear share of its length, 1 = nothing in the way, and the ahead feeler's length.
struct Feelers {
    float left = 1, centre = 1, right = 1, leftSide = 1, rightSide = 1;
    float length = kFeelerMax;
};

struct Situation {
    // The vehicle's origin and its forward, level (unit).
    Vec3 origin, forward;
    float alongKmh = 0, topKmh = 100;
    // The target's place and velocity (game units/s); `riders` in the gang and this one's place among them.
    Vec3 target, targetVelocity;
    std::size_t slot = 0, riders = 1;
    Feelers clear;
    // Its guns fire only ahead (HullGun).
    bool gunRuns = false;
    // Where whoever is on foot near and to be rammed stands, the player or a companion; none: nobody is.
    std::optional<Vec3> ram;
    // Following (FollowAim) instead of hunting: the leader is `target`, facing `targetForward`; `parking`: they are off
    // their vehicle, so the follower pulls up and stops.
    bool follows = false, parking = false;
    Vec3 targetForward{0, 1, 0};
};

struct Controls {
    // -1..1: the bars' share of full lock, right positive; the pedal, forward positive, below zero the brake.
    float steer = 0, throttle = 0;
};

struct Brain {
    Mode mode = Mode::kPursue;
    float charge = 0, stuck = 0, reversing = 0, turningAway = 0, awaySide = 0, free = 0;
    int reverses = 0;
    // Heading through Situation::ram now. A gun run's way out, and how many have been made.
    bool ramming = false, leaving = false;
    int runs = 0;
    // The ram's line once it keeps to one (kCommit): where they stood then and the way there (level, unit).
    struct Line {
        Vec3 at, way;
    };
    std::optional<Line> line;
};

inline Vec3 Level(Vec3 v) { return {v.x, v.y, 0}; }

inline float FeelerLength(float speedKmh)
{
    return std::clamp(speedKmh / 3.6F * kFeelerSeconds * 70.0F, kFeelerMin, kFeelerMax);
}

// The turn from `forward` to `to` (both level), right positive, -pi..pi.
inline float TurnTo(Vec3 forward, Vec3 to) { return std::remainder(Heading(to) - Heading(forward), 2.0F * kPi); }

// Where the rider heads and how fast it wants to go there.
struct Aim {
    Vec3 at;
    float kmh = 0;
};

// Through Situation::ram, or on along the line it keeps to; none once it is past them, hit or missed.
inline std::optional<Aim> RamAim(Brain& b, const Situation& s)
{
    const Vec3 to = Level(*s.ram - s.origin);
    const float off = to.Length();
    if (!b.line && off < kCommit && off > 1.0F && Dot(s.forward, to) > kCommitCos * off) b.line = {*s.ram, to * (1.0F / off)};
    const bool past = b.line ? Dot(s.origin - b.line->at, b.line->way) > 0 : off < kPassed && Dot(s.forward, to) < 0;
    if (past) {
        b.ramming = false;
        b.line.reset();
        return std::nullopt;
    }
    return Aim{b.line ? b.line->at + b.line->way * kRunOut : *s.ram, kCircleKmh + kChargeKmh};
}

inline Aim AimFor(Brain& b, const Situation& s, float dt)
{
    const Vec3 away = Level(s.origin - s.target);
    const float distance = away.Length();
    const float targetKmh = Level(s.targetVelocity).Length() * 3.6F / 70.0F;
    const bool circles = targetKmh < kCircleTargetKmh;
    if (b.mode == Mode::kPursue && circles && distance < kCircleEnter) b.mode = Mode::kCircle;
    else if (b.mode == Mode::kCircle && (!circles || distance > (s.gunRuns ? kRunOut + 1300.0F : kCircleLeave))) b.mode = Mode::kPursue;
    const float slot = static_cast<float>(s.slot);
    if (!s.ram || b.mode != Mode::kCircle) b.ramming = false;
    if (!b.ramming) b.line.reset();
    if (b.mode == Mode::kCircle && s.gunRuns) {
        if (b.ramming) {
            if (const auto ram = RamAim(b, s)) return *ram;
            b.leaving = true;
        }
        const Vec3 out = distance > 1.0F ? away * (1.0F / distance) : s.forward;
        // Past it only when near: turning round at the far end it is still heading out.
        if (Dot(s.forward, out) > 0 && distance < (b.leaving ? kRunOut : 0.5F * kRunOut)) {
            b.leaving = true;
            return {s.origin + out * kRunOut, kCircleKmh};
        }
        if (std::exchange(b.leaving, false)) b.ramming = ++b.runs % kRamRun != 0 && s.ram;
        return {s.target + Vec3{out.y, -out.x, 0} * (s.slot % 2 ? kRunAside : -kRunAside), kCircleKmh};
    }
    if (b.mode == Mode::kCircle) {
        b.charge += dt;
        const float cycle = kChargeEvery + kChargeStagger * slot;
        if (b.charge >= cycle + kChargeSeconds) b.charge = 0;
        if (b.charge < cycle) b.ramming = false;
        else if (s.ram) {
            const Vec3 from = Level(s.origin - *s.ram);
            const float off = from.Length();
            b.ramming = b.ramming || off >= kRunUp;
            if (!b.ramming) return {s.origin + (off > 1.0F ? from * (1.0F / off) : s.forward) * kRunUp, kCircleKmh};
            if (const auto ram = RamAim(b, s)) return *ram;
            b.charge = 0;
        }
        const Vec3 out = distance > 1.0F ? away * (1.0F / distance) : s.forward;
        const float sense = s.slot % 2 ? 1.0F : -1.0F;
        return {s.target + RotateZ(sense * kCircleLead).Apply(out) * (kCircleRadius + kCircleRadiusStep * slot), kCircleKmh};
    }
    b.charge = 0;
    // Led by the time it takes to close at the top speed, and spread across the path while far.
    const float lead = std::min(2.0F, distance / std::max(1.0F, s.topKmh / 3.6F * 70.0F));
    const Vec3 ahead = s.target + Level(s.targetVelocity) * lead;
    const Vec3 to = Level(ahead - s.origin);
    const float length = to.Length();
    const Vec3 across = length > 1.0F ? Vec3{to.y, -to.x, 0} * (1.0F / length) : Vec3{};
    const float spread = (slot - 0.5F * static_cast<float>(s.riders - 1)) * kSpread * std::min(1.0F, distance / kSpreadFrom);
    return {ahead + across * spread, std::min(s.topKmh, targetKmh + distance * kCatchUpKmhPerUnit)};
}

// Following the player (a team member told to drive). Each follower's place is kFollowGap behind the leader, each slot
// kFollowGapStep further and alternate slots kFollowSide to either side, so they pull up clear of the leader's vehicle
// and of each other. While the leader moves, it steers for a point kFollowLead along the leader's way from its place
// (so it never turns round to a place it has passed) at the leader's speed plus kFollowCatchUp km/h per unit its place
// is ahead of it, less when it is past it. With the leader under kFollowStopKmh or parking, it heads for its place and
// stops within kFollowArrive of it, or where it is once past it and clear of the leader.
inline constexpr float kFollowGap = 700.0F, kFollowGapStep = 350.0F, kFollowSide = 250.0F, kFollowLead = 600.0F, kFollowCatchUp = 0.04F;
inline constexpr float kFollowArrive = 250.0F, kFollowStopKmh = 5.0F;

inline Aim FollowAim(const Situation& s)
{
    const Vec3 forward = Unit(Level(s.targetForward));
    const Vec3 right{forward.y, -forward.x, 0};
    const float side = s.slot % 2 ? 1.0F : -1.0F;
    const Vec3 place = s.target - forward * (kFollowGap + kFollowGapStep * static_cast<float>(s.slot)) + right * (side * kFollowSide);
    const float ahead = Dot(place - s.origin, forward);
    const float leaderKmh = Level(s.targetVelocity).Length() * 3.6F / 70.0F;
    if (s.parking || leaderKmh < kFollowStopKmh) {
        const float off = Level(place - s.origin).Length();
        const bool there = off < kFollowArrive || (ahead < 0 && Level(s.origin - s.target).Length() > 0.5F * kFollowGap);
        return {place, there ? 0.0F : std::min(s.topKmh, off * kFollowCatchUp)};
    }
    return {place + forward * kFollowLead, std::clamp(leaderKmh + ahead * kFollowCatchUp, 0.0F, s.topKmh)};
}

inline Controls Step(Brain& b, const Situation& s, float dt)
{
    if (b.reversing > 0) {
        b.reversing -= dt;
        // Backing up, the bars the other way swing the nose to the side it turns away to.
        return {-b.awaySide, -1.0F};
    }
    if (b.turningAway > 0) {
        b.turningAway -= dt;
        return {b.awaySide, std::clamp((kTurnAwayKmh - s.alongKmh) / kPedalKmh, 0.0F, 1.0F)};
    }
    const auto aim = s.follows ? FollowAim(s) : AimFor(b, s, dt);
    const float turn = TurnTo(s.forward, Level(aim.at - s.origin));
    const auto& c = s.clear;
    const float rightOpen = c.right + c.rightSide, leftOpen = c.left + c.leftSide;
    const float clearer = rightOpen != leftOpen ? (rightOpen > leftOpen ? 1.0F : -1.0F) : (turn >= 0 ? 1.0F : -1.0F);
    float steer = std::clamp(turn / kFullLock, -1.0F, 1.0F);
    // Ahead blocked: away to the clearer side (the aim's side when they are even); a side blocked: away from it.
    if (c.centre < 1.0F) steer += clearer * (1.0F - c.centre) * kAvoidAhead;
    steer = std::clamp(steer + (c.right - c.left) * kAvoidSide + (c.rightSide - c.leftSide) * kAvoidWhisker, -1.0F, 1.0F);
    const float sharp = std::min(1.0F, std::abs(turn) / kSharpTurn);
    float kmh = std::max(std::min(aim.kmh, kTurnKmh), aim.kmh * (1.0F - (1.0F - kSharpTurnShare) * sharp));
    if (c.centre < 1.0F) kmh = std::min(kmh, std::max(kWallKmh, c.centre * c.length / kFeelerSeconds / 70.0F * 3.6F));
    float throttle = std::clamp((kmh - s.alongKmh) / kPedalKmh, -1.0F, 1.0F);
    if (throttle < 0 && s.alongKmh < kCreepKmh) throttle = 0;

    b.free = s.alongKmh > kFreeKmh ? b.free + dt : 0;
    if (b.free > kFreeSeconds) b.reverses = 0;
    b.stuck = throttle > 0.3F && std::abs(s.alongKmh) < kStuckKmh ? b.stuck + dt : 0;
    if (b.stuck > kStuckSeconds) {
        b.stuck = 0;
        b.awaySide = b.reverses % 2 ? -clearer : clearer;
        b.reversing = kReverseSeconds;
        b.turningAway = kTurnAwaySeconds;
        ++b.reverses;
    }
    return {steer, throttle};
}

inline bool GivesUp(const Brain& b) { return b.reverses >= kReversesOnFoot; }

// Shooting from the saddle (ride-guns): through a burst of kBurstSeconds the trigger is pulled every kPullSeconds (a
// semi-automatic fires on each pull), then let go for kBurstRest, each slot kBurstRestStep longer so a gang's bursts
// spread. The first burst starts kAimSeconds after the pistol comes up.
inline constexpr float kAimSeconds = 0.6F, kPullSeconds = 0.4F, kBurstSeconds = 1.6F, kBurstRest = 2.0F, kBurstRestStep = 0.3F;

// Whether a mounted gun fires this frame of a clear shot: the whole burst through. `clock` starts at -kAimSeconds.
inline bool InBurst(float& clock, std::size_t slot, float dt)
{
    const float cycle = kBurstSeconds + kBurstRest + kBurstRestStep * static_cast<float>(slot);
    if ((clock += dt) >= cycle) clock -= cycle;
    return clock >= 0 && clock < kBurstSeconds;
}

// Whether the pistol's trigger is held this frame of a clear shot; `clock` starts at -kAimSeconds when it comes up.
inline bool TriggerHeld(float& clock, std::size_t slot, float dt)
{
    return InBurst(clock, slot, dt) && std::fmod(clock, kPullSeconds) < 0.5F * kPullSeconds;
}

}
