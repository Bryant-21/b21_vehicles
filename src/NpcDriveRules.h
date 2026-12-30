#pragma once

#include "GunnerRules.h"
#include "VehicleRules.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <span>
#include <utility>
#include <vector>

// An NPC driving a ground vehicle (Vehicles.cpp NpcDrive.inl): where it heads and how it works the pedal and the bars.
// The engine's navmesh plans walks for actors on foot. The gang shares the player's trail and checks its own way
// around corners. After kReversesOnFoot failed recoveries the rider gets off and the engine can take over.
// Game units (70 a metre) and km/h unless said; headings and turns are radians, right positive.
namespace vehicles::npcdrive {

inline bool DropsFuel(const Config& config, float roll) { return config.fuel && roll < 0.5F; }

// Climate records store ten-minute intervals. Switch halfway through each twilight.
inline bool AfterDark(float hour, int dawnBegin, int dawnEnd, int duskBegin, int duskEnd)
{
    return hour * 12.0F < dawnBegin + dawnEnd || hour * 12.0F >= duskBegin + duskEnd;
}

inline constexpr float kAttackEnter = 1800.0F, kAttackLeave = 2600.0F, kPassKmh = 45.0F;
inline constexpr float kChargeEvery = 7.0F, kChargeStagger = 1.2F, kChargeSeconds = 14.0F, kChargeKmh = 65.0F, kRunUp = 1500.0F, kPassed = 500.0F;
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
// tries its way again. kReversesOnFoot of those without kFreeSeconds of riding between them, and the rider gets off.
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
inline constexpr float kLane = 260.0F, kTrailReach = 2400.0F;
// Game units/s². Leave room for the time between road samples and for a downhill stop before water.
inline constexpr float kBraking = 420.0F;
inline constexpr float kCrewReach = 7500.0F, kCrewGap = 1400.0F, kCrewKmh = 35.0F;

// A free vehicle a raider or team member may take. A bike may have a dog cart (it tows none here).
inline bool Rideable(const Config& c)
{
    return !c.plane && !c.rotor && !c.boat && !c.hover && !c.airship && !c.mech && !c.skidSteer && c.tracks.empty() &&
        (!c.trailer || c.trailer->dog) && !c.wheels.empty();
}

inline const FormKey kPlazaApc{"B21_Vehicles.esp", 0x000802}, kPlazaTank{"B21_Vehicles.esp", 0x000DC0};

inline bool GroundCrew(const Config& c, bool assigned = false)
{
    return (assigned || c.key == kPlazaApc || c.key == kPlazaTank) && !c.plane && !c.rotor && !c.boat && !c.hover && !c.airship &&
        !c.mech && !c.trailer && !c.wheels.empty() && (c.skidSteer ? c.pivotDegPerS > 0 : c.tracks.empty());
}

// What the player may order a companion to drive (TeamOrder.inl): what they drive when told to follow, and tanks.
inline bool TeamDrivable(const Config& c) { return Rideable(c) || GroundCrew(c, true); }

enum class OrderSeat { kNone, kDriver, kGunner, kRider };

// The place aboard for a companion ordered into a vehicle: the wheel, else a gun, else a seat.
inline OrderSeat SeatFor(bool wheelFree, bool gunFree, bool seatFree)
{
    return wheelFree ? OrderSeat::kDriver : gunFree ? OrderSeat::kGunner : seatFree ? OrderSeat::kRider : OrderSeat::kNone;
}

struct OrderFacts {
    bool away = false, wreck = false, theirs = false, locked = false, flooded = false, drivable = true, dry = false;
    OrderSeat seat = OrderSeat::kDriver;
};
enum class OrderRefusal { kNone, kAway, kWreck, kTheirs, kLocked, kFlooded, kKind, kDry, kFull };

// What it needs to be driven counts only for whoever takes the wheel.
inline OrderRefusal RefusalOf(const OrderFacts& f)
{
    // A wreck has no chassis, which reads as away too.
    if (f.wreck) return OrderRefusal::kWreck;
    if (f.away) return OrderRefusal::kAway;
    if (f.theirs) return OrderRefusal::kTheirs;
    if (f.locked) return OrderRefusal::kLocked;
    if (f.seat == OrderSeat::kNone) return OrderRefusal::kFull;
    if (f.seat != OrderSeat::kDriver) return OrderRefusal::kNone;
    if (f.flooded) return OrderRefusal::kFlooded;
    if (!f.drivable) return OrderRefusal::kKind;
    return f.dry ? OrderRefusal::kDry : OrderRefusal::kNone;
}

// How far a point (vehicle axes) is from the hull, level.
inline float FromHull(const Box& hull, Vec3 at)
{
    const Vec3 nearest{std::clamp(at.x, hull.min.x, hull.max.x), std::clamp(at.y, hull.min.y, hull.max.y), at.z};
    return (at - nearest).Length();
}

// The walk to an ordered vehicle. A step does not always end at the hull, so one who comes no closer for a moment boards
// from kOrderReach; one who comes no closer at all gives up, except in a fight.
inline constexpr float kOrderBeside = 120.0F, kOrderReach = 350.0F, kOrderCloser = 16.0F;
inline constexpr float kOrderStillSeconds = 2.0F, kOrderGiveUpSeconds = 10.0F;
enum class OrderStep { kWalk, kBoard, kGiveUp };
struct OrderWalk {
    float nearest = 1e9F, still = 0;
};
inline OrderStep StepWalk(OrderWalk& w, float away, bool fighting, float dt)
{
    if (away <= kOrderBeside) return OrderStep::kBoard;
    if (away < w.nearest - kOrderCloser) w = {away, 0};
    else if (!fighting) w.still += dt;
    if (w.still >= kOrderStillSeconds && away <= kOrderReach) return OrderStep::kBoard;
    return w.still >= kOrderGiveUpSeconds ? OrderStep::kGiveUp : OrderStep::kWalk;
}

struct Foe {
    float distance = 0;
    bool clear = false;
};

// Whom a crew fights: the nearest it can hit from here, else the nearest.
inline std::optional<std::size_t> PickFoe(std::span<const Foe> foes)
{
    const auto best = std::ranges::min_element(foes, {}, [](const Foe& f) { return std::pair{!f.clear, f.distance}; });
    return best == foes.end() ? std::nullopt : std::optional(static_cast<std::size_t>(best - foes.begin()));
}

// Unassigned drivers use hull mounts only.
inline bool HullGun(const Weapon& w) { return !w.muzzles.empty() && !w.drop && !w.lob && !w.broadside; }

inline std::optional<Aim> TrackTurret(GunAim& gun, Vec3 local, const Turret& turret, float dt)
{
    const auto wanted = AimAngles(local);
    gun = StepAim(gun, wanted, turret, dt);
    if (TurretPitch(wanted.pitch, turret) != wanted.pitch || !gunner::OnTarget(gun.at, wanted)) return {};
    return gun.at;
}

enum class Mode { kPursue, kAttack };

// Each feeler's clear share of its length, 1 = nothing in the way, and the ahead feeler's length.
struct Feelers {
    float left = 1, centre = 1, right = 1, leftSide = 1, rightSide = 1;
    float length = kFeelerMax;
};

struct Aim {
    Vec3 at;
    float kmh = 0;
};

struct Road {
    std::optional<Vec3> via;
    float limit = 1e3F, turn = 0;
    bool reverse = true, singleFile = false, deepWater = false;
    std::optional<Aim> maneuver;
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
    bool vehicle = false, sight = true;
    Road road;
    float trafficKmh = 1e3F;
    bool crew = false, skidSteer = false;
    bool retreat = false;
    bool delivery = false;
    float deliveryKmh = 20;
};

struct Controls {
    // -1..1: the bars' share of full lock, right positive; the pedal, forward positive, below zero the brake.
    float steer = 0, throttle = 0;
    bool hold = false;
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

struct Trail {
    std::vector<Vec3> points;

    void Record(Vec3 at)
    {
        const float step = points.empty() ? 0 : (at - points.back()).Length();
        if (!points.empty() && step < 160.0F) return;
        if (step > 1200.0F) points.clear();
        if (points.size() == 80) points.erase(points.begin());
        points.push_back(at);
    }

    // Join as far along the route as the vehicle fits. Do not turn back to a point already passed.
    template <class Clear>
    std::optional<Vec3> Join(Vec3 origin, Vec3 target, Clear clear, std::optional<Vec3> previous = {}) const
    {
        const Vec3 way = Level(target - origin);
        const float length = way.Length();
        if (length < 200.0F || clear(origin, target)) return {};
        const auto nearest = std::ranges::min_element(points, {}, [origin](Vec3 p) { return (p - origin).Length(); });
        int probes = 0;
        for (auto it = points.end(); it != nearest && probes < 16;) {
            const Vec3 at = *--it;
            const float away = (at - origin).Length();
            if (away > kTrailReach || away < 220.0F || (at - target).Length() < 120.0F) continue;
            ++probes;
            if (clear(origin, at)) return at;
        }
        // No usable trail. Keep a detour fixed until the direct line opens, checking its exit as well as its approach.
        if (length < 500.0F) return {};
        const Vec3 along = way * (1.0F / length), right{along.y, -along.x, 0};
        const Vec3 end = origin + (target - origin) * std::min(1.0F, kTrailReach / length);
        const auto open = [&](Vec3 at) { return clear(origin, at) && clear(at, end); };
        if (previous && Dot(*previous - origin, along) > 220.0F && (*previous - origin).Length() < kTrailReach && open(*previous)) return previous;
        for (float offset : {360.0F, -360.0F, 720.0F, -720.0F}) {
            const Vec3 at = (origin + end) * 0.5F + right * offset;
            if (open(at)) return at;
        }
        return {};
    }
};

// Floor returns a drivable height near the previous sample, or none at a drop, steep bank or deep water.
template <class Floor>
float Supported(Vec3 start, Vec3 direction, float length, Floor floor)
{
    const int count = std::max(1, static_cast<int>(std::ceil(length / 150.0F)));
    const float step = length / count;
    float z = start.z;
    for (int i = 1; i <= count; ++i) {
        Vec3 at = start + direction * (i * step);
        at.z = z;
        const auto next = floor(at);
        if (!next || std::abs(*next - z) > 35.0F + step * 0.5F) return (i - 1) * step;
        z = *next;
    }
    return length;
}

template <class Blocked, class Floor>
bool RoadClear(Vec3 from, Vec3 to, float half, Blocked blocked, Floor floor, float reach = kTrailReach)
{
    const Vec3 way = Level(to - from);
    const float length = way.Length();
    if (length < 1.0F) return std::abs(to.z - from.z) < 100.0F;
    const Vec3 along = way * (1.0F / length), edge = Vec3{along.y, -along.x, 0} * half;
    const float span = std::min(reach, length);
    for (const auto side : {Vec3{}, edge, edge * -1.0F}) {
        const Vec3 start = from + side + kUp * 55.0F;
        if (blocked(start, start + (to - from) * (span / length))) return false;
    }
    for (const auto side : {edge, edge * -1.0F})
        if (Supported(from + side, along, span, floor) < span) return false;
    return true;
}

inline void Edge(Road& road, float left, float right, float reach, float nose)
{
    const float clear = std::min(left, right);
    if (clear >= reach) return;
    road.singleFile = true;
    road.turn = std::clamp((right - left) / 240.0F, -1.0F, 1.0F);
    const float stop = nose + (road.deepWater ? 400.0F : 140.0F);
    road.limit = std::sqrt(2.0F * kBraking * std::max(0.0F, clear - stop)) * 3.6F / 70.0F;
}

// Keep a bumper gap and a little over half a second of headway. For crossing paths the lower slot goes first.
inline void YieldTo(Situation& s, Vec3 other, Vec3 velocity, float width, float length, bool priority)
{
    const Vec3 to = other - s.origin;
    if (std::abs(to.z) > 140.0F) return;
    const Vec3 right{s.forward.y, -s.forward.x, 0};
    const float ahead = Dot(to, s.forward), across = Dot(to, right);
    if (std::abs(across) < width && ahead < 0 && -ahead < length + 230.0F) s.road.reverse = false;
    if (ahead <= 0 || ahead > length + 1400.0F) return;
    const float along = Dot(velocity, s.forward);
    const float closing = s.alongKmh * 70.0F / 3.6F - along;
    const float arrival = std::clamp(ahead / std::max(1.0F, closing), 0.0F, 0.9F);
    if (std::abs(across) >= width && (!priority || std::abs(across + Dot(velocity, right) * arrival) >= width)) return;
    const float pace = std::max(0.0F, along * 3.6F / 70.0F);
    const float gap = ahead - length - 70.0F - pace * 11.0F;
    s.trafficKmh = std::min(s.trafficKmh, std::max(0.0F, pace + gap * 0.06F));
}

inline float FeelerLength(float speedKmh)
{
    return std::clamp(speedKmh / 3.6F * kFeelerSeconds * 70.0F, kFeelerMin, kFeelerMax);
}

// The turn from `forward` to `to` (both level), right positive, -pi..pi.
inline float TurnTo(Vec3 forward, Vec3 to) { return std::remainder(Heading(to) - Heading(forward), 2.0F * kPi); }

// Replanned at the road scan rate. A maneuver is only used if both wheel paths to it are open.
inline std::optional<Aim> Maneuver(const Situation& s)
{
    const Vec3 to = Level(s.target - s.origin);
    const float distance = to.Length();
    if (s.retreat) {
        // Back away with the guns on target rather than turning across the player.
        if (Dot(s.forward, to) > 0.5F * distance) return Aim{s.origin - s.forward * 800.0F, -kTurnAwayKmh};
        return Aim{s.origin + Unit(s.forward - Unit(to)) * kRunUp, std::min(s.topKmh, kCrewKmh)};
    }
    if (!s.vehicle || (!s.crew && s.riders < 2)) return {};
    const Vec3 velocity = Level(s.targetVelocity);
    const float speed = velocity.Length();
    if (speed < 200.0F) return {};
    const Vec3 way = Unit(velocity), right{way.y, -way.x, 0};
    const float ahead = -Dot(to, way), across = -Dot(to, right);
    const float kmh = speed * 3.6F / 70.0F;
    if (s.slot == 0 || s.gunRuns) {
        if (distance < kAttackEnter) return {};
        // Solve |to + velocity * t| = closingSpeed * t. The conjugate also works at equal speeds.
        const float top = s.crew ? std::min(s.topKmh, kCrewKmh) : s.topKmh;
        const float closingSpeed = top * 70.0F / 3.6F;
        const float along = Dot(to, velocity);
        const float discriminant = along * along + Dot(to, to) * (closingSpeed * closingSpeed - speed * speed);
        if (discriminant < 0) return {};
        const float closing = std::sqrt(discriminant) - along;
        if (closing <= 0) return {};
        const float time = std::min(2.5F, Dot(to, to) / closing);
        return Aim{s.target + velocity * time, top};
    }
    // The first bike beside the lead overtakes, merges and holds until passed or dodged.
    if (s.slot == 1) {
        const bool oncoming = Dot(s.forward, way) < 0;
        if (ahead > 0 && ahead < kTrailReach && std::abs(across) < 110.0F && s.sight)
            return Aim{s.target + way * (ahead + (oncoming ? -400.0F : 400.0F)), 0};
        const float lead = oncoming ? 300.0F : std::clamp(speed, 700.0F, 1600.0F);
        if (ahead > lead && ahead < kTrailReach && std::abs(across) < kLane * 3.0F)
            return Aim{s.target + way * (ahead + (oncoming ? -500.0F : 700.0F)), std::min(s.topKmh, oncoming ? kCrewKmh : kmh + 10.0F)};
        if (!oncoming && ahead <= lead)
            return Aim{s.target + way * (lead + 600.0F) - right * (kLane * 2.0F), std::min(s.topKmh, kmh + 25.0F)};
        return {};
    }
    // A right-handed shooter on the player's right needs to hang back to fire across the bars.
    const float side = (s.slot % 2 ? -3.0F : 2.0F) * kLane;
    const float gap = (s.slot % 2 ? 0.0F : 450.0F) + static_cast<float>((s.slot - 2) / 2) * kLane;
    if (ahead > 450.0F - gap) return {};
    return Aim{s.target + way * (650.0F - gap) + right * side, std::min(s.topKmh, std::max(kWallKmh, kmh - (ahead + gap) * kCatchUpKmhPerUnit))};
}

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
    return Aim{b.line ? b.line->at + b.line->way * kRunOut : *s.ram, kChargeKmh};
}

// Trail a moving vehicle in staggered lanes. The aim stays ahead of the rider even after reaching the desired gap,
// otherwise passing the assigned point makes the bike turn a full circle.
inline Aim Chase(const Situation& s, float distance, float targetKmh)
{
    const Vec3 to = Level(s.target - s.origin);
    const float gap = 850.0F + (s.road.singleFile ? 350.0F : 170.0F) * static_cast<float>(s.slot);
    if (targetKmh < 5.0F || Dot(to, s.targetVelocity) < 0) {
        const float angle = TurnTo(s.forward, to);
        const bool facing = s.gunRuns ? std::abs(angle) < 0.22F : angle > -0.8F && angle < 2.2F;
        const bool holding = s.trafficKmh < kCreepKmh || s.road.limit == 0;
        if (s.sight && facing && (holding || distance < gap + 220.0F)) return {s.target, 0};
        if (targetKmh < 5.0F) {
            if (!facing && distance < 1000.0F) return {s.origin + s.forward * kRunUp, 30.0F};
            return {s.target, std::min(s.topKmh, std::max(18.0F, (distance - gap) * 0.05F))};
        }
    }
    const Vec3 way = Unit(Level(s.targetVelocity)), right{way.y, -way.x, 0};
    const float side = s.gunRuns || s.slot == 0 || s.road.singleFile ? 0.0F : (s.slot % 2 ? -kLane : kLane);
    const float behind = Dot(to, way);
    const float lead = s.road.singleFile ? 0 : std::clamp((distance - gap) * 0.0005F, 0.0F, 1.5F);
    const Vec3 aim = s.target + Level(s.targetVelocity) * lead + right * side;
    const float error = behind > 0 ? distance - gap : distance;
    return {aim, std::clamp(targetKmh + error * kCatchUpKmhPerUnit, 0.0F, s.topKmh)};
}

inline Aim AimFor(Brain& b, const Situation& s, float dt)
{
    const Vec3 away = Level(s.origin - s.target);
    const float distance = away.Length();
    const float targetKmh = Level(s.targetVelocity).Length() * 3.6F / 70.0F;
    if (s.vehicle || s.road.via || s.road.maneuver) {
        b.mode = Mode::kPursue;
        b.charge = 0;
        b.leaving = b.ramming = false;
        b.line.reset();
        if (s.road.maneuver) return *s.road.maneuver;
        if (s.vehicle) {
            const auto aim = Chase(s, distance, targetKmh);
            if (!s.road.via || (s.sight && aim.kmh == 0)) return aim;
        }
        return {*s.road.via, std::min(s.topKmh, std::clamp(targetKmh + distance * 0.02F, 24.0F, 55.0F))};
    }
    if (distance < kAttackEnter) b.mode = Mode::kAttack;
    else if (distance > (s.gunRuns ? kRunOut + 1300.0F : kAttackLeave)) b.mode = Mode::kPursue;
    const float slot = static_cast<float>(s.slot);
    if (!s.ram || b.mode != Mode::kAttack) b.ramming = false;
    if (!b.ramming) b.line.reset();
    if (b.mode == Mode::kAttack && s.gunRuns) {
        if (b.ramming) {
            if (const auto ram = RamAim(b, s)) return *ram;
            b.leaving = true;
        }
        const Vec3 out = distance > 1.0F ? away * (1.0F / distance) : s.forward;
        // Past it only when near: turning round at the far end it is still heading out.
        if (Dot(s.forward, out) > 0 && distance < (b.leaving ? kRunOut : 0.5F * kRunOut)) {
            b.leaving = true;
            return {s.origin + out * kRunOut, kPassKmh};
        }
        if (std::exchange(b.leaving, false)) b.ramming = ++b.runs % kRamRun != 0 && s.ram;
        return {s.target + Vec3{out.y, -out.x, 0} * (s.slot % 2 ? kRunAside : -kRunAside), kPassKmh};
    }
    if (b.mode == Mode::kAttack) {
        b.charge += dt;
        const float cycle = kChargeEvery + kChargeStagger * slot;
        if (b.charge >= cycle + kChargeSeconds) b.charge = 0;
        if (b.charge < cycle) b.ramming = false;
        else if (s.ram) {
            const Vec3 from = Level(s.origin - *s.ram);
            const float off = from.Length();
            b.ramming = b.ramming || off >= kRunUp;
            if (!b.ramming) return {s.origin + (off > 1.0F ? from * (1.0F / off) : s.forward) * kRunUp, kPassKmh};
            if (const auto ram = RamAim(b, s)) return *ram;
            b.charge = 0;
        }
        // Fire on approach, then pass to the target's left to keep them on the pistol side.
        if (b.charge < 3.0F && s.sight && distance > 550.0F && Dot(away, s.forward) < -0.6F * distance)
            return {s.target, std::max(0.0F, (distance - 1050.0F) * 0.04F)};
        if (distance < kRunUp && Dot(away, s.forward) > 0) return {s.origin + s.forward * kRunUp, kPassKmh};
        return {s.target + Vec3{away.y, -away.x, 0} * (550.0F / std::max(1.0F, distance)), 32.0F};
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
    if (s.delivery) {
        const float distance = Level(s.target - s.origin).Length();
        return {s.target, distance < kFollowArrive ? 0.0F : std::min(s.deliveryKmh, distance * kFollowCatchUp)};
    }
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
    if (s.road.maneuver && s.road.maneuver->kmh <= 0) {
        b = {};
        if (s.road.maneuver->kmh < 0) {
            if (!s.road.reverse) return {0, 0, true};
            return {0, std::clamp((s.road.maneuver->kmh - s.alongKmh) / kPedalKmh, -1.0F, 0.0F)};
        }
        if (s.alongKmh <= kCreepKmh) return {0, 0, true};
        const float turn = TurnTo(s.forward, Level(s.road.maneuver->at - s.origin));
        return {std::clamp(turn / kFullLock, -1.0F, 1.0F), -1.0F, true};
    }
    Aim crewAim;
    if (s.crew) {
        const float gap = Level(s.target - s.origin).Length() - kCrewGap;
        if (gap <= 0 && !(s.retreat && s.road.maneuver)) {
            b = {};
            return {0, s.alongKmh > kCreepKmh ? -1.0F : 0.0F, true};
        }
        crewAim = {s.road.via.value_or(s.target), std::min(s.topKmh, std::clamp(gap * kCatchUpKmhPerUnit, kWallKmh, kCrewKmh))};
        if (s.road.maneuver) crewAim = *s.road.maneuver;
    }
    if (!s.road.reverse) b.reversing = 0;
    if (b.reversing > 0) {
        b.reversing -= dt;
        // Backing up, the bars the other way swing the nose to the side it turns away to.
        return {-b.awaySide, -1.0F};
    }
    const float limit = std::min(s.trafficKmh, s.road.limit);
    if (b.turningAway > 0 && limit >= kTurnAwayKmh) {
        b.turningAway -= dt;
        return {b.awaySide, std::clamp((kTurnAwayKmh - s.alongKmh) / kPedalKmh, 0.0F, 1.0F)};
    }
    b.turningAway = 0;
    const auto aim = s.crew ? crewAim : s.follows ? FollowAim(s) : AimFor(b, s, dt);
    const float turn = TurnTo(s.forward, Level(aim.at - s.origin));
    if (s.skidSteer && std::abs(turn) > kFullLock && limit >= kCreepKmh && s.road.turn == 0) {
        b.stuck = 0;
        return {std::copysign(1.0F, turn), s.alongKmh > kCreepKmh ? -1.0F : 0.0F};
    }
    // Just passed head-on, make a three-point turn while still on the road. A forward U-turn runs into the houses.
    if (!s.crew && s.vehicle && s.sight && s.road.reverse && !s.road.via && std::abs(turn) > 1.8F && std::abs(s.alongKmh) < kTurnKmh &&
        Dot(s.forward, s.targetVelocity) < -100.0F && Dot(s.forward, s.target - s.origin) < -300.0F) {
        b.awaySide = std::copysign(1.0F, turn);
        b.reversing = 1.2F;
        b.turningAway = kTurnAwaySeconds;
        return {-b.awaySide, -1.0F};
    }
    const auto& c = s.clear;
    const float rightOpen = c.right + c.rightSide, leftOpen = c.left + c.leftSide;
    const float clearer = s.road.via || rightOpen == leftOpen ? std::copysign(1.0F, turn) : (rightOpen > leftOpen ? 1.0F : -1.0F);
    float steer = std::clamp(turn / kFullLock, -1.0F, 1.0F);
    // A feeler can see open air where a checked route found a missing bridge deck.
    if (c.centre < 1.0F) steer += clearer * (1.0F - c.centre) * kAvoidAhead;
    steer = std::clamp(steer + (c.right - c.left) * kAvoidSide + (c.rightSide - c.leftSide) * kAvoidWhisker, -1.0F, 1.0F);
    if (s.road.turn != 0) steer = std::lerp(steer, s.road.turn, std::abs(s.road.turn));
    const float sharp = std::min(1.0F, std::abs(turn) / kSharpTurn);
    float kmh = std::max(std::min(aim.kmh, kTurnKmh), aim.kmh * (1.0F - (1.0F - kSharpTurnShare) * sharp));
    if (c.centre < 1.0F) kmh = std::min(kmh, std::max(kWallKmh, c.centre * c.length / kFeelerSeconds / 70.0F * 3.6F));
    kmh = std::min(kmh, limit);
    float throttle = std::clamp((kmh - s.alongKmh) / kPedalKmh, -1.0F, 1.0F);
    if (throttle < 0 && s.alongKmh < kCreepKmh) throttle = 0;
    if (s.alongKmh < -kCreepKmh && !s.road.reverse) throttle = 1;
    if (s.road.limit == 0 && s.alongKmh >= 0) throttle = s.alongKmh > kCreepKmh ? -1.0F : 0.0F;

    b.free = s.alongKmh > kFreeKmh ? b.free + dt : 0;
    if (b.free > kFreeSeconds) b.reverses = 0;
    const bool blocked = aim.kmh > kCreepKmh && limit < kCreepKmh;
    b.stuck = (throttle > 0.3F || blocked) && std::abs(s.alongKmh) < kStuckKmh ? b.stuck + dt : 0;
    if (b.stuck > (s.trafficKmh < kCreepKmh ? 2.0F * kStuckSeconds : kStuckSeconds)) {
        b.stuck = 0;
        b.awaySide = s.road.turn != 0 ? std::copysign(1.0F, s.road.turn) : (b.reverses % 2 ? -clearer : clearer);
        b.reversing = kReverseSeconds;
        b.turningAway = kTurnAwaySeconds;
        ++b.reverses;
    }
    return {steer, throttle, s.road.limit == 0};
}

inline bool GivesUp(const Brain& b) { return b.reverses >= kReversesOnFoot; }

// Raiders have shorter windows to fire as they turn. Keep passengers' longer aim and rest times.
inline constexpr float kAimSeconds = 0.6F, kRaiderAimSeconds = 0.25F, kPullSeconds = 0.4F, kBurstSeconds = 1.6F;
// The guns are made for fights with the player's vehicles. People on foot would fall in seconds.
inline constexpr float kGuestRestSeconds = 5.0F;

inline bool InBurst(float& clock, std::size_t slot, float dt, bool raider)
{
    const float cycle = kBurstSeconds + (raider ? 1.2F : 2.0F) + (raider ? 0.12F : 0.3F) * static_cast<float>(slot);
    if ((clock += dt) >= cycle) clock -= cycle;
    return clock >= 0 && clock < kBurstSeconds;
}

inline bool TriggerHeld(float& clock, std::size_t slot, float dt, bool raider = false)
{
    return InBurst(clock, slot, dt, raider) && std::fmod(clock, kPullSeconds) < 0.5F * kPullSeconds;
}

}
