#pragma once

#include "PlaneRules.h"

// Flying a rotorcraft (a catalog vehicle with `rotor`: the vertibirds). It sits and lands on the Havok vehicle's
// wheels. Once its rotors are spun up and it lifts off, this model sets the chassis velocity every frame:
// - speed along the heading, and the sideslip a turn leaves it with, which dies out;
// - a held climb rate: the rotors cancel the gravity the physics step adds, so with no key it hovers;
// - the yaw rate;
// - the attitude it is drawn with: nose down while it speeds up (and with the speed: `cruiseLean`), banked into turns.
// Havok units. The defaults are those the NPC vertibird flew at, in m/s.
namespace vehicles::rotor {

// cruise and boost: m/s along the heading (W, and W with Shift); accel, brake, coast: m/s^2; climb and sink: m/s,
// reached at `vertical` m/s^2; yawRate rad/s, reached at yawAccel rad/s^2.
using Tuning = RotorFlight;

// S held backs it off at this share of the cruise speed (once it has braked to a hover).
inline constexpr float kReverseShare = 0.25F;
// The attitude: nose down by up to kMaxPitch at full acceleration, banked as a coordinated turn up to kMaxBank,
// reached at kAttitudeGain per radian of error and at most kAttitudeRate rad/s.
inline constexpr float kMaxPitch = 15.0F * kDegToRad, kMaxBank = 25.0F * kDegToRad;
inline constexpr float kAttitudeGain = 2.5F, kAttitudeRate = 1.0F;
// 1/s: how fast its pitch and roll rates come to what is asked, and its way round onto its heading after a turn.
inline constexpr float kAttitudeResponse = 5.0F, kSwing = 1.0F;
// m/s^2 at the edge of the world, whatever the airframe's own brake.
inline constexpr float kHardBrake = 12.9F;
// Near the ground the attitude eases out: none on the ground, all of it from this many metres up. Dipped low, the nose
// goes into the ground and W from a low hover spins it in place. Linear, it keeps a point up to 11 m ahead
// (sin(15 deg x h / 3) x 11 < h) clear of the ground.
inline constexpr float kFullAttitudeHeight = 3.0F;
// Seconds the rotors take to spin up; no lift until they have.
inline constexpr float kSpoolSeconds = 2.0F;
// Where the rotors' spool heads: up with a live engine; out of fuel in the air they windmill on (and it comes down as
// with Ctrl, still steered: Unpowered), and only on the ground do they run down.
inline float SpoolTarget(bool powered, bool grounded) { return powered || !grounded ? 1.0F : 0.0F; }
// Coming down, the sink eases to this many m/s per metre over the ground (and never under kTouchdownSink), so it
// settles onto its wheels instead of landing at the full sink rate.
inline constexpr float kSinkPerMetre = 1.0F, kTouchdownSink = 1.0F;

struct Controls {
    float forward = 0;  // -1 back .. 1 ahead
    float turn = 0;     // -1 left .. 1 right
    float climb = 0;    // -1 down .. 1 up
    bool boost = false;
    bool land = false;  // the land key's landing, under way (Fly)
    bool hold = false;  // brakes down to the speed asked for instead of coasting
};

// The land key (L / A) lands where it is: it brakes to a hover, W and S left out, and once slower than kLandHoverSpeed
// (m/s) along the heading comes straight down as Ctrl takes it, the sink easing to kTouchdownSink at the ground: far
// under the landing shake's 4 m/s, and a fall is no crash (only speed lost across the ground is).
inline constexpr float kLandHoverSpeed = 2.0F;
// The gear (`rotor.gear`, folded as a plane's: GearTravel): up once over kGearUpHeight (m over the ground) and moving
// faster than kGearUpSpeed (m/s); down again under kGearDownHeight, while landing and on the ground.
inline constexpr float kGearUpHeight = 6.0F, kGearDownHeight = 4.0F, kGearUpSpeed = 2.0F;
inline bool GearDown(bool down, bool grounded, bool landing, float height, float speed)
{
    if (grounded || landing || height < kGearDownHeight) return true;
    return down && !(height > kGearUpHeight && speed > kGearUpSpeed);
}

// W / S (left stick) fly ahead and back, A / D turn, Space / Ctrl (Y / LB) climb and descend, Shift (RB) boosts.
inline Controls ControlsOf(const AnalogInput& input, bool climb, bool descend, bool boost)
{
    return {-input.positionY, input.positionX, float(climb) - float(descend), boost};
}

// Out of fuel: it descends whatever the keys say.
inline Controls Unpowered(Controls c)
{
    c.climb = -1.0F;
    return c;
}

// The climb rate asked for at `height` metres over the ground under it: descending eases off near the ground.
inline float ClimbTarget(const Controls& c, const Tuning& t, float height)
{
    if (c.climb >= 0) return c.climb * t.climb;
    return c.climb * std::min(t.sink, std::max(kTouchdownSink, height * kSinkPerMetre));
}

// Whether it flies (the model sets its velocity) rather than standing on its wheels: spun up, and off the ground or
// lifting off it.
inline bool Flying(float spool, bool grounded, const Controls& c) { return spool >= 1.0F && (!grounded || c.climb > 0); }

// A rocket ship (a rotorcraft that is a boat: RocketShip) comes down only onto water. Over land, while its rockets have
// fuel, its floor is kLandHold metres over the ground; dry, it sets down on its hidden legs. Its keel within
// kAfloatClearance of the water, or under it, it floats.
inline constexpr float kLandHold = 15.0F, kAfloatClearance = 0.3F;
struct Floor {
    float height = 0;  // metres from the keel (the origin) down to it
    bool water = false;
};
// `overGround` and `overWater` are metres from the keel down to each; water under the ground (a cave's pool) is not
// landed on.
inline Floor RocketFloor(float overGround, std::optional<float> overWater, bool powered)
{
    if (overWater && *overWater <= overGround) return {*overWater, true};
    return {overGround - (powered ? kLandHold : 0.0F), false};
}
inline bool Afloat(const Floor& f) { return f.water && f.height < kAfloatClearance; }
// The climb asked (-1..1) with the floor under it: over land never under it, and back up to it as the sink eases down.
inline float HeldClimb(float climb, const Floor& f, const Tuning& t, float perMetre = kSinkPerMetre)
{
    if (f.water || f.height >= 0) return climb;
    return std::max(climb, std::min(1.0F, -f.height * perMetre / t.climb));
}
// A flying car's floor (FlyingCar) is the cushion it drives on, `hover` metres over the ground or the water: it never
// sinks under it (kCarHold m/s up per metre under: its belly is only `hover` from a slope it flies at), and coming down
// onto it is back to driving. Taking off, it climbs kCarTakeoff over it by itself.
inline constexpr float kCarTakeoff = 3.0F, kCarTouch = 0.1F, kCarHold = 10.0F;
inline Floor CarFloor(float overGround, std::optional<float> overWater, float hover)
{
    return {std::min(overGround, overWater.value_or(overGround)) - hover, false};
}
inline bool CarDown(const Floor& f, const Controls& c, float along)
{
    return f.height <= kCarTouch && (c.land ? std::abs(along) <= kLandHoverSpeed : c.climb < 0);
}
// The rockets: cold afloat or on the legs until Space asks it up with fuel, lit whenever it is off them (dry, they still
// let it down slowly: Unpowered).
inline float RocketSpool(bool powered, bool grounded, bool climbAsked) { return !grounded || (powered && climbAsked) ? 1.0F : 0.0F; }

// A rocket ship comes down only onto water; any other rotorcraft anywhere.
inline bool MayLand(bool rocketShip, bool overWater) { return !rocketShip || overWater; }

// The gravity Fly cancels: the world's (9.8 if it reads oddly), and for a rocket ship only the share FO4's water leaves
// its body (GravityFactor), or it is thrown up as it leaves the water.
inline float CancelledGravity(float world, float share, bool rocketShip)
{
    const float g = world > 1.0F && world < 30.0F ? world : 9.8F;
    return rocketShip ? g * share : g;
}

// The heading on the ground plane (the nose's direction with its pitch taken off).
inline Vec3 FlatForward(const Basis& chassis)
{
    const Vec3 forward = Unit({chassis.c1.x, chassis.c1.y, 0.0F});
    return forward.Length() < 0.5F ? kForward : forward;
}

// A hover is never quite still: the airframe rocks on the rotors' wash, up to kRockBank
// and kRockPitch, on sines whose periods share no beat, so it never repeats. Full in a hover clear of the ground, gone
// by kRockFadeSpeed (m/s) across the ground. `clock` is seconds flown.
inline constexpr float kRockBank = 1.5F * kDegToRad, kRockPitch = 1.0F * kDegToRad, kRockFadeSpeed = 8.0F;
struct Rock {
    float pitch = 0, bank = 0;
};
inline Rock HoverRock(float clock, float speed)
{
    const float share = std::clamp(1.0F - speed / kRockFadeSpeed, 0.0F, 1.0F);
    return {share * kRockPitch * (0.6F * std::sin(clock * 1.13F) + 0.4F * std::sin(clock * 2.71F + 1.3F)),
        share * kRockBank * (0.6F * std::sin(clock * 0.83F + 0.7F) + 0.4F * std::sin(clock * 1.97F + 2.1F))};
}

// One frame: `spool` is the rotors' 0..1, `grounded` that a wheel touches, `height` the metres over the ground under
// it, `gravity` the world's (m/s^2, which the physics step adds itself), `maxAhead` the most it may fly ahead or drift
// (m/s: the edge of the world, EdgeSpeed). Standing on its wheels it is left to Havok.
inline plane::Motion Fly(const Basis& chassis, plane::Motion m, const Controls& c, float spool, bool grounded, float height, float gravity, float dt,
    const Tuning& t = {}, float maxAhead = 1e9F, float clock = 0.0F)
{
    if (!Flying(spool, grounded, c)) return m;
    const Vec3 forward = FlatForward(chassis);
    const Vec3 right{forward.y, -forward.x, 0.0F};
    const float along = Dot(m.velocity, forward), across = Dot(m.velocity, right);
    const float target = c.land ? 0.0F : std::min(c.forward >= 0 ? c.forward * (c.boost ? t.boost : t.cruise) : c.forward * kReverseShare * t.cruise, maxAhead);
    const bool atEdge = std::hypot(along, across) > maxAhead, stopping = c.land || c.forward < 0;
    const float brake = atEdge ? kHardBrake : t.brake;
    // With no key it coasts; W against backing off, S, landing and the edge brake.
    const float rate = atEdge || stopping || (c.forward > 0 && along < 0) ? brake : target > along && c.forward > 0 ? t.accel : c.hold ? t.brake : t.coast;
    const float pushedTo = Approach(along, target, rate * dt);
    float nextAlong = pushedTo, nextAcross = Approach(across, 0.0F, brake * dt);
    if (!atEdge && !stopping) {
        nextAcross = across * std::exp(-kSwing * dt);
        if (along > 0) nextAlong = std::sqrt(pushedTo * pushedTo + across * across - nextAcross * nextAcross);
    }
    // Landing: level (or down with Ctrl) until slowed to a hover, then down.
    const float asked = c.land ? (std::abs(along) > kLandHoverSpeed ? std::min(c.climb, 0.0F) : -1.0F) : c.climb;
    const float climb = Approach(m.velocity.z, ClimbTarget({.climb = asked}, t, height), t.vertical * dt);
    const Vec3 v = forward * nextAlong + right * nextAcross + kUp * (climb + gravity * dt);

    // Turning right is clockwise from above: a negative rate about up. The yaw eases from the measured one, never from
    // beyond the turn rate, and is measured along the body's up. Read off the world's up, a tilted airframe's pitch and
    // roll come back as a turn whose bank asks for more roll, and it spins up by itself.
    const float measured = chassis.c2.z > 0.5F ? Dot(m.spin, chassis.c2) / chassis.c2.z : Dot(m.spin, kUp);
    const float yaw = Approach(std::clamp(measured, -t.yawRate, t.yawRate), -c.turn * t.yawRate, t.yawAccel * dt);
    // Coasting does not lift the nose; braking does.
    const float pushed = dt > 0 && (pushedTo > along || stopping || atEdge || c.hold) ? (pushedTo - along) / dt : 0.0F;
    const float clear = std::clamp(height / kFullAttitudeHeight, 0.0F, 1.0F);
    const Rock rock = HoverRock(clock, std::hypot(along, across));
    const float pitchTarget = -clear * std::clamp(kMaxPitch * std::clamp(pushed / t.accel, -1.0F, 1.0F) + t.cruiseLean * along / t.cruise, -kMaxPitch, kMaxPitch) + clear * rock.pitch;
    const float bankTarget = clear * std::clamp(std::atan(-nextAlong * yaw / gravity), -kMaxBank, kMaxBank) + clear * rock.bank;
    const float pitchRate = std::clamp(kAttitudeGain * (pitchTarget - plane::PitchOf(chassis)), -kAttitudeRate, kAttitudeRate);
    const float rollRate = std::clamp(kAttitudeGain * (bankTarget - plane::BankOf(chassis)), -kAttitudeRate, kAttitudeRate);
    // The rates it has, never beyond the fastest it asks for: a hit must not spin it on.
    const Vec3 tilting = m.spin - kUp * measured;
    const float lag = std::exp(-kAttitudeResponse * dt);
    const auto eased = [&](float rate, Vec3 axis) { return rate + (std::clamp(Dot(tilting, axis), -kAttitudeRate, kAttitudeRate) - rate) * lag; };
    return {v, chassis.c0 * eased(pitchRate, chassis.c0) + chassis.c1 * eased(rollRate, chassis.c1) + kUp * yaw};
}

// The edge of the world: the engine re-cells a reference from its x and y (Actor::CheckForCellChange ->
// TESObjectREFR::MoveRefToNewSpace), and where its worldspace has no cell it puts it in none; a cell-less player crashes
// PlayerCharacter::Update (AE +4D9517). So it flies no further than the first point
// ahead, out to `reach` (game units), where the front of a kEdgeRadius circle round it (the footprint, the riders) would
// have no cell (`hasCell`); kNoEdge = none in reach. It looks LookAhead ahead of its speed (game units/s).
// shortcut: three points across the front every kEdgeStep; a sliver of a missing cell's corner between them is missed.
inline constexpr float kEdgeRadius = 900.0F, kEdgeStep = 256.0F, kNoEdge = 1e9F;
inline constexpr float kLookAheadSeconds = 1.5F, kMinLookAhead = 600.0F;
inline float LookAhead(float speed) { return std::max(kMinLookAhead, speed * kLookAheadSeconds); }
template <class HasCell>
float EdgeDistance(Vec3 origin, Vec3 forward, float reach, HasCell&& hasCell)
{
    const Vec3 side{forward.y, -forward.x, 0.0F};
    for (float d = 0.0F; d <= reach; d += kEdgeStep) {
        const Vec3 front = origin + forward * (d + kEdgeRadius);
        if (!hasCell(front) || !hasCell(front + side * kEdgeRadius) || !hasCell(front - side * kEdgeRadius)) return std::max(d - kEdgeStep, 0.0F);
    }
    return kNoEdge;
}
// The speed (game units/s) it can still brake from within `distance` at kEdgeBrake: two thirds of the default brake
// (903), since the measured distance drops in kEdgeStep jumps and the cap acts a frame late. At the full brake a frame
// more crossed the edge.
inline constexpr float kEdgeBrake = 600.0F;
inline float EdgeSpeed(float distance) { return std::sqrt(2.0F * kEdgeBrake * std::max(distance, 0.0F)); }

// How far the nacelles have gone from their hover pose to their cruise pose (0..1): with the speed along the heading,
// all the way at cruise.
inline float NacelleTilt(float along, const Tuning& t) { return std::clamp(along / t.cruise, 0.0F, 1.0F); }
}
