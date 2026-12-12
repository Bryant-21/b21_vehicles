#pragma once

#include "RiderRules.h"

// Boats (a catalog vehicle with `boat`): the Havok vehicle's wheels cast on a layer that meets nothing, and
// every frame this model gives the chassis its buoyancy, the water's drag, the propeller's push and the rudder's turn.
// Pure math in Havok units (metres, seconds, radians) except the catalog's game units; Vehicles.cpp (Sail) writes the
// result to the chassis body, and the physics step that follows adds gravity and collisions.
namespace vehicles::boat {

// The hull floats on kAcross x kAlong points over its waterline box, at the keel's height and centred under the centre
// of mass, so it floats level wherever Havok put that centre (the convex hull's own).
inline constexpr int kAcross = 2, kAlong = 4, kPoints = kAcross * kAlong;
// Share of critical damping of the hull's bob (the points' vertical speed).
inline constexpr float kHeaveDamping = 0.5F;
// A point deeper than this many drafts pushes no harder (a hull dropped in from above).
inline constexpr float kMaxDepthDrafts = 2.0F;
// 1/s: the water against a hull sliding sideways, the rudder pulling the turn to its rate, and pitch and roll beyond
// the points' own damping.
inline constexpr float kSideDrag = 2.0F, kRudderGain = 1.5F, kRockDamping = 0.5F;
// Astern the propeller pushes this share of its thrust; the rudder turns fully from this share of the top speed.
inline constexpr float kAsternShare = 0.4F, kRudderShare = 0.4F;
// 1/s: the ground under a beached hull holds its slide and its turn.
inline constexpr float kBeachFriction = 3.0F;
// Game units: a keel this close above the ground is on it.
inline constexpr float kBeachContact = 20.0F;

struct Motion {
    Vec3 velocity, spin;
};

struct Controls {
    float throttle = 0;  // -1 astern .. 1 ahead
    float rudder = 0;    // -1 left .. 1 right
};

// A hull heels into its turn by kHeelShare of the angle a bike would lean to balance the turn's pull, at most kHeelMax
// (radians, to the right). `along` m/s, `yaw` rad/s (left positive).
inline constexpr float kHeelShare = 0.5F, kHeelMax = 8.0F * kDegToRad;
inline float Heel(float along, float yaw, float gravity)
{
    if (gravity <= 0) return 0;
    return std::clamp(kHeelShare * std::atan(-along * yaw / gravity), -kHeelMax, kHeelMax);
}

// W / left stick up ahead, S astern, A / D and the stick's X the rudder.
inline Controls ControlsOf(const AnalogInput& input) { return {-input.positionY, input.positionX}; }

// The points the hull floats on, from under the centre of mass (chassis, game units, z 0: the keel).
inline std::array<Vec3, kPoints> HullPoints(const Boat& b)
{
    std::array<Vec3, kPoints> points;
    for (int i = 0; i < kAcross; ++i)
        for (int j = 0; j < kAlong; ++j)
            points[i * kAlong + j] = {i == 0 ? -b.halfBeam : b.halfBeam, b.halfLength * (2.0F * float(j) / float(kAlong - 1) - 1.0F), 0};
    return points;
}

// FO4's water is flat, so the driven boat rides an invisible swell (Float's `sea`) laid out in the hull's own frame. A
// long wave runs along the hull, twice its length but never under kSwellMinLength nor what the top speed crosses in
// kSwellTopPeriod (a fast hull would otherwise meet crests quicker than it can rise to them). Its crests pass bow to
// stern at deep water's speed plus the hull's, so the bow pitches more often the faster it goes; a shorter wave runs
// across and rocks it. Height grows from kSwellCalm at rest to the full kSwellSteepness of the length (1.8 degrees of
// slope) at top speed.
inline constexpr float kSwellMinLength = 12.0F, kSwellTopPeriod = 1.5F, kSwellSteepness = 0.005F, kSwellCalm = 0.3F;
// The wave across, against the one along: its length and height.
inline constexpr float kSwellAcrossLength = 0.62F, kSwellAcrossHeight = 0.6F;

// Seconds the swell has run and metres the hull has made ahead through it.
struct Sea {
    float time = 0, run = 0;
};

// The swell's rise over the still surface under the hull's point (x right, y ahead of the centre of mass; m), `pace`
// the speed through the water over the top speed.
inline float SwellAt(const Boat& b, float x, float y, const Sea& sea, float pace, float gravity)
{
    const float length = std::max({kSwellMinLength, 4.0F * b.halfLength * kGameToHavok, b.topSpeedKmh / 3.6F * kSwellTopPeriod});
    const float height = kSwellSteepness * length * (kSwellCalm + (1.0F - kSwellCalm) * std::clamp(pace, 0.0F, 1.0F));
    const float along = 2.0F * kPi / length, across = along / kSwellAcrossLength;
    return height * (std::sin(along * (y + sea.run) + std::sqrt(gravity * along) * sea.time) +
                        kSwellAcrossHeight * std::sin(across * x + std::sqrt(gravity * across) * sea.time + 1.7F));
}

// One frame. `origin` is the keel's place and `com` the centre of mass (world, m); `surface` the water's height (m), none
// out of water; `beached` that the keel sits on the ground. `gravity` is the world's (m/s^2) and `gravityFactor` the
// share of it the coming step adds to this body (FO4 sets fWaterGravityFactor, 0.1, on a body it has in water).
// `unitInertia`: the catalog's about the chassis' right, forward and up (pitch, roll, yaw). `slope`: the surface's rise
// per unit of world x and y from over `origin` (a hover car's floor, HoverPlane; water is level). `sea`: a driven boat's
// swell (none for a hover car).
inline Motion Float(const Boat& b, Vec3 unitInertia, const Basis& axes, Vec3 origin, Vec3 com, Motion m, Controls c, std::optional<float> surface,
    bool beached, float gravity, float gravityFactor, float dt, Vec3 slope = {}, std::optional<Sea> sea = std::nullopt)
{
    const float top = b.topSpeedKmh / 3.6F, ahead = Dot(m.velocity, axes.c1), pace = std::abs(ahead) / top;
    // A planing hull's bow rides up with its speed ahead (`trim_deg` at the top speed): the surface tilts under it.
    const Vec3 level = Vec3{axes.c1.x, axes.c1.y, 0} * (1.0F / std::max(1e-4F, std::hypot(axes.c1.x, axes.c1.y)));
    const float trim = std::tan(b.trimDeg * kDegToRad * std::clamp(ahead / top, 0.0F, 1.0F));
    const auto surfaceAt = [&](Vec3 at) {
        const Vec3 hull = axes.ApplyInverse(at - com);
        return *surface + slope.x * (at.x - origin.x) + slope.y * (at.y - origin.y) + trim * Dot(at - com, level) +
               (sea ? SwellAt(b, hull.x, hull.y, *sea, pace, gravity) : 0.0F);
    };
    const float draft = b.draft * kGameToHavok;
    // Each point carries its share of the weight the step adds and pushes back as a spring with all of gravity's
    // stiffness, so the hull floats at its draft and rights itself as briskly whatever share the engine adds.
    const float share = gravity * gravityFactor / float(kPoints), stiffness = gravity / (float(kPoints) * draft);
    const float damping = 2.0F * kHeaveDamping * std::sqrt(gravity / draft) / float(kPoints);
    const Vec3 centre = axes.ApplyInverse(com - origin);
    // Heeling, the points on the low side float that much deeper and the high side's shallower, so the springs settle
    // the hull at the heel rather than fight it; at most half a draft, so a wide shallow hull keeps its outer side wet.
    const float heel = b.heels ? Heel(Dot(m.velocity, axes.c1), Dot(m.spin, kUp), gravity) : 0.0F;
    const float tilt = std::copysign(std::min(b.halfBeam * kGameToHavok * std::tan(std::abs(heel)), 0.5F * draft), heel);
    Vec3 lift, torque;
    int wet = 0;
    for (const auto point : HullPoints(b)) {
        const Vec3 local = point * kGameToHavok + Vec3{centre.x, centre.y, 0};
        const Vec3 at = origin + axes.Apply(local);
        const float depth = surface ? surfaceAt(at) - at.z : 0.0F;
        if (depth <= 0) continue;
        ++wet;
        const float rising = m.velocity.z + Cross(m.spin, at - com).z;
        const float rest = draft + (point.x > 0 ? tilt : -tilt);
        const float push = std::max(0.0F, share + stiffness * (std::min(depth, kMaxDepthDrafts * draft) - rest) - damping * rising);
        lift.z += push;
        // Levered at the centre of mass's height: the righting comes from the points' depths alone, wherever Havok put
        // the centre (a hull fitted high would otherwise tip over its own points).
        torque = torque + Cross(axes.Apply({local.x - centre.x, local.y - centre.y, 0}), {0, 0, push});
    }
    const Vec3 turning = axes.ApplyInverse(torque);
    Vec3 v = m.velocity + lift * dt;
    Vec3 spin = m.spin + axes.Apply({turning.x / unitInertia.x, turning.y / unitInertia.y, turning.z / unitInertia.z}) * dt;

    // The water's drag on the wetted share: hard against sliding sideways, and along the hull quadratic, so full
    // thrust holds the top speed.
    const float afloat = float(wet) / float(kPoints);
    const float side = Dot(v, axes.c0), along = Dot(v, axes.c1);
    v = v - axes.c0 * (side * std::min(1.0F, kSideDrag * afloat * dt));
    v = v - axes.c1 * (along * std::min(1.0F, b.thrust / (top * top) * std::abs(along) * afloat * dt));
    if (const Vec3 propeller = origin + axes.Apply(b.propeller * kGameToHavok); surface && propeller.z < surfaceAt(propeller))
        v = v + axes.c1 * (b.thrust * (c.throttle >= 0 ? c.throttle : c.throttle * kAsternShare) * dt);

    // The rudder pulls the yaw rate toward its own, which grows with the speed through the water up to kRudderShare of
    // the top speed and turns the other way astern (a hover car's is the full rate at any speed, the same way astern);
    // a right rudder turns clockwise seen from above.
    const float yaw = Dot(spin, kUp);
    const float way = b.turnsAtRest ? 1.0F : std::clamp(along / (kRudderShare * top), -1.0F, 1.0F);
    const float wanted = -c.rudder * b.turnDegPerS * kDegToRad * way;
    const Vec3 rock = spin - kUp * yaw;
    spin = kUp * (yaw + (wanted - yaw) * std::min(1.0F, kRudderGain * afloat * dt)) + rock * (1.0F - std::min(1.0F, kRockDamping * afloat * dt));
    if (beached) {
        const float hold = std::exp(-kBeachFriction * dt);
        v = {v.x * hold, v.y * hold, v.z};
        spin = spin - kUp * (Dot(spin, kUp) * (1.0F - hold));
    }
    return {v, spin};
}

// A hover car floats on Float as a boat on a cushion of air: its "water" is kHoverCushion over where its bottom rides,
// `height` over the floor (HoverPlane: the ground and water under it and kHoverLookAhead ahead, tilted as the ground
// is), and its push comes from its bottom, so it drives while it is on the cushion. With no floor in reach, or a dead
// engine, nothing holds it up.
inline constexpr float kHoverCushion = 20.0F, kHoverLookAhead = 0.5F;
inline Boat HoverAsBoat(const Hover& h)
{
    return {.draft = kHoverCushion, .halfBeam = h.halfBeam, .halfLength = h.halfLength, .thrust = h.thrust, .topSpeedKmh = h.topSpeedKmh,
        .turnDegPerS = h.turnDegPerS, .turnsAtRest = true, .heels = false};
}
inline float HoverSurface(const Hover& h, float floor) { return floor + h.height + kHoverCushion; }

// Game units: the floor ahead is picked from this far over the cruising height, and water is looked for down to this
// far under where the car should ride (a car sunk below its height still finds the surface over it).
inline constexpr float kHoverProbeOver = 100.0F;
inline float HoverLowestWater(const Hover& h, float bottom) { return bottom - h.height - kHoverProbeOver; }

// Where a hover car feels for its floor (chassis x and y, game units): under its middle and the corners of its box, so
// a gap under its middle (the Vault 111 lift shaft, a culvert) is spanned from the rims under its corners, and a lip
// under a corner lifts it over instead of wedging against its side.
inline std::array<Vec3, 5> HoverSamples(const Hover& h)
{
    return {Vec3{}, Vec3{-h.halfBeam, -h.halfLength, 0}, Vec3{h.halfBeam, -h.halfLength, 0}, Vec3{-h.halfBeam, h.halfLength, 0},
        Vec3{h.halfBeam, h.halfLength, 0}};
}

// A surface at `z` holds up a hover car whose bottom is at `bottom` unless it is more than `height` over that bottom: a
// wall, a ceiling or a lintel (no step to climb), which the pick goes on under.
inline bool HoverHolds(const Hover& h, float bottom, float z) { return z <= bottom + h.height; }

// The floor a hover car rides over, a plane: its height under the middle (game units) and its rise per unit ahead and
// to the right along the car's level heading.
struct HoverGround {
    float z = 0, ahead = 0, right = 0;
};

// What is picked under a hover car's samples (HoverSamples: the ground HoverSupport holds) and the water under its middle.
struct HoverPicks {
    std::optional<float> water;
    std::array<std::optional<float>, 5> ground;
};

// The steepest the floor tilts a hover car (tan 25 degrees): a ledge under one side is ridden over at that.
inline constexpr float kHoverMaxTilt = 0.466F;

// The floor a hover car whose bottom is at `bottom` rides over, from what is picked where it is (`under`) and
// kHoverLookAhead ahead (`ahead`, its water left out where it does not hold the car: HoverHolds). Each sample's floor is
// the higher of the two and the water, so a lake is level. The tilt is the corners' (at most kHoverMaxTilt; level with a
// corner over nothing in reach), so it pitches up a hill and rolls across a slope; the height is the lowest plane of that
// tilt on or over every sample, so a hole under its middle is spanned from the rims and a lip under a corner lifts that
// side. None with nothing picked.
inline std::optional<HoverGround> HoverPlane(const Hover& h, float bottom, const HoverPicks& under, const HoverPicks& ahead)
{
    const auto higher = [](std::optional<float> a, std::optional<float> b) { return a && b ? std::optional(std::max(*a, *b)) : a ? a : b; };
    const auto water = higher(under.water, ahead.water && HoverHolds(h, bottom, *ahead.water) ? ahead.water : std::nullopt);
    const auto samples = HoverSamples(h);
    std::array<std::optional<float>, 5> floor;
    for (std::size_t i = 0; i < floor.size(); ++i) floor[i] = higher(higher(under.ground[i], ahead.ground[i]), water);
    HoverGround g;
    if (std::all_of(floor.begin() + 1, floor.end(), [](std::optional<float> z) { return z.has_value(); })) {
        g.ahead = std::clamp((*floor[3] + *floor[4] - *floor[1] - *floor[2]) / (4.0F * h.halfLength), -kHoverMaxTilt, kHoverMaxTilt);
        g.right = std::clamp((*floor[2] + *floor[4] - *floor[1] - *floor[3]) / (4.0F * h.halfBeam), -kHoverMaxTilt, kHoverMaxTilt);
    }
    std::optional<float> z;
    for (std::size_t i = 0; i < floor.size(); ++i)
        if (floor[i]) z = higher(z, *floor[i] - g.ahead * samples[i].y - g.right * samples[i].x);
    if (!z) return std::nullopt;
    g.z = *z;
    return g;
}

// A parked boat over water deep enough floats level with its keel at the draft; one in the shallows or on land stays
// where it is. `ground` is the height of the bottom under it, none past the picks' reach.
inline std::optional<float> FloatingZ(const Boat& b, std::optional<float> water, std::optional<float> ground)
{
    if (!water || (ground && *ground > *water - b.draft)) return std::nullopt;
    return *water - b.draft;
}

// Game units under the keel a boat put back on open water has to spare.
inline constexpr float kKeelClearance = 20.0F;

// The unstuck key on a boat: the nearest of DryLandOffsets where the whole footprint is over water at least its draft
// and kKeelClearance deep, with nothing over it below its top (a pier); there the keel goes at the draft, level.
// `ground` as ChooseUnstuck's, `water` the surface's height over the origin; the result is the origin's move.
template <class Ground>
std::optional<Vec3> ChooseOpenWater(const Box& box, const Boat& b, Ground&& ground, float water)
{
    const auto deep = [&](Vec3 offset, Vec3 at) {
        const auto bottom = ground(offset.x + at.x, offset.y + at.y, water + box.max.z + kUnstuckHeadroom);
        return !bottom || *bottom <= water - b.draft - kKeelClearance;
    };
    for (const auto offset : DryLandOffsets())
        if (std::ranges::all_of(FootprintSamples(box), [&](Vec3 at) { return deep(offset, at); })) return Vec3{offset.x, offset.y, water - b.draft};
    return std::nullopt;
}

// A lone boat terminal's place for a new boat (Vehicles.cpp BuildAtBay): the nearest of `offsets` (x and y round the
// terminal, its heading's frame, nearest first) where `water(x, y)` finds a surface (its height over the terminal's
// origin) as deep under the whole footprint as ChooseOpenWater asks and `clear` finds nothing in the boat's box with
// its keel at the draft. `ground` as ChooseOpenWater's; the result is the origin's place. None: no water near enough.
template <class Water, class Ground, class Clear>
std::optional<Vec3> ChooseWaterNear(const Box& box, const Boat& b, Water&& water, Ground&& ground, Clear&& clear, const std::vector<Vec3>& offsets)
{
    for (const auto offset : offsets) {
        const auto surface = water(offset.x, offset.y);
        if (!surface) continue;
        const auto deep = [&](Vec3 at) {
            const auto bottom = ground(offset.x + at.x, offset.y + at.y, *surface + box.max.z + kUnstuckHeadroom);
            return !bottom || *bottom <= *surface - b.draft - kKeelClearance;
        };
        const Vec3 place{offset.x, offset.y, *surface - b.draft};
        if (std::ranges::all_of(FootprintSamples(box), deep) && clear(place)) return place;
    }
    return std::nullopt;
}

// Getting out of a boat afloat: onto the nearest dock or shore within kExitReach (ChooseDryLand for a standing rider),
// else into the water beside the hull at the seat, on the right, kSwimDepth under the surface. Chassis x and y turned
// to the heading, `water` the surface's height over the origin.
inline constexpr float kExitReach = 1000.0F, kSwimDepth = 60.0F;
inline Vec3 WaterSide(const Box& box, Vec3 seat, float water) { return {box.max.x + kRingGaps[0], seat.y, water - kSwimDepth}; }
}
