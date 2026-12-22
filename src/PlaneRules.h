#pragma once

#include "RiderRules.h"

// Flying an aircraft (a catalog vehicle with `plane`): it taxis on the Havok vehicle like a car, and this
// model adds thrust, drag, lift and the pilot's attitude to the chassis velocity every frame, on the ground and in the
// air. Pure math in Havok units (metres, seconds, radians); Vehicles.cpp (Fly) writes the result to the chassis body.
namespace vehicles::plane {

// m/s: from the stall speed up the wings carry the whole weight; the top speed is level flight at full throttle.
inline constexpr float kStallSpeed = 25.0F, kTopSpeed = 55.0F;
// m/s^2 at full throttle; quadratic drag sets the top speed. S in the air opens the air brake (that much drag).
inline constexpr float kThrust = 8.0F, kDrag = kThrust / (kTopSpeed * kTopSpeed), kAirBrake = 3.0F;
// Seconds the engine takes from idle to full throttle and back.
inline constexpr float kSpoolSeconds = 1.5F;
// Seconds the flames take to follow the throttle asked for: about at once, ahead of the engine's spool.
inline constexpr float kFlameSeconds = 0.1F;
// rad/s: the default airframe's pitch and roll rates (Nimbleness scales kResponse and kAim by the pitch rate).
inline constexpr float kPitchRate = 0.8F, kRollRate = 1.5F;
// 1/s: how fast the rates come to what is asked, and how fast the tail swings the nose to the angle asked.
inline constexpr float kResponse = 4.0F, kAim = 3.0F;
// The wing's most lift at the catalog's stall speed, in g: a margin to pull with down to it.
inline constexpr float kLiftMargin = 1.5F;
// Past this angle to the air the wing stalls: lift falls off by kLiftFall a further such angle, to kStalledLift of its
// most. The pilot's pull stops at kMostPull of it.
inline constexpr float kStallAngle = 15.0F * kDegToRad, kLiftFall = 0.5F, kStalledLift = 0.6F, kMostPull = 1.1F;
// The rudder's yaw off the path, the body's side force against a slip (shares of the lift a radian at the stall speed's
// 1 g) and the roll the rudder brings (rad/s).
inline constexpr float kRudderAngle = 12.0F * kDegToRad, kSideForce = 1.2F, kRudderRoll = 0.12F;
// Drag at the stall speed, in g: of lift beyond 1 g, of a stalled wing and of a slip (a radian squared).
inline constexpr float kInducedDrag = 0.12F, kStallDrag = 0.15F, kSlipDrag = 1.0F;
// Let go, it levels its wings (1/s of the bank) and its path (1/s of the climb angle, at most kLevelG).
inline constexpr float kTrim = 0.25F, kLevelRate = 0.3F, kLevelG = 1.0F;
// rad/s: the most spin carried on from a hit.
inline constexpr float kMostSpin = 3.0F;
// A plane parked (game units, its origin over the ground) at least kAloft up was put there: it stays, and starts flying at
// kAirStartShare of its stall speed once it has been driven kAirStartSeconds with no wheel down.
inline constexpr float kAloft = 300.0F, kAirStartShare = 1.6F, kAirStartSeconds = 0.1F;

// On the runway Space lifts the nose from this share of the stall speed.
inline constexpr float kRotateShare = 0.8F;
inline constexpr float kTaxiSpeed = 4.5F, kTaxiAccel = 2.5F, kTaxiCoast = 1.6F, kTaxiBrake = 4.0F;
inline constexpr float kTaxiYaw = 0.8F;

// One airframe's handling (catalog `plane.flight`); its defaults are the constants above.
using Tuning = PlaneFlight;
static_assert(Tuning{}.stallSpeed == kStallSpeed && Tuning{}.topSpeed == kTopSpeed && Tuning{}.thrust == kThrust);
static_assert(Tuning{}.rollRate == kRollRate && Tuning{}.pitchRate == kPitchRate);

// How readily an airframe answers against the default one: a heavy one's slow pitch rate makes it wallow.
inline float Nimbleness(const Tuning& t) { return std::clamp(t.pitchRate / kPitchRate, 0.4F, 1.5F); }

// The gear (heights are the chassis origin's, the bottom of the drawn wheels, over the ground under it; m and m/s):
// up once off the ground and above kGearUpHeight or faster than kGearUpSpeed, never below kGearMinHeight; down again
// when both below kGearDownHeight and slower than kGearDownSpeed. The gap between the two limits keeps it from cycling.
inline constexpr float kGearUpHeight = 15.0F, kGearDownHeight = 10.0F, kGearMinHeight = 3.0F;
inline constexpr float kGearUpSpeed = 40.0F, kGearDownSpeed = 34.0F;

// With the gear up the wheel rays go on L_NONCOLLIDABLE (Fallout4.esm COLL 088770, layer 15), which meets only
// unidentified bodies, invisible walls and pick layers: the wheels no longer carry the plane, its body does.
inline constexpr std::uint32_t kGearUpRayLayer = 15;
inline std::uint32_t GearUpWheelFilter(std::uint32_t chassisFilter) { return (chassisFilter & ~0x7Fu) | kGearUpRayLayer; }

struct Controls {
    float throttle = 0;  // asked for, 0..1
    float pitch = 0;     // -1 nose down .. 1 nose up
    float turn = 0;      // -1 left .. 1 right
    float brake = 0;
    float rudder = 0;    // -1 left .. 1 right
};

// W / left stick up open the throttle, S brakes (the wheel brakes on the ground, the air brake in the air), A / D and
// the stick's X steer on the ground and roll in the air, Space / Ctrl (Y / LB) put the nose up / down, Z / C (D-pad left
// and right) work the rudder.
inline Controls ControlsOf(const AnalogInput& input, bool climb, bool descend, float rudder = 0, float stickPitch = 0)
{
    const float pitch = std::clamp(float(climb) - float(descend) + stickPitch, -1.0F, 1.0F);
    return {std::max(-input.positionY, 0.0F), pitch, input.positionX, std::max(input.positionY, 0.0F), rudder};
}

// With the triggers layout's pedals (RT, LT the throttle and brake) the left stick's up and down is free, so it is the
// nose, as a flight stick's: pulled back (down) the nose goes up, pushed forward it goes down, as far as it is pushed,
// past the stick's dead zone. Y and LB (Space and Ctrl) still put it up and down. In the standard layout the stick's
// up and down is the throttle and does nothing here.
inline float StickPitch(const DriveKeys& keys)
{
    return keys.pedals && std::abs(keys.stickY) > kStickDeadZone ? std::clamp(-keys.stickY, -1.0F, 1.0F) : 0.0F;
}

// A deliberate pull with power starts the takeoff run. Leave the fast part of a landing or takeoff to the wheels.
inline bool Taxiing(const Controls& c, float speed, const Tuning& t)
{
    return speed < 0.5F * t.stallSpeed && !(c.throttle > 0 && c.pitch >= 0.5F);
}

inline float ThrottleAsked(float throttle, const Controls& c, bool grounded, bool powered, float speed, const Tuning& t)
{
    if (!powered) return 0.0F;
    if (!grounded) return c.brake ? 0.0F : std::max(throttle, c.throttle);
    return Taxiing(c, speed, t) ? c.throttle * std::min(1.0F, kTaxiAccel / t.thrust) : c.throttle;
}

// The vehicle bindings plus descend: Ctrl / LB (the survey pulse in a car) put a plane's nose down and take a
// rotorcraft down. L lands a rotorcraft (the gamepad: ExitTapped). A plane's rudder is Z / C and the D-pad's left and right.
inline Control MapPlaneButton(Device device, std::uint32_t code, bool rudder = false)
{
    if (rudder) {
        if ((device == Device::kKeyboard && code == codes::kZ) || (device == Device::kGamepad && code == codes::kDpadLeft)) return Control::kRudderLeft;
        if ((device == Device::kKeyboard && code == codes::kC) || (device == Device::kGamepad && code == codes::kDpadRight)) return Control::kRudderRight;
    }
    const bool descend = (device == Device::kKeyboard && code == codes::kLControl) || (device == Device::kGamepad && code == codes::kLShoulder);
    return descend ? Control::kDescend : MapButton(device, code);
}

// World velocity (m/s) and angular velocity (rad/s) of the chassis.
struct Motion {
    Vec3 velocity, spin;
};

// A plane can't brake to a hover at a missing cell. Turn the path and the nose together
// through half a circle, starting at least one turn radius before the edge.
inline constexpr float kEdgeTurnRate = 2.0F;
inline bool LeavingFlightGrid(Vec3 from, Vec3 to)
{
    // At cell 64 the player starts losing altitude relative to the plane even when cellMap
    // still has cells. Allow a flight that started outside to come back in.
    constexpr float edge = 64 * kExteriorCellUnits;
    return (std::abs(from.x) < edge && std::abs(to.x) >= edge) || (std::abs(from.y) < edge && std::abs(to.y) >= edge);
}

inline void TurnBack(Motion& next, float& remaining, float dt)
{
    if (remaining <= 0 || dt <= 0) return;
    const float turn = std::min(remaining, kEdgeTurnRate * dt);
    next.velocity = RotateZ(turn).Apply(next.velocity);
    remaining -= turn;
    next.spin = {0, 0, remaining > 0 ? kEdgeTurnRate : 0.0F};
}

// What is left of each wing (1 whole, 0 shot off; VatsBridge.h WingsOf): the lift falls with it, and the whole wing rolls
// the plane over the lost one at kWingLossRoll (rad/s), harder than the trim levels it.
inline constexpr float kWingLossRoll = 0.6F;
struct Wings {
    float left = 1, right = 1;
};

// The share of the weight the wings carry at `along` m/s along the nose.
inline float WingShare(float along, float stall = kStallSpeed)
{
    const float share = std::clamp(along / stall, 0.0F, 1.0F);
    return share * share;
}

// Bank (right wing down positive) and pitch (nose up positive) of a chassis basis.
inline float BankOf(const Basis& chassis) { return std::atan2(-chassis.c0.z, chassis.c2.z); }
inline float PitchOf(const Basis& chassis) { return std::asin(std::clamp(chassis.c1.z, -1.0F, 1.0F)); }

// The wing's lift, as a share of its most, at `angle` to the air in stall angles: in proportion up to 1, falling off past it.
inline float WingLift(float angle)
{
    const float over = std::abs(angle) - 1.0F;
    return over <= 0 ? angle : std::copysign(std::max(kStalledLift, 1.0F - kLiftFall * over), angle);
}

// A long wheelbase makes a tight turn hard at taxi speed. Ease the yaw assist out as the wheels pick up speed.
inline Motion Taxi(const Basis& chassis, Motion m, const Controls& c, float throttle, float gravity, float dt, const Tuning& t)
{
    const Vec3 forward = chassis.c1, right = chassis.c0;
    const float speed = m.velocity.Length(), along = Dot(m.velocity, forward);
    float push = t.thrust * throttle * dt;
    if (Taxiing(c, speed, t)) {
        const float limit = std::min(kTaxiSpeed, 0.25F * t.stallSpeed);
        push = std::clamp(c.throttle * limit - along, -std::lerp(kTaxiCoast, kTaxiBrake, c.brake) * dt, push);
        const float yaw = -c.turn * kTaxiYaw * std::clamp(along / limit, -1.0F, 1.0F);
        const float assist = std::clamp(2.0F - speed / limit, 0.0F, 1.0F);
        m.spin.z += (yaw - m.spin.z) * assist * (1.0F - std::exp(-8.0F * dt));
    }
    Vec3 v = m.velocity + forward * push;
    v = v - v * std::min(1.0F, t.Drag() * v.Length() * dt);
    if (speed > 1e-3F) {
        const Vec3 path = m.velocity * (1.0F / speed);
        v = v + (kUp - path * path.z) * (gravity * WingShare(along, t.stallSpeed) * dt);
    }
    if (c.pitch > 0 && along > kRotateShare * t.stallSpeed) m.spin = m.spin + right * (t.pitchRate - Dot(m.spin, right));
    return {v, m.spin};
}

// One frame: `throttle` is the engine's (spooled) 0..1, `grounded` that a wheel touches, `gravity` the world's (m/s^2,
// which the physics step adds itself).
// The wing lifts square to the air and to its own span, by its angle to the air and the speed along the nose squared.
// So a bank turns the path, and a climb, a hard turn or a stall cost speed. The trim carries the weight at a zero
// angle, the load of a turn up to 60 degrees of bank included, and holds it level inverted; the keys pull the nose
// off the path from there, no further than the pitch rate turns the path.
// The nose follows the path (the tail), so a stalled plane's drops by itself. Nothing limits the pitch or the bank.
inline Motion Fly(const Basis& chassis, Motion m, const Controls& c, float throttle, bool grounded, float gravity, float dt, const Tuning& t = {}, Wings wings = {})
{
    if (grounded) return Taxi(chassis, m, c, throttle, gravity, dt, t);
    const Vec3 forward = chassis.c1, right = chassis.c0, up = chassis.c2;
    const float speed = m.velocity.Length();
    if (speed < 1e-3F) return {m.velocity + forward * (t.thrust * throttle * dt), m.spin};
    const Vec3 path = m.velocity * (1.0F / speed);
    const float along = Dot(m.velocity, forward);
    // Lift at its most, in g, and the angles the air meets the wing and the side at.
    const float most = kLiftMargin * std::max(along, 0.0F) * std::max(along, 0.0F) / (t.stallSpeed * t.stallSpeed), some = std::max(most, 0.1F);
    const float attack = std::atan2(-Dot(m.velocity, up), along), slip = std::asin(std::clamp(Dot(path, right), -1.0F, 1.0F));
    const Vec3 square = Cross(right, path);
    const Vec3 lifting = square.Length() > 1e-3F ? Unit(square) : up;

    // The load (g) that keeps the path straight up and down at this bank.
    const float level = std::hypot(path.x, path.y);
    const float upright = level > 1e-3F ? std::clamp(lifting.z / level, -1.0F, 1.0F) : 0.0F;
    float load = level * (upright >= 0.5F ? 1.0F / upright : 1.0F + 2.0F * upright);
    if (c.pitch == 0 && upright > 0) load -= std::clamp(kLevelRate * speed / gravity * std::asin(std::clamp(path.z, -1.0F, 1.0F)), -kLevelG, kLevelG) * upright;
    const float trim = std::clamp(load / some, -1.0F, 1.0F);
    // Pushing the nose down pulls half as hard as pulling it up.
    const float room = std::max(kMostPull - std::copysign(trim, c.pitch * trim), 0.1F) * (c.pitch < 0 ? 0.5F : 1.0F);
    const float pull = c.pitch * std::min(room, t.pitchRate * speed / (gravity * some));
    // With the elevator released, cancel residual incidence as the nose settles. A slow taildragger
    // otherwise keeps pulling up harder as speed builds. Fade the correction out near a stall.
    const float incidence = attack / kStallAngle;
    const float authority = std::clamp((along / t.stallSpeed - 1.0F) * 4.0F, 0.0F, 1.0F);
    const float trimOut = c.pitch == 0 && upright > 0.5F ? authority * std::clamp(2.0F - 2.0F * std::abs(incidence), 0.0F, 1.0F) : 0.0F;
    const float angle = trim + incidence * (1.0F - trimOut);
    const float lift = most * WingLift(angle) * (wings.left + wings.right) * 0.5F;

    Vec3 push = forward * (t.thrust * throttle) + lifting * (gravity * lift) - right * (gravity * most * kSideForce * slip);
    const float drag = t.Drag() * (c.brake ? kAirBrake : 1.0F) * speed * speed + gravity * (kInducedDrag * std::max(lift * lift - 1.0F, 0.0F) / some +
        most * (kStallDrag * std::clamp(std::abs(angle) - 1.0F, 0.0F, 1.0F) + kSlipDrag * slip * slip));
    const Vec3 v = m.velocity + push * dt - path * std::min(drag * dt, speed);

    // How the path turns, which the nose turns with.
    push = push - kUp * gravity;
    const Vec3 turning = Cross(path, push) * (1.0F / std::max(speed, 0.5F * t.stallSpeed));
    const float nimble = Nimbleness(t), soft = std::clamp(along / t.stallSpeed, 0.25F, 1.0F);
    const auto aim = [&](float off) { return std::clamp(kAim * nimble * off, -t.pitchRate, t.pitchRate) * soft; };
    const float pitchRate = Dot(turning, right) + aim(pull * kStallAngle - attack);
    const float yawRate = Dot(turning, up) - aim(slip + c.rudder * kRudderAngle);
    const bool letGo = c.turn == 0 && c.pitch == 0;
    const float rollRate = (c.turn * t.rollRate + c.rudder * kRudderRoll) * soft - (letGo ? kTrim * BankOf(chassis) * level : 0.0F) +
        (wings.left - wings.right) * kWingLossRoll * soft;
    const float lag = std::exp(-kResponse * nimble * dt);
    const auto eased = [&](float rate, Vec3 axis) { return axis * (rate + (std::clamp(Dot(m.spin, axis), -kMostSpin, kMostSpin) - rate) * lag); };
    return {v, eased(pitchRate, right) + eased(rollRate, forward) + eased(yawRate, up)};
}

// The heading the rider and the chase view take: the nose's, which a loop flips end for end at the top, followed
// smoothly and the less the steeper the nose.
inline constexpr float kViewFollow = 12.0F, kViewRate = 2.5F;
inline float ViewHeading(float shown, const Basis& chassis, float dt)
{
    const float flat = std::hypot(chassis.c1.x, chassis.c1.y);
    const float off = std::remainder(Heading(chassis.c1) - shown, 2.0F * std::numbers::pi_v<float>);
    return shown + std::clamp(off * (1.0F - std::exp(-kViewFollow * flat * flat * dt)), -kViewRate * dt, kViewRate * dt);
}

// Whether the gear is down after this frame (`down`: it was), from the height over the ground and the airspeed. The
// speeds are the default airframe's share of its stall speed, so a faster one's gear still comes down to land.
inline bool GearDown(bool down, bool grounded, float height, float speed, float stall = kStallSpeed)
{
    const float scale = stall / kStallSpeed;
    if (down) return grounded || height < kGearMinHeight || (height <= kGearUpHeight && speed <= kGearUpSpeed * scale);
    return height < kGearDownHeight && speed < kGearDownSpeed * scale;
}

// How far the gear is up (0 down .. 1 up) after `dt` moving toward where it is asked to be.
inline float GearTravel(float up, bool down, float dt, float seconds) { return std::clamp(up + (down ? -dt : dt) / seconds, 0.0F, 1.0F); }

// Where a keyed gear part is `up` of the way up: its turn from rest and its place.
inline std::pair<Basis, Vec3> GearPose(const GearPart& part, float up)
{
    const auto next = std::ranges::upper_bound(part.keys, up, {}, &GearPart::Key::at);
    const auto &b = next == part.keys.end() ? part.keys.back() : *next, &a = next == part.keys.begin() ? b : next[-1];
    const float u = b.at > a.at ? std::clamp((up - a.at) / (b.at - a.at), 0.0F, 1.0F) : 1.0F;
    const auto mix = [&](std::size_t i) { return std::lerp(a.turn[i], b.turn[i], u); };
    const Vec3 v{mix(0), mix(1), mix(2)};
    const float s = v.Length();
    return {s > 1e-6F ? AxisRotation(v * (1.0F / s), 2.0F * std::atan2(s, mix(3))) : Basis{}, a.place + (b.place - a.place) * u};
}

// How far down the flaps are asked to be (0 up .. 1 down): all the way at kFlapsDown of the stall speed and below, up
// from kFlapsUp of it, so they are down to take off and to land; the air brake puts them down at any speed.
inline constexpr float kFlapsDown = 1.1F, kFlapsUp = 1.5F;
inline float FlapsAsked(bool brake, float speed, float stall = kStallSpeed)
{
    return brake ? 1.0F : std::clamp((kFlapsUp - speed / stall) / (kFlapsUp - kFlapsDown), 0.0F, 1.0F);
}

// The bomb bay's doors are asked open while bombs are selected, and kBayHoldSeconds after the last one fell; a bomb
// leaves only once they are all the way open.
inline constexpr float kBayHoldSeconds = 2.0F;
inline bool BayOpenAsked(bool bombsSelected, float sinceDrop) { return bombsSelected || sinceDrop < kBayHoldSeconds; }

// The jet flames' share of their full-throttle size at the spooled throttle: out at idle (below kFlameOut), lit at
// kFlameLit of it, full at full throttle.
inline constexpr float kFlameOut = 0.05F, kFlameLit = 0.3F;
inline float FlameScale(float throttle)
{
    return throttle < kFlameOut ? 0.0F : kFlameLit + (1.0F - kFlameLit) * std::min(throttle, 1.0F);
}

// A bomb (a weapon with `drop`): it leaves its bay with the plane's velocity and falls under its projectile's gravity
// (the PROJ's, a share of CombatUtilities::fWorldGravity, as the engine's own trajectory sums take it).
// shortcut: fWorldGravity is taken as 9.8 m/s^2 in game units; read the engine's if the bomb sight lands off.
inline constexpr float kWorldGravity = 9.8F * kHavokToGame;
// Below this (game units/s) a bomb leaves straight down at it, so a hovering or parked aircraft's still drops.
inline constexpr float kMinDropSpeed = 50.0F;

struct Drop {
    Vec3 direction;
    float speed = 0;
};
inline Drop DropOf(Vec3 velocity)
{
    const float speed = velocity.Length();
    if (speed < kMinDropSpeed) return {kUp * -1.0F, kMinDropSpeed};
    return {velocity * (1.0F / speed), speed};
}

// Seconds a bomb released `height` game units over the ground with vertical speed `vz` (up positive) takes to reach it
// under `g` (game units/s^2, downward). Released below the ground: at once.
inline float FallTime(float height, float vz, float g)
{
    if (height <= 0) return 0;
    if (g <= 0) return vz < 0 ? height / -vz : 0;
    return (vz + std::sqrt(vz * vz + 2.0F * g * height)) / g;
}

// Where a bomb released at `from` with `velocity` (game units) lands on ground at `groundZ`: the bomb sight.
inline Vec3 BombLanding(Vec3 from, Vec3 velocity, float g, float groundZ)
{
    const Drop drop = DropOf(velocity);
    const Vec3 v = drop.direction * drop.speed;
    const float t = FallTime(from.z - groundZ, v.z, g);
    return {from.x + v.x * t, from.y + v.y * t, groundZ};
}

// The propeller's turn (radians) over `dt`: a running engine idles it at kPropellerIdle of its full `rpm` and the
// spooled throttle takes it up to all of it; a dead engine (no fuel) stops it. A boat's throttle goes astern (to -1):
// the screw slows through the idle, stops and turns the other way, all of it at full astern.
inline constexpr float kPropellerIdle = 0.25F;
inline float PropellerTurn(float rpm, float throttle, bool powered, float dt)
{
    if (!powered) return 0.0F;
    const float t = std::clamp(throttle, -1.0F, 1.0F);
    const float share = kPropellerIdle + (t >= 0.0F ? 1.0F - kPropellerIdle : 1.0F + kPropellerIdle) * t;
    return rpm / 60.0F * 2.0F * std::numbers::pi_v<float> * share * dt;
}
}
