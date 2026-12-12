#pragma once

#include "FuelRules.h"
#include "RepairRules.h"
#include "StatRules.h"
#include "fusionui/Abi.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <memory>
#include <numbers>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

// Engine-free half of the REV-8 vehicle framework: the VehicleData.json catalog parser, the seated
// control map, exit gating and the chassis-space math. Physics values are Havok units (metres, kg, s).
namespace vehicles {

// "Plugin|ObjectID" with a 6-hex local id.
struct FormKey {
    std::string plugin;
    std::uint32_t local = 0;
    auto operator<=>(const FormKey&) const = default;
};

inline std::optional<FormKey> ParseKey(std::string_view key)
{
    const auto bar = key.rfind('|');
    if (bar == std::string_view::npos || bar == 0) return std::nullopt;
    const auto hex = key.substr(bar + 1);
    std::uint32_t local{};
    const auto parsed = std::from_chars(hex.data(), hex.data() + hex.size(), local, 16);
    if (hex.empty() || parsed.ec != std::errc{} || parsed.ptr != hex.data() + hex.size() || local > 0xFF'FFFF) return std::nullopt;
    return FormKey{std::string(key.substr(0, bar)), local};
}

// bhkWorld scale: one Havok metre is 1 / 0.0142875 = ~70 game units.
inline constexpr float kGameToHavok = 0.0142875F;
inline constexpr float kHavokToGame = 1.0F / kGameToHavok;
inline constexpr float kExteriorCellUnits = 4096.0F;

struct Vec3 {
    float x = 0, y = 0, z = 0;
    friend Vec3 operator+(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
    friend Vec3 operator-(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
    friend Vec3 operator*(Vec3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
    friend float Dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
    float Length() const { return std::sqrt(Dot(*this, *this)); }
};

// A rotation as its three world-space basis columns (Havok hkRotation layout).
struct Basis {
    Vec3 c0{1, 0, 0}, c1{0, 1, 0}, c2{0, 0, 1};
    Vec3 Apply(Vec3 v) const { return c0 * v.x + c1 * v.y + c2 * v.z; }
    Vec3 ApplyInverse(Vec3 v) const { return {Dot(c0, v), Dot(c1, v), Dot(c2, v)}; }
};

inline Basis Compose(const Basis& a, const Basis& b) { return {a.Apply(b.c0), a.Apply(b.c1), a.Apply(b.c2)}; }
inline Basis RotateZ(float angle) { return {{std::cos(angle), std::sin(angle), 0}, {-std::sin(angle), std::cos(angle), 0}, {0, 0, 1}}; }
inline Basis RotateX(float angle) { return {{1, 0, 0}, {0, std::cos(angle), std::sin(angle)}, {0, -std::sin(angle), std::cos(angle)}}; }
inline Basis RotateY(float angle) { return {{std::cos(angle), 0, -std::sin(angle)}, {0, 1, 0}, {std::sin(angle), 0, std::cos(angle)}}; }

// FO4 chassis frame: +X right, +Y forward, +Z up.
inline constexpr Vec3 kUp{0, 0, 1};
inline constexpr Vec3 kForward{0, 1, 0};
inline constexpr Vec3 kRight{1, 0, 0};

// FO4 heading of a forward vector (0 = +Y, clockwise, radians).
inline float Heading(Vec3 forward) { return std::atan2(forward.x, forward.y); }

inline std::array<int, 2> ExteriorCell(Vec3 position)
{
    return {static_cast<int>(std::floor(position.x / kExteriorCellUnits)), static_cast<int>(std::floor(position.y / kExteriorCellUnits))};
}

// The exterior cell's key in TESWorldSpace::cellMap, as TESObjectREFR::MoveRefToNewSpace builds it for
// TESWorldSpace::GetCellFromKey: x in the high 16 bits, y in the low.
inline std::int32_t ExteriorCellKey(Vec3 position)
{
    const auto [x, y] = ExteriorCell(position);
    return static_cast<std::int32_t>((std::uint32_t{static_cast<std::uint16_t>(x)} << 16) | static_cast<std::uint16_t>(y));
}

// hknpVehicleInstance::stepVehicleUsingWheelCollideOutput keeps each wheel's forces in hkInplaceArray<float, 16>s it
// sizes to the wheel count without reserving: a 17th wheel would write past them on the stack.
inline constexpr std::size_t kMaxWheels = 16;
// The vehicle instance's gear ratios (HavokVehicle.h) are held as many.
inline constexpr std::size_t kMaxGears = 16;

struct Wheel {
    std::string node;
    std::string ikDriver;
    std::int8_t axle = 0;
    // Tangent of its steering angle as a share of the steering wheels', so all wheels share one turn centre:
    // `steers` 1, `counter_steers` -1 (a tracked vehicle's rear wheels, the forklift's), 0 none. A tank's middle
    // road wheels take their position's share.
    float steerRatio = 0;
    bool handbrake = false;
    float radius = 0.4F, width = 0.2F, mass = 10.0F;
    float friction = 1.5F, viscosityFriction = 0.25F, maxFriction = 3.0F, slipAngle = 0.0F;
    float forceFeedbackMultiplier = 0.1F, maxContactBodyAcceleration = 19.6F;
    float suspensionLength = 0.35F, suspensionStrength = 50.0F, dampingCompression = 2.0F, dampingRelaxation = 2.0F;
    // Suspension compression in the modelled pose (vanilla cars are modelled standing on their wheels), so how far
    // the wheel droops with nothing under it (ForCast); 0 = modelled fully extended.
    float suspensionSag = 0.0F;
    // The physics wheel sits this far to the right of its node (metres). Two entries on one node, one each
    // side, are the unseen pair that holds a two-wheeler up.
    float trackOffset = 0.0F;
    // And this far ahead of it (metres): a single-axle cart's wheel is two entries, one each side of its axle, as Havok's
    // friction solver wants two axles.
    float aheadOffset = 0.0F;
    float maxBrakingTorque = 1500.0F, minPedalInputToBlock = 0.9F;
    // Share of the engine torque; negative = an equal share.
    float torqueRatio = -1.0F;
    // false: never driven, whatever the drive layout (the APC's middle axle, a sidecar's or skid's wheel).
    bool driven = true;
};

struct Seat {
    std::string marker;
    std::string keyword;
    Vec3 offset;
    // A deck or cabin floor: a person stands there.
    bool stand = false;
};

struct Physics {
    float mass = 1000.0F;
    Vec3 gravity{0, 0, -9.8F};
    float unitInertiaYaw = 1.0F, unitInertiaRoll = 1.0F, unitInertiaPitch = 1.0F;
    float torqueRollFactor = 0.625F, torquePitchFactor = 0.5F, torqueYawFactor = 0.35F, extraTorqueFactor = -0.5F;
    float frictionEqualizer = 0.5F, normalClippingAngleCos = 0.1F, maxFrictionSolverMassRatio = 30.0F, maxVelocityForPositionalFriction = 0.0F;

    float slopeChangePointX = 0.8F, initialSlope = 0.7F, deadZone = 0.0F;
    bool autoReverse = true;
    // Seconds a steering key takes from centre to full lock; 0 = at once.
    float steerSeconds = 0.0F;

    float maxSteeringAngleDeg = 35.0F, maxSpeedFullSteeringAngleKmh = 70.0F;
    // How far the wheel models turn at full lock, for wheels boxed in by fenders; 0 = as far as the steering.
    float shownSteeringAngleDeg = 0.0F;

    float minRpm = 1000.0F, optRpm = 5500.0F, maxRpm = 7500.0F, maxTorque = 500.0F;
    // A flat low end: pulling away, the engine sits at minRpm (no clutch slip), and 0.8 torque there stalls
    // vehicles on ramps. In gear the rpm stays above 4200 (Gearbox), where the curve gives 0.98 either way.
    float torqueFactorAtMinRpm = 1.0F, torqueFactorAtMaxRpm = 0.8F;
    // 0 = no clutch slip. With slip, hknpVehicleDefaultEngine::calcEngineInfo makes the rpm (and the engine sound)
    // jump between minRpm and minRpm + pedal x clutchSlipRpm in the first few km/h. At 0 the engine stays at minRpm
    // until the wheels turn it faster.
    float resistanceFactorAtMinRpm = 0.05F, resistanceFactorAtOptRpm = 0.1F, resistanceFactorAtMaxRpm = 0.3F, clutchSlipRpm = 0.0F;

    // The clutch delay is the shift: Havok sends no torque while it runs.
    float downshiftRpm = 3500.0F, upshiftRpm = 6500.0F, clutchDelayTime = 0.2F;
    // 0 = first gear's ratio (ReverseGearRatio); 1.0 would give reverse half of first gear's torque.
    float reverseGearRatio = 0.0F;
    std::vector<float> gearRatios{2.0F, 1.5F, 1.15F, 0.9F, 0.75F};
    float topSpeedKmh = 130.0F;
    // 0 = derived from the top speed (Havok calculatePrimaryTransmissionRatio).
    float primaryTransmissionRatio = 0.0F;

    float wheelsMinTimeToBlock = 1000.0F;

    float airDensity = 1.3F, frontalArea = 1.0F, dragCoefficient = 0.7F, liftCoefficient = -0.3F;
    Vec3 extraGravity{0, 0, -5.0F};

    float normalSpinDamping = 0.0F, collisionSpinDamping = 4.0F, collisionThreshold = 1.0F;
};

// The turret's model and mount (VCTT).
struct Turret {
    // Meshes-relative NIF; empty = the weapon's own model.
    std::string model;
    std::string muzzleNode;
    // Under the vehicle's TurretBase node: offset in game units, VCTT angles in degrees.
    Vec3 offset;
    float pitchDeg = 0, yawDeg = 0, rollDeg = 0, scale = 1.0F;
    // How fast it turns at most (StepAim); a pitch rate of 0 keeps it level (a crane's cab, which only slews).
    float yawDegPerS = 60.0F, pitchDegPerS = 40.0F;
    // The driver sits in it (a crane's cab) and turns with it about its pivot (OnTurret).
    bool carriesDriver = false;
};

// A barrel a weapon fires from: its muzzle node, and the node that slides `travel` game units back along its
// parent's -Y as it fires and returns (none = the barrel does not move).
struct Muzzle {
    std::string node, recoil;
    float travel = 0;
    bool operator==(const Muzzle&) const = default;
};

// How far off the hull's line a hull gun shoots (`aim`: yaw_deg either way, pitch_deg [down, up]), degrees.
struct HullArc {
    float yaw = 20.0F, down = -20.0F, up = 15.0F;
};

// The side a broadside battery fires out of (BroadsideRules.h).
enum class Side { kPort, kStarboard };

// A mounted weapon with its own power meter (Starfield power weapons: no ammo).
struct Weapon {
    FormKey form;
    // Shown in place of the WEAP's own name (the HUD meter, the weapon switch notice); empty = the WEAP's.
    std::string name;
    // The barrels it fires from in turn, one shot each; none = the turret's muzzle. A barrel under the turret's
    // head fires where the turret aims, one on the hull toward the aim within its `arc` (HullGunAim).
    std::vector<Muzzle> muzzles;
    HullArc arc;
    // Seconds an empty meter takes to refill (the WEAP's QNAM recharge) and shots one full meter holds.
    float rechargeSeconds = 2.0F;
    float shotsPerCharge = 10.0F;
    // The weapon's fire sound: FO4 plays a gun's keyword-mapped (KSSM) sound only when an actor fires it.
    std::optional<FormKey> fireSound;
    // The AMMO its shotsPerCharge-round magazine loads from the player's inventory (AmmoRules.h); none = unlimited.
    std::optional<FormKey> ammo;
    // The PROJ it fires in place of its ammo's (the cannons' tank shell); none = the WEAP's own.
    std::optional<FormKey> projectile;
    // A bomb: each shot leaves its muzzle (a bomb bay) with the vehicle's velocity and falls (PlaneRules.h DropOf); the
    // reticle is where it lands.
    bool drop = false;
    // A broadside battery: its muzzles all fire out of this side, rippling in turn, when the view looks to it.
    std::optional<Side> broadside;
    float rippleSeconds = 1.5F;
};

// A door gun a companion mans (GunnerRules.h): its weapon (one muzzle; `arc` off its door's line), the nodes that
// turn, tilt and spin, the way its door faces (degrees, right of the nose), how far it looks for enemies, and the gunner:
// the grips' middles in the tilt node's frame, how far behind them they stand and the floor's height (chassis frame).
struct DoorGun {
    Weapon weapon;
    std::string yaw, tilt, barrel;
    float facingDeg = 0;
    float range = 5000.0F;
    Vec3 grips[2];
    float gripRadius = 1.3F;
    float stand = 30.0F;
    float floor = 0;
};

// A VWWD event as FO4 sounds: start plays (a loop for motor/tires), stop plays when it ends.
struct Sound {
    std::optional<FormKey> start, stop;
    // "rpm", "speed" or "throttle" (an aircraft's): the loop's pitch follows it.
    std::string rtpc;
    // dB at the bottom and top of its `rtpc` (an SNDR's "static attenuation", which this replaces): the loop's loudness
    // follows the throttle (an aircraft's) or the speed (a tank's tracks). An idle and a motor cross by EngineCross.
    std::optional<std::array<float, 2>> throttleDb;
    // The loop's pitch at the bottom and top of its `rtpc`; none = kEnginePitch. A recorded idle wants 1 at idle.
    std::optional<std::array<float, 2>> pitch;
    // engine_start only: seconds in when the loops start, under the start's own decay; none = once it has ended.
    std::optional<float> loopsAfter;
};

// Its headlamps: the middle of each lens' face (the NIF root's frame, game units; tools/make_model.py `lenses` cuts the
// lenses there into a shape of their own under kLensNode, which is lit while the headlights are on).
struct Lamps {
    std::vector<Vec3> at;
};
constexpr const char* kLensNode = "B21Veh_Lens";

// A lens' emit. The deferred prepass writes (colour x scale)^2.2 into an 8-bit target, so a channel over 1 clips and
// the lens goes plain white. Lit is the headlight's warm white (WorkshopTurretSpotlightLight01's 235, 222, 192) scaled
// so its brightest channel is 1; dark is black, as the vanilla car materials carry.
struct Emit {
    Vec3 colour;
    float scale;
};
inline Emit LensEmit(bool lit)
{
    return lit ? Emit{{235.0F / 255.0F, 222.0F / 255.0F, 192.0F / 255.0F}, 255.0F / 235.0F} : Emit{{0, 0, 0}, 1.0F};
}

// The tail lamps' red glass (tools/make_model.py `brake_lenses` cuts it into a shape under kBrakeLensNode): lit red
// while braking (BrakeLampsLit; at full red, as LensEmit's brightest channel), else dark as the headlamps' lenses.
constexpr const char* kBrakeLensNode = "B21Veh_BrakeLens";
inline Emit BrakeEmit(bool lit)
{
    return lit ? Emit{{1.0F, 0.08F, 0.05F}, 1.0F} : LensEmit(false);
}

// Where the headlight is placed (the NIF root's frame): the middle of the lamps, or the REV-8's nose without any.
inline Vec3 LampsCentre(const Lamps& lamps)
{
    if (lamps.at.empty()) return {0, 160.0F, 60.0F};
    Vec3 sum;
    for (const auto& at : lamps.at) sum = sum + at;
    return sum * (1.0F / static_cast<float>(lamps.at.size()));
}

struct Effects {
    std::optional<FormKey> headlight, boost, verticalBoost;
    Lamps lamps;
    // Nodes the boost effects sit on; names containing "Vertical" carry the vertical boost, as do the
    // `vertical_thrusters` (a model whose jets' nodes are named otherwise: the hover car's pads).
    std::vector<std::string> thrusters, verticalThrusters;
};

// VMRT: the first pattern (`*` glob, any case) matching the wheel's FO4 material name picks the dust.
struct Dust {
    std::string pattern;
    std::optional<FormKey> form;
};

// The driver's pose; without it the driver keeps the stock sit animation. The body tilts with the chassis and
// leans against the acceleration; with a steering node the hands hold it as it turns.
struct Rider {
    bool posed = false;
    // The node that turns with the steering (a wheel, a handlebar); it hangs directly under the NIF root.
    std::string steeringNode;
    // Chassis space, pointing away from the driver: the node turns clockwise about it for a right turn.
    Vec3 steeringAxis{0, 1, 0};
    // The node's turn at full lock.
    float steeringTurnDeg = 80.0F;
    // A stick (a rotorcraft's cyclic): its tilt toward the nose at full W. Above zero the node follows the keys, A / D
    // about the axis by steeringTurnDeg, not the steered wheels (StickTurn).
    float steeringPitchDeg = 0.0F;
    // Left, right hand: the middle of what each holds, as offsets from the node's rest position (chassis axes,
    // game units), and the way that tube runs under the hand, index finger to little finger (zero = down the rim
    // of a wheel).
    Vec3 hands[2];
    Vec3 grips[2];
    // That tube's radius, game units (a wheel's rim by default).
    float gripRadius = 1.2F;
    // Spine lean per g of acceleration felt in the seat; negative leans into a turn.
    float leanDegPerG = 10.0F;
    // How loosely the body rides the seat, 0..1 (RiderRules.h Sway): 0 stiff, 1 a lively spring that lags, overshoots
    // and bounces. Scaled by [Vehicles] fRiderLooseness.
    float looseness = 0.25F;
    // First person: the share of their length the arms reach to the grips with (RiderRules.h ChestBack,
    // ShortOfReach); the elbows bend about 2 acos of it: 36 degrees at 0.95, 23 at 0.98 (handlebars, held near
    // straight-armed). Third person sways, so it keeps kReachShare.
    float armReach = 0.95F;
    // The underside of the roof or canopy over the seat (chassis z, game units): the third-person head ducks under it
    // (DuckUnder). None = open.
    std::optional<float> roof;
    // A bicycle's: `crank` (a node directly under the NIF root or the lean node, at the bottom bracket) turns about the
    // chassis X with the rear wheel while pedalling (RiderRules.h CrankTurn), the left and right pedal nodes under it
    // turn back to stay level, and the third-person rider's feet ride them.
    struct Pedals {
        std::string crank, pedals[2];
        float metresPerTurn = 0;
    };
    std::optional<Pedals> pedals;
    // Fixed footrests (a motorcycle's footpegs), left and right: the middle of each, chassis frame, game units. The
    // third-person rider's feet rest on them as on a bicycle's pedals (`pedals` wins when both are given).
    std::optional<std::array<Vec3, 2>> feet;
    // A rowboat's oars (RiderRules.h Rowing): the port (-X) and starboard nodes, each directly under the NIF root
    // with its origin at the oarlock, the root's axes and its shaft running out along -X / +X to the blade. They
    // sweep in a stroke cycle with the throttle and the rudder; the hands hold the handles `handle` inboard of the
    // oarlocks (game units). Angles: the blade toward the bow at the catch and the finish (negative: toward the
    // stern), the shaft's tilt down with the blade in the water and lifted out of it, the blade's turn flat over the
    // recovery; the stroke rate at the least and at full effort; the spine's lean toward the stern at the catch.
    struct Oars {
        std::string nodes[2];
        float handle = 55.0F, gripRadius = 1.8F;
        float catchDeg = 35.0F, finishDeg = -25.0F, dipDeg = 29.0F, liftDeg = 22.0F, featherDeg = 80.0F;
        float strokesPerMin[2]{18.0F, 34.0F};
        float leanDeg = 18.0F;
    };
    std::optional<Oars> oars;
    // A canoe's double-bladed paddle (RiderRules.h PaddleAt), on the rowing stroke's cycle: `node` directly under the
    // NIF root, its shaft along X (the +X blade the starboard one), the blades' faces up; parked it lies where the model
    // has it. Held, its middle is at `centre` (chassis frame, game units), moving `shift` toward the wet blade's side
    // and `ahead` forward at each catch; the hands are `hands` either side of the middle, the blades' middles `blade`.
    // Angles: the shaft swung toward the bow at the catch (`sweep_deg`), tilted down to the wet side (`dip_deg`); the
    // shoulders turned with the swing (`twist_deg`), the spine's forward lean at the catch (`lean_deg`).
    struct Paddle {
        std::string node;
        Vec3 centre;
        float hands = 18.0F, blade = 80.0F, gripRadius = 1.4F, shift = 0.0F, ahead = 0.0F;
        float sweepDeg = 30.0F, dipDeg = 50.0F, twistDeg = 30.0F, leanDeg = 15.0F;
        float strokesPerMin[2]{20.0F, 34.0F};
    };
    std::optional<Paddle> paddle;
};

// A tracked vehicle's sprocket or road wheel: a node under the NIF root with the root's axes, turned about the chassis
// X axis as a wheel of `radius` (game units) rolling with the track on its side of the centre line. A road wheel rides
// up and down with the hidden physics `wheels` (indices into Config::wheels) under it, or midway between two (TrackLift).
struct TrackPart {
    std::string node;
    float radius = 0;
    std::vector<std::size_t> wheels;
};

// A wheel a tread runs round: its axle (chassis y, z) and how far out the links' centres go round it (game units). A
// road wheel's rides up and down with its physics `wheel` (an index into Config::wheels; -1: fixed to the hull).
struct Pulley {
    float y = 0, z = 0, r = 0;
    int wheel = -1;
};

// A track's links: `count` nodes named `node` + two digits ("ChainL00"...), under the NIF root with the root's axes,
// each holding one link drawn as it lies on the ground run. They sit evenly round the loop a belt makes round the
// `pulleys` (listed from the front the way a link meets them driving forward: down round the front, back along the
// ground, up round the rear, so the straight from the last to the first is the top run) on the track's centre line
// `x` (chassis, game units), and move round it with the track. A `hinged` link is a track plate pinned to the next at
// its ends: it lies straight between its pins on the loop (Hinged) instead of along the loop at its middle.
struct Chain {
    std::string node;
    int count = 0;
    float x = 0;
    std::vector<Pulley> pulleys;
    bool hinged = false;
};

// A cylinder that works the lift: its node (under the root, at its pivot) aims at `attach`, a point on the arms at
// rest (chassis space, game units), and its rod (under it, at the same origin) slides out along it. A `stretch` one is
// a rope or strut with no rod (a crane's pendants): it turns whichever way reaches `attach` and stretches to it
// (StretchCylinder).
struct LiftCylinder {
    std::string node, rod;
    Vec3 attach;
    bool stretch = false;
};

// A loader's arms: `node` (under the root, its origin at the hinge) turns about the chassis X axis from the model's
// pose to `maxDeg` (right-handed: positive raises what is ahead of the hinge) over `seconds`; `levelNode` (under it,
// at the carriage's hinge) turns back by as much, so the forks stay level. Every lift node has its parent's axes in
// the model.
struct Lift {
    std::string node, levelNode;
    float maxDeg = 0, seconds = 3.0F;
    std::vector<LiftCylinder> cylinders;
};

// A crane's hook (HookRules.h): `node` is where it takes hold, under the lift's level node so it hangs plumb; the fire
// key takes the loose object under it within `reach` (game units) and lets it go again. Only on a vehicle with no weapon.
// `beam` (the UFO's): it reels what it took up under the node (hook::Reeled) and says "beam".
struct Hook {
    std::string node;
    float reach = 150.0F;
    bool beam = false;
};

// A catalog vehicle without `health` (the REV-8's converted catalog has none) gets this much.
inline constexpr std::uint32_t kDefaultHealth = 1000;
// An aircraft's landing gear: each part's node (its origin at the hinge) turns right-handed about `axis` (its parent's
// axes) by `deg` as the gear goes up over `seconds`, and is hidden once it is up (`closes`: a wheel well's door, shown
// only then). PlaneRules.h decides when. A part directly under the root may have `keys` instead, a clip of its turn (a
// quaternion) and place by the share of the way up: it ends inside the body, so it is never hidden.
struct GearPart {
    struct Key {
        float at = 0;
        std::array<float, 4> turn{0, 0, 0, 1};
        Vec3 place;
    };
    std::vector<Key> keys;
    std::string node;
    Vec3 axis;
    float deg = 0;
    bool closes = false;
};
struct LandingGear {
    std::vector<GearPart> parts;
    float seconds = 3.0F;
};
// Its propellers: each of `nodes` (origin at its hub; the catalog's `node` and `nodes`) spins right-handed about `axis`
// (its parent's axes) at up to `rpm` (PlaneRules.h PropellerTurn).
struct Propeller {
    std::vector<std::string> nodes;
    Vec3 axis{0, 1, 0};
    float rpm = 0;
};
// Its handling (`plane.flight`, PlaneRules.h; m/s, m/s^2 and rad/s): the defaults are the StingRay's and the biplane's.
struct PlaneFlight {
    float stallSpeed = 25.0F, topSpeed = 55.0F, thrust = 8.0F, rollRate = 1.5F, pitchRate = 0.8F;
    float Drag() const { return thrust / (topSpeed * topSpeed); }
};
// Its jet flames: `node` taken out of `model` and hung at each nozzle (the NIF root's frame, game units), scaled up to
// `size` at full throttle (PlaneRules.h FlameScale).
struct JetFlames {
    std::string model, node;
    float size = 1.0F;
    std::vector<Vec3> nozzles;
};

// A suspension part posed from its wheels each frame (LinkRules.h), in the catalog's order, so a link comes after the
// links it hangs under or aims at. `node` has its origin at the end that stays put; `attach` is the point (NIF root
// frame, game units) where its other end meets what rides with the hub, by default its wheel's centre, and needs a
// node fixed to the root; `target` instead names a node it aims at wherever that has gone (Starfield's LookAtChain
// bone modifiers: a skinned part reaches its target by its skin, so it never stretches).
//   arm: turns about its origin to point at `attach` as the hub lifts it, and stretches along itself to reach it.
//   steer: an arm whose `attach` (a tie rod's outer end) also turns with its wheel's steering, about the wheel's centre.
//   strut: turns like an arm without stretching; its `rod` (under it, at its origin) slides out to keep the length to
//     `attach`, and its `spring` (under it, its origin at the spring's top seat) stretches along the strut by as much
//     over `spring_length` (default: from its top seat to `attach`).
//   axle: two wheels: rides up with them and rolls to stay on both (a beam axle, a bogie). One wheel: rides with its hub,
//     up with its travel and round with its steering about its own origin, which goes on the steering axis (a knuckle,
//     the REV-8's IK drivers, a fork's sliders); a wheel node under it is carried by it and only spins itself.
enum class LinkKind : std::uint8_t { Arm, Steer, Strut, Axle };
struct Link {
    std::string node, rod, spring, target;
    LinkKind kind = LinkKind::Arm;
    // Indices into Config::wheels: one, or two for an axle.
    std::vector<std::size_t> wheels;
    std::optional<Vec3> attach;
    float springLength = 0;
};

struct Trailer;

// A boat (BoatRules.h): floated, pushed and steered by the plugin; its Havok vehicle's wheels never touch anything.
// Game units in the NIF root's frame, the origin on the keel.
struct Boat {
    // How deep the keel sits at rest, and the box the hull floats on (half its width and length; at the keel's height,
    // centred under the centre of mass).
    float draft = 0, halfBeam = 0, halfLength = 0;
    // It pushes only while under water.
    Vec3 propeller;
    // m/s^2 at full throttle, which quadratic drag stops at the top speed; the yaw rate at full rudder.
    float thrust = 1.0F, topSpeedKmh = 25.0F, turnDegPerS = 20.0F;
    // A hover car turns at its full rate at any speed, at rest too; a boat's rudder needs way on (HoverAsBoat sets it).
    // So does a rowboat (catalog `turns_at_rest`), its oars pulling one side and backing the other.
    bool turnsAtRest = false;
    // Spray at the stem under way (catalog `spray`, WakeRules.h): not off a canoe's or a rowboat's.
    bool spray = true;
    // A planing hull's bow lift at the top speed (catalog `trim_deg`), degrees.
    float trimDeg = 0;
    // A boat heels into its turns (BoatRules.h Heel); a hover car rides level.
    bool heels = true;
};

// A rotorcraft's handling (`rotor.flight`, RotorRules.h; m/s, m/s^2, rad/s): the defaults are those the NPC vertibird flew at.
struct RotorFlight {
    float cruise = 20.0F, boost = 31.4F;
    float accel = 4.0F, brake = 7.0F, coast = 1.2F;
    float climb = 8.6F, sink = 7.1F, vertical = 10.0F;
    float yawRate = 0.9F, yawAccel = 1.2F;
    float cruiseLean = 0.0F;  // rad nose down held at the cruise speed, more or less with the speed
};
// A rotor: `node` (origin at its hub) spins right-handed about `axis` (its parent's axes).
struct Rotor {
    std::string node;
    Vec3 axis{0, 0, 1};
};
// A rocket ship's flames (`rotor.flames`): nodes of its own model, hidden there, shown and scaled with the rockets.
struct RocketFlames {
    std::vector<std::string> nodes;
    float size = 1.0F;
};
// A rotorcraft (`rotor`, RotorRules.h): flown by the plugin on its Havok vehicle's wheels. Its rotors spin at up to
// `rpm` with the spool; its nacelles turn about `nacelleAxis` from the model's pose, by `hoverDeg` at rest and in a
// hover to `cruiseDeg` at cruise (NacelleTilt). One that is also a boat is a rocket ship (RocketShip).
struct Rotorcraft {
    RotorFlight flight;
    RocketFlames flames;
    std::vector<Rotor> rotors;
    float rpm = 0;
    std::vector<std::string> nacelles;
    Vec3 nacelleAxis{1, 0, 0};
    float hoverDeg = 0, cruiseDeg = 0;
};

// A place on a vehicle in its model's frame (game units), facing `heading` (radians, clockwise from the bow).
struct Spot {
    Vec3 at;
    float heading = 0;
};

// The player's home aboard (Vehicles.cpp: the home aboard): its deck `door`, the `deck` spot that door lands them on
// coming out, and the `arrival` fast travel to the ship sets them down at; each [x, y, z, heading in degrees]. A second
// way out has its own two (`fore_door`, `fore_deck`). `fixtures` are B21_Vehicles.esp references carried on the ship; a
// `loose` one (a power armor frame) only until the player takes it elsewhere.
struct ShipFixture {
    std::uint32_t local = 0;
    Spot at;
    bool loose = false;
};
struct Home {
    Spot door, deck, arrival;
    std::optional<Spot> foreDoor, foreDeck;
    std::vector<ShipFixture> fixtures;
};

// One of an airship's docks (DockRules.h): the `at` a docked vehicle's mark sits on, the deck spot its riders step off to
// (`exit`), and its arm's joints, each turned about `axis` (its parent's axes) by `deg` with the arm down.
struct ArmJoint {
    std::string node;
    Vec3 axis{0, 1, 0};
    float deg = 0;
};
struct Dock {
    Spot at;
    Vec3 exit;
    std::vector<ArmJoint> arm;
};

// A rotorcraft or plane that docks (`dock`): the model point set on the dock's, what folds (`nodes`, turned about
// `axis` through `pivot`, in their parent's frame), what else `moves`, the turn its rotors stop at, whether it comes in `level`, and
// how far a level one's nose points away from the boarding deck (`splay_deg`), so that two wide ones hang side by side.
struct DockFold {
    std::vector<std::string> nodes;
    Vec3 pivot, axis;
    float deg = 0;
};
// A node directly under the root that moves in the model's YZ plane, by the docking clock: its turn about X and where it is.
struct DockMove {
    struct Key {
        float time = 0, deg = 0, y = 0, z = 0;
    };
    std::string node;
    std::vector<Key> keys;
};
struct Docking {
    Vec3 mark;
    std::vector<DockFold> folds;
    std::vector<DockMove> moves;
    float rotorDeg = 0;
    bool level = false;
    float splayDeg = 0;
};

// An airship (`airship`, AirshipRules.h): no wheels and no Havok vehicle. The plugin moves it (FlyAirship) and the
// engine its keyframed hull body, which carries whoever stands on its decks. m/s, m/s^2, rad/s and rad/s^2; the hull
// box (`hull_min`, `hull_max`) is where its obstacle picks start and `exit` the deck spot its pilot steps off to, both
// in the model's frame (game units). Its props spin like a rotorcraft's rotors, at `rpm` at full ahead. `boost`
// (`boost_kmh`) is its Shift speed; 0: none. `home`: the player's home aboard, if it has one.
struct Airship {
    float cruise = 16.7F, accel = 1.0F, boost = 0;
    float climb = 4.0F, sink = 3.0F, vertical = 1.0F;
    float yawRate = 0.1F, yawAccel = 0.05F;
    Vec3 hullMin, hullMax, exit;
    std::vector<Rotor> props;
    float rpm = 0;
    // Engine pods tilted about `axis` (their parent's axes) by `jetDeg` at full ahead.
    std::vector<Rotor> jets;
    float jetDeg = 0;
    // Nodes whose add-on lights and beams the headlights key switches.
    std::vector<std::string> spotlights;
    std::optional<Home> home;
    std::vector<Dock> docks;
};

// A hover car (BoatRules.h HoverAsBoat): the boat's model floats it `height` game units (its bottom, the NIF origin) over
// the ground or water under it and ahead, on a box of `half_beam` x `half_length`; its wheels cast on nothing.
struct Hover {
    float height = 0, halfBeam = 0, halfLength = 0;
    float thrust = 1.0F, topSpeedKmh = 60.0F, turnDegPerS = 40.0F;
};

// Starfield's boost tuning (the FURN's VCCD, `boost_tuning`; SFBGS004's REV-8 values by default): forces in newtons
// (the chassis mass makes them accelerations), the forward boost's top speed in m/s, the seconds a full meter lasts
// boosting each way alone, and the refill's delay and seconds from empty.
struct BoostTuning {
    float verticalForce = 20000.0F, forwardForce = 15000.0F, forwardMaxSpeed = 35.0F;
    float forwardSeconds = 3.0F, verticalSeconds = 1.75F, rechargeDelay = 1.5F, rechargeSeconds = 5.0F;
};

// The roll-over assist (`reorient`, RollRules.h): the angular acceleration a radian of roll turns the chassis back with
// (1/s^2, whatever its mass and inertia) and the damping on its roll and pitch rates (1/s). Strength 0: none.
struct Reorient {
    float strength = 10.0F, damping = 4.0F;
};

// A paint job: a vanilla material swap (MSWP) for the model, or none for the model's own look.
struct Paint {
    std::string name;
    std::optional<FormKey> swap;
    // What a vehicle wearing it is called (catalog `vehicle_name`); empty: its own name.
    std::string vehicleName{};
};

// The Havok wheel collide a vehicle is built with (catalog `wheel_collide`): a ray down from each hardpoint, or the
// tyre's cylinder swept down it. kSetting follows [Vehicles] bRayCastWheels.
enum class WheelCollide { kSetting, kRayCast, kLinearCast };

inline bool UseRayCast(WheelCollide catalog, bool setting) { return catalog == WheelCollide::kSetting ? setting : catalog == WheelCollide::kRayCast; }

// A two-wheeler's riders sit in the open: it takes this share of their damage unless its catalog says (`armor`).
inline constexpr float kTwoWheelerArmor = 0.25F;

struct RiderDamage {
    float vehicle = 0, rider = 0;
};
// Damage meant for a rider of a vehicle that is not a wreck: `armor` of it goes on the vehicle's health, the rest
// reaches the rider. Damage with no source (a crash, a fall, a hazard) the vehicle does not also take: its own crash
// damage (CrashDamage) is its share of a crash. Either way the rider gets only the open share.
inline RiderDamage SplitRiderDamage(float damage, float armor, bool sourced)
{
    if (!(damage > 0.0F)) return {0.0F, damage};
    const float taken = std::clamp(armor, 0.0F, 1.0F);
    return {sourced ? damage * taken : 0.0F, damage * (1.0F - taken)};
}

// What kind of vehicle a terminal builds (catalog `build_class`), which says the perks it asks for (BuildPerksOf).
enum class BuildClass : std::uint8_t {
    kNone, kPedal, kSmallMotor, kCar, kBigRoad, kHeavy, kMotorboat, kBigBoat, kLightAircraft, kAdvancedAircraft, kStrange, kFlagship, kHover, kBomber
};
inline constexpr std::array<std::string_view, 14> kBuildClassNames{"", "pedal", "small_motor", "car", "big_road", "heavy", "motorboat",
    "big_boat", "light_aircraft", "advanced_aircraft", "strange", "flagship", "hover", "bomber"};

inline BuildClass ParseBuildClass(std::string_view name)
{
    for (std::size_t i = 1; i < kBuildClassNames.size(); ++i)
        if (kBuildClassNames[i] == name) return static_cast<BuildClass>(i);
    return BuildClass::kNone;
}

// A walk-in interior cell (`interior`): Go inside moves the player to the reference `entry`; activating any of `exits`
// (its interior doors) brings them out at `door` (the model's frame, game units) beside the vehicle instead.
// `stops` (exit door -> the reference it leads out beside) is for an interior with its own fast travel, which leaves
// one exit enabled: leaving by another exit than the one enabled at Go inside moves the vehicle to that exit's stop,
// at `stop_place` ([x, y, z, yaw degrees] in the stop reference's frame).
struct Interior {
    FormKey entry;
    std::vector<FormKey> exits;
    Vec3 door;
    std::vector<std::pair<FormKey, FormKey>> stops;
    Vec3 stopAt;
    float stopYawDeg = 0;
};

struct Config {
    std::string editorId;
    // The engine's destructible-object health (DEST) the plugin gives the FURN, and what it goes off with at 0:
    // vanilla's car nuke, CarNukeLargeVehicles, by default.
    std::uint32_t health = kDefaultHealth;
    FormKey explosion{"Fallout4.esm", 0x023D3B};
    // The model it is swapped to when destroyed (a STAT; the destroying stage's replacement model). None: it keeps
    // its own model, charred.
    std::optional<FormKey> wreck;
    // Vanilla wreck bases (burned-out hulk statics) a placed one of which the player can restore into this vehicle
    // (Restore.cpp, HulkTable).
    std::vector<FormKey> hulks;
    // Placed wrecks of those bases that a quest or a room needs where they are: never restored or looted.
    std::vector<FormKey> keptWrecks;
    // The container (CONT) a searched hulk of it holds (Loot.cpp); none: B21_Veh_WreckLoot.
    std::optional<FormKey> wreckLoot;
    // Whole items restoring one takes besides its scrap (catalog `restore_items`: {"Plugin|ID": count}).
    std::vector<std::pair<FormKey, std::uint32_t>> restoreItems;
    // What the airship's shipyard terminal takes for one besides a wreck's scrap (catalog `dock_build`, as `restore_items`:
    // caps and Fusion Cores) and what it calls it (`dock_build_name`; empty: its own name). Empty: not sold.
    std::vector<std::pair<FormKey, std::uint32_t>> dockBuild;
    std::string dockBuildName;
    // The scrap a full repair takes (RepairRules.h); none: DefaultBill(health).
    std::optional<repair::Bill> repairBill;
    // Fusion cores (or tanks) it burns per half hour at full load (FuelRules.h): 1 is a car's. `fuel` off: it runs on
    // nothing (the bicycle).
    float fuelRate = 1.0F;
    bool fuel = true;
    // `fuel_type`: "coolant" or "oil" burns the player's item from a tank of fuel::kTank units instead of a fusion core;
    // "Plugin|ID" (`fuelItem`, kItem) burns that item, one a full tank.
    fuel::Type fuelType = fuel::Type::kCore;
    std::optional<FormKey> fuelItem;
    // `build_class` (BuildClass; absent or unknown: none, so only the armed and fusion-core perks apply).
    BuildClass buildClass = BuildClass::kNone;
    // `armored`: an armoured hull (tanks, APCs): its class's Blacksmith rank is asked as Armorer instead.
    bool armored = false;
    // `pedal_fallback`: with its fuel spent the rider pedals it (a gas bicycle): no engine sound, no burn, the engine's
    // torque (through the same gearing) and the top speed these. None: an empty tank leaves the pedal only its brake.
    struct PedalFallback {
        float maxTorque = 0, topSpeedKmh = 0;
    };
    std::optional<PedalFallback> pedalFallback;
    Rider rider;
    std::vector<TrackPart> tracks;
    std::vector<Chain> chains;
    // Turns on the spot at this rate (degrees a second at full lock) when stopped with no pedal: a tracked vehicle.
    float pivotDegPerS = 0;
    // Skid steering, driving too (SkidYawRate): its wheels stay straight and the steering slows the inner track.
    bool skidSteer = false;
    Lift lift;
    Hook hook;
    // Flown with PlaneRules.h on top of the Havok vehicle, which only taxis it.
    bool plane = false;
    // The airframe's axes in the model's frame (`plane.trim`): a model parked nose-up and banked is flown level.
    Basis airframe;
    LandingGear landingGear;
    // A plane's flaps (`deg` down), and its ailerons and rudders (`deg` at full right) and elevators (`deg` at full nose
    // up), hinged as gear parts are. A part in several turns by them all.
    LandingGear flaps, ailerons, elevators, rudders;
    PlaneFlight flight;
    JetFlames flames;
    Propeller propeller;
    std::optional<Boat> boat;
    std::optional<Hover> hover;
    std::optional<Rotorcraft> rotor;
    std::optional<Airship> airship;
    std::optional<Docking> dock;
    std::vector<Wheel> wheels;
    std::vector<Link> links;
    std::vector<Seat> seats;
    // It has room out of sight (a van's cargo space, a tank's hull, a ship's cabins): companions left without a seat
    // ride hidden.
    bool back = false;
    // The weapon switch steps through them in this order; the first is selected on getting in.
    std::vector<Weapon> weapons;
    std::vector<DoorGun> gunners;
    Physics physics;
    Turret turret;
    std::map<std::string, Sound> sounds;
    Effects fx;
    std::vector<Dust> dust;
    // `skid`: whether its skids leave tyre marks (SkidRules.h Marks), and their width (game units; none = the tyre's).
    bool skidMarks = true;
    std::optional<float> skidMarkWidth;
    // Passenger bark event -> DIAL topic.
    std::map<std::string, FormKey> barks;
    // Rover abilities a car does not have: forward and vertical boost, the survey pulse.
    bool boost = false, survey = false;
    BoostTuning boostTuning;
    Reorient reorient;
    // How far the front-wheel hop lifts the front axle (metres, `hop_height`; HopRules.h); 0: it does not hop.
    float hopHeight = 0.3F;
    // Off for a vehicle with no interior to look out of: it is driven from the chase view only.
    bool firstPerson = true;
    // The driver is hidden while seated (default: when there is no first person, the seat being inside the hull).
    bool hideDriver = false;
    // A node under the NIF root, at its origin, that everything drawn hangs under: a two-wheeler leans into its
    // turns by it, rider and all. The chassis body itself stays upright.
    std::string leanNode;
    // How far behind the driver the chase view starts (game units).
    float chaseDistance = 650.0F;
    // Water this far above the origin (game units) floods it (FloodDepth): where its engine breathes. None = half
    // its height.
    std::optional<float> floodDepth;
    // Moves the first-person camera from the engine's spot above the seat marker (chassis axes, game units): to the
    // seated driver's head, 14 ahead of the shoulders the arms reach the steering from. Behind them the view looks
    // down at the arm meshes' open shoulder ends.
    Vec3 firstPersonEye;
    // Degrees the fixed camera looks down at rest, for controls too low to show in a level view.
    float firstPersonPitch = 0;
    // A trailer the plugin places behind it and hitches (TrailerRules.h); none for most.
    std::shared_ptr<const Trailer> trailer;
    // The weight its trunk holds (GarageRules.h); 0: no trunk.
    float trunk = 0;
    // The share of its riders' damage it takes on its own health (SplitRiderDamage): 1 an enclosed cab, less for an
    // open seat. Absent: kTwoWheelerArmor on a two-wheeler (`lean_node`), else 1.
    float armor = 1.0F;
    // The paint jobs Customize offers, its own first; fewer than two: no choice.
    std::vector<Paint> paints;
    WheelCollide wheelCollide = WheelCollide::kSetting;
    std::optional<Interior> interior;
};

// A towed vehicle: its own base form (an activator with a chassis body), its own Havok vehicle (wheels and physics,
// no engine of its own), joined to the truck's chassis by a ball joint from `hitch` (truck frame) to `kingpin` (its
// frame), game units; `axle` (its frame) is the middle of its wheels, where it stands on its tyres. With `dog` (its
// frame, where a dog's origin goes) it is a dog cart: there only while a dog companion rides in it or follows (FateOf).
struct Trailer {
    FormKey form;
    Vec3 hitch, kingpin, axle;
    Config vehicle;
    std::optional<Vec3> dog;
};

struct VehicleData {
    std::map<FormKey, Config> vehicles;
    // A catalog's top-level `paints`: paint jobs for a vehicle another catalog ships (an add-on's skins).
    std::map<FormKey, std::vector<Paint>> extraPaints;
    std::size_t skipped = 0;
};

namespace detail {
using Json = nlohmann::json;

inline void Read(const Json& j, const char* key, float& out)
{
    if (const auto it = j.find(key); it != j.end() && it->is_number()) out = it->get<float>();
}
inline void Read(const Json& j, const char* key, bool& out)
{
    if (const auto it = j.find(key); it != j.end() && it->is_boolean()) out = it->get<bool>();
}
inline void Read(const Json& j, const char* key, std::string& out)
{
    if (const auto it = j.find(key); it != j.end() && it->is_string()) out = it->get<std::string>();
}
inline void Read(const Json& j, const char* key, Vec3& out)
{
    const auto it = j.find(key);
    if (it == j.end() || !it->is_array() || it->size() != 3) return;
    for (const auto& v : *it) if (!v.is_number()) return;
    out = {(*it)[0].get<float>(), (*it)[1].get<float>(), (*it)[2].get<float>()};
}
inline const Json& Group(const Json& j, const char* key)
{
    static const Json empty = Json::object();
    const auto it = j.find(key);
    return it != j.end() && it->is_object() ? *it : empty;
}

inline void ReadFlames(const Json& flames, JetFlames& out)
{
    Read(flames, "model", out.model);
    Read(flames, "node", out.node);
    Read(flames, "size", out.size);
    if (const auto it = flames.find("nozzles"); it != flames.end() && it->is_array() && !out.model.empty() && !out.node.empty()) {
        for (const auto& row : *it) {
            if (row.is_array() && row.size() == 3 && std::ranges::all_of(row, [](const Json& n) { return n.is_number(); }))
                out.nozzles.push_back({row[0].get<float>(), row[1].get<float>(), row[2].get<float>()});
        }
    }
}

// The wheel/suspension/brake groups give every wheel's defaults; a wheel entry overrides any of their keys.
inline std::optional<Wheel> ParseWheel(const Json& entry, const Json& shared)
{
    if (!entry.is_object()) return std::nullopt;
    Json w = shared;
    w.update(entry);
    Wheel out;
    Read(w, "node", out.node);
    Read(w, "ik_driver", out.ikDriver);
    const auto axle = w.find("axle");
    if (out.node.empty() || axle == w.end() || !axle->is_number_integer() || (*axle != 0 && *axle != 1)) return std::nullopt;
    out.axle = static_cast<std::int8_t>(axle->get<int>());
    bool steers = false, counterSteers = false;
    Read(w, "steers", steers);
    Read(w, "counter_steers", counterSteers);
    out.steerRatio = steers ? 1.0F : counterSteers ? -1.0F : 0.0F;
    Read(w, "steer_ratio", out.steerRatio);
    Read(w, "handbrake", out.handbrake);
    Read(w, "radius", out.radius);
    Read(w, "width", out.width);
    Read(w, "mass", out.mass);
    Read(w, "friction", out.friction);
    out.maxFriction = out.friction * 2.0F;
    Read(w, "viscosity_friction", out.viscosityFriction);
    Read(w, "max_friction", out.maxFriction);
    Read(w, "slip_angle", out.slipAngle);
    Read(w, "force_feedback_multiplier", out.forceFeedbackMultiplier);
    Read(w, "max_contact_body_acceleration", out.maxContactBodyAcceleration);
    Read(w, "suspension_length", out.suspensionLength);
    // A converted Starfield wheel gives VCCD's UpOffset instead: its hardpoint sits the suspension length plus that
    // (negative) offset above the wheel the model draws, so the offset is the sag.
    float hardpointUpOffset = 0.0F;
    Read(w, "hardpoint_up_offset", hardpointUpOffset);
    out.suspensionSag = -hardpointUpOffset;
    Read(w, "suspension_sag", out.suspensionSag);
    Read(w, "track_offset", out.trackOffset);
    Read(w, "ahead_offset", out.aheadOffset);
    Read(w, "suspension_strength", out.suspensionStrength);
    Read(w, "damping_compression", out.dampingCompression);
    Read(w, "damping_relaxation", out.dampingRelaxation);
    Read(w, "max_braking_torque", out.maxBrakingTorque);
    Read(w, "min_pedal_input_to_block", out.minPedalInputToBlock);
    Read(w, "torque_ratio", out.torqueRatio);
    Read(w, "driven", out.driven);
    if (!out.driven) out.torqueRatio = 0.0F;
    // The spring's strength divides the bump stop's reading; a negative sag puts the arch stop past full droop (WheelLift).
    if (out.radius <= 0 || out.mass <= 0 || out.suspensionLength <= 0 || out.suspensionStrength <= 0 || out.suspensionSag < 0) return std::nullopt;
    return out;
}

inline std::optional<FormKey> Key(const Json& j, const char* key)
{
    const auto it = j.find(key);
    return it != j.end() && it->is_string() ? ParseKey(it->get<std::string>()) : std::nullopt;
}

inline std::vector<Paint> ParsePaints(const Json& paints)
{
    std::vector<Paint> out;
    if (!paints.is_array()) return out;
    for (const auto& p : paints) {
        if (!p.is_object()) continue;
        Paint paint;
        Read(p, "name", paint.name);
        paint.swap = Key(p, "swap");
        Read(p, "vehicle_name", paint.vehicleName);
        // A misspelt swap would pass for the model's own look.
        if (!paint.name.empty() && (paint.swap || !p.contains("swap"))) out.push_back(std::move(paint));
    }
    return out;
}

inline Weapon ParseWeapon(FormKey form, const Json& j)
{
    Weapon out{std::move(form)};
    Read(j, "name", out.name);
    Read(j, "recharge_seconds", out.rechargeSeconds);
    Read(j, "shots_per_charge", out.shotsPerCharge);
    out.fireSound = Key(j, "fire_sndr");
    out.ammo = Key(j, "ammo");
    out.projectile = Key(j, "projectile");
    Read(j, "drop", out.drop);
    std::string side;
    Read(j, "broadside", side);
    if (side == "port") out.broadside = Side::kPort;
    else if (side == "starboard") out.broadside = Side::kStarboard;
    Read(j, "ripple_seconds", out.rippleSeconds);
    out.rippleSeconds = std::max(0.0F, out.rippleSeconds);
    if (const auto aim = j.find("aim"); aim != j.end() && aim->is_object()) {
        Read(*aim, "yaw_deg", out.arc.yaw);
        if (const auto pitch = aim->find("pitch_deg"); pitch != aim->end() && pitch->is_array() && pitch->size() == 2 &&
            (*pitch)[0].is_number() && (*pitch)[1].is_number())
            out.arc.down = (*pitch)[0].get<float>(), out.arc.up = (*pitch)[1].get<float>();
        if (out.arc.yaw < 0 || out.arc.yaw > 180 || out.arc.down > out.arc.up) out.arc = {};
    }
    if (out.rechargeSeconds <= 0) out.rechargeSeconds = 2.0F;
    if (out.shotsPerCharge < 1) out.shotsPerCharge = 10.0F;
    // An entry is the muzzle node's name, or {node, recoil, travel}; one without a node is dropped.
    if (const auto it = j.find("muzzles"); it != j.end() && it->is_array())
        for (const auto& entry : *it) {
            Muzzle muzzle;
            if (entry.is_string()) {
                muzzle.node = entry.get<std::string>();
            } else if (entry.is_object()) {
                Read(entry, "node", muzzle.node);
                Read(entry, "recoil", muzzle.recoil);
                Read(entry, "travel", muzzle.travel);
                muzzle.travel = std::max(0.0F, muzzle.travel);
            }
            if (!muzzle.node.empty()) out.muzzles.push_back(std::move(muzzle));
        }
    return out;
}

// `weapons`, else the single `weapon` with its meter and sound in `turret` (the REV-8's converted form). An entry
// without a WEAP is dropped.
inline void ParseWeapons(const Json& v, Config& out)
{
    if (const auto list = v.find("weapons"); list != v.end() && list->is_array()) {
        for (const auto& entry : *list)
            if (const auto form = entry.is_object() ? Key(entry, "weapon") : std::nullopt) out.weapons.push_back(ParseWeapon(*form, entry));
    } else if (const auto form = Key(v, "weapon")) {
        out.weapons.push_back(ParseWeapon(*form, Group(v, "turret")));
    }
}

// `gunners`: an entry without a WEAP, a muzzle, its turning nodes or both grips is dropped.
inline void ParseGunners(const Json& v, Config& out)
{
    const auto list = v.find("gunners");
    if (list == v.end() || !list->is_array()) return;
    for (const auto& entry : *list) {
        const auto form = entry.is_object() ? Key(entry, "weapon") : std::nullopt;
        if (!form) continue;
        DoorGun gun{ParseWeapon(*form, entry)};
        Read(entry, "yaw_node", gun.yaw);
        Read(entry, "tilt_node", gun.tilt);
        Read(entry, "barrel_node", gun.barrel);
        Read(entry, "facing_deg", gun.facingDeg);
        Read(entry, "range", gun.range);
        Read(entry, "left_grip", gun.grips[0]);
        Read(entry, "right_grip", gun.grips[1]);
        Read(entry, "grip_radius", gun.gripRadius);
        Read(entry, "stand", gun.stand);
        Read(entry, "floor", gun.floor);
        if (!gun.weapon.muzzles.empty() && !gun.yaw.empty() && !gun.tilt.empty() && entry.contains("left_grip") && entry.contains("right_grip"))
            out.gunners.push_back(std::move(gun));
    }
}

// Optional presentation data: anything missing or malformed leaves that feature off, never the vehicle.
// A plane's or a rotorcraft's `gear`: its legs fold over `seconds` (default 3) and hide once up.
inline LandingGear ParseGear(const Json& gear)
{
    LandingGear out;
    Read(gear, "seconds", out.seconds);
    if (out.seconds <= 0) out.seconds = 3.0F;
    if (const auto it = gear.find("parts"); it != gear.end() && it->is_array()) {
        for (const auto& row : *it) {
            if (!row.is_object()) continue;
            GearPart part;
            Read(row, "node", part.node);
            Read(row, "axis", part.axis);
            Read(row, "deg", part.deg);
            Read(row, "closes", part.closes);
            if (const auto keys = row.find("keys"); keys != row.end() && keys->is_array())
                for (const auto& k : *keys) {
                    if (!k.is_array() || k.size() != 8 || !std::ranges::all_of(k, [](const auto& n) { return n.is_number(); })) continue;
                    const auto n = [&](std::size_t i) { return k[i].template get<float>(); };
                    part.keys.push_back({n(0), {n(1), n(2), n(3), n(4)}, {n(5), n(6), n(7)}});
                }
            std::ranges::stable_sort(part.keys, {}, &GearPart::Key::at);
            // No axis to turn about: the part only hides.
            if (part.axis.Length() < 1e-3F) part.deg = 0;
            if (!part.node.empty()) out.parts.push_back(std::move(part));
        }
    }
    return out;
}

// A plane's `propeller` or a boat's `propeller_spin`: none without a node, an axis or a positive rpm.
inline Propeller ParsePropeller(const Json& group)
{
    Propeller out;
    std::string node;
    Read(group, "node", node);
    if (!node.empty()) out.nodes.push_back(node);
    if (const auto it = group.find("nodes"); it != group.end() && it->is_array())
        for (const auto& name : *it)
            if (name.is_string() && !name.get<std::string>().empty()) out.nodes.push_back(name.get<std::string>());
    Read(group, "axis", out.axis);
    Read(group, "rpm", out.rpm);
    if (out.axis.Length() < 1e-3F || out.rpm <= 0) return {};
    return out;
}

inline void ParseExtras(const Json& v, Config& out)
{
    Read(v, "boost", out.boost);
    if (const auto it = v.find("boost_tuning"); it != v.end() && it->is_object()) {
        auto& t = out.boostTuning;
        Read(*it, "vertical_force", t.verticalForce);
        Read(*it, "forward_force", t.forwardForce);
        Read(*it, "forward_max_speed", t.forwardMaxSpeed);
        Read(*it, "forward_seconds", t.forwardSeconds);
        Read(*it, "vertical_seconds", t.verticalSeconds);
        Read(*it, "recharge_delay", t.rechargeDelay);
        Read(*it, "recharge_seconds", t.rechargeSeconds);
        if (t.forwardSeconds <= 0 || t.verticalSeconds <= 0) out.boostTuning = {};
    }
    if (const auto it = v.find("reorient"); it != v.end() && it->is_object()) {
        auto& r = out.reorient;
        Read(*it, "strength", r.strength);
        Read(*it, "damping", r.damping);
        r = {std::max(0.0F, r.strength), std::max(0.0F, r.damping)};
    }
    Read(v, "hop_height", out.hopHeight);
    out.hopHeight = std::max(0.0F, out.hopHeight);
    Read(v, "survey", out.survey);
    Read(v, "first_person", out.firstPerson);
    out.hideDriver = !out.firstPerson;
    Read(v, "hide_driver", out.hideDriver);
    Read(v, "pivot_deg_per_s", out.pivotDegPerS);
    Read(v, "skid_steer", out.skidSteer);
    Read(v, "first_person_eye", out.firstPersonEye);
    Read(v, "first_person_pitch", out.firstPersonPitch);
    Read(v, "lean_node", out.leanNode);
    Read(v, "chase_distance", out.chaseDistance);
    if (const auto trunk = v.find("trunk"); trunk != v.end() && trunk->is_number() && trunk->get<double>() > 0.0)
        out.trunk = static_cast<float>(std::min(trunk->get<double>(), 1e6));
    out.armor = out.leanNode.empty() ? 1.0F : kTwoWheelerArmor;
    if (const auto armor = v.find("armor"); armor != v.end() && armor->is_number() && armor->get<double>() >= 0.0 && armor->get<double>() <= 1.0)
        out.armor = static_cast<float>(armor->get<double>());
    if (const auto paints = v.find("paints"); paints != v.end()) out.paints = ParsePaints(*paints);
    if (const auto flood = v.find("flood_depth"); flood != v.end() && flood->is_number() && flood->get<double>() > 0.0)
        out.floodDepth = flood->get<float>();
    if (const auto health = v.find("health"); health != v.end() && health->is_number() && health->get<double>() >= 1.0)
        out.health = static_cast<std::uint32_t>(std::min(health->get<double>(), 1e9));
    if (const auto explosion = Key(v, "explosion")) out.explosion = *explosion;
    out.wreck = Key(v, "wreck");
    out.wreckLoot = Key(v, "wreck_loot");
    const auto keys = [&](const char* name, std::vector<FormKey>& into) {
        if (const auto list = v.find(name); list != v.end() && list->is_array())
            for (const auto& entry : *list)
                if (const auto key = entry.is_string() ? ParseKey(entry.get<std::string>()) : std::nullopt) into.push_back(*key);
    };
    keys("hulks", out.hulks);
    keys("kept_wrecks", out.keptWrecks);
    const auto items = [&](const char* group, std::vector<std::pair<FormKey, std::uint32_t>>& into) {
        for (const auto& [item, count] : Group(v, group).items())
            if (const auto key = ParseKey(item); key && count.is_number() && count.get<double>() >= 1.0)
                into.emplace_back(*key, static_cast<std::uint32_t>(std::min(count.get<double>(), 1e6)));
    };
    items("restore_items", out.restoreItems);
    items("dock_build", out.dockBuild);
    Read(v, "dock_build_name", out.dockBuildName);
    if (const auto& bill = Group(v, "repair"); !bill.empty()) {
        repair::Bill parsed{};
        for (std::size_t i = 0; i < repair::kParts; ++i)
            if (const auto it = bill.find(std::string(repair::kPartNames[i])); it != bill.end() && it->is_number() && it->get<double>() >= 0.0)
                parsed[i] = static_cast<std::uint32_t>(std::min(it->get<double>(), 1e6));
        out.repairBill = parsed;
    }
    if (const auto rate = v.find("fuel_rate"); rate != v.end() && rate->is_number() && rate->get<double>() > 0.0)
        out.fuelRate = static_cast<float>(std::min(rate->get<double>(), 100.0));
    Read(v, "fuel", out.fuel);
    Read(v, "armored", out.armored);
    if (const auto type = v.find("fuel_type"); type != v.end() && type->is_string()) {
        out.fuelItem = ParseKey(type->get<std::string>());
        out.fuelType = out.fuelItem ? fuel::Type::kItem : fuel::ParseType(type->get<std::string>());
    }
    if (const auto cls = v.find("build_class"); cls != v.end() && cls->is_string()) out.buildClass = ParseBuildClass(cls->get<std::string>());
    if (const auto& pedal = Group(v, "pedal_fallback"); !pedal.empty()) {
        Config::PedalFallback p;
        Read(pedal, "max_torque", p.maxTorque);
        Read(pedal, "top_speed_kmh", p.topSpeedKmh);
        if (p.maxTorque > 0 && p.topSpeedKmh > 0) out.pedalFallback = p;
    }
    if (const auto rider = v.find("rider"); rider != v.end() && rider->is_object()) {
        out.rider.posed = true;
        Read(*rider, "lean_deg_per_g", out.rider.leanDegPerG);
        Read(*rider, "looseness", out.rider.looseness);
        out.rider.looseness = std::clamp(out.rider.looseness, 0.0F, 1.0F);
        Read(*rider, "arm_reach", out.rider.armReach);
        out.rider.armReach = std::clamp(out.rider.armReach, 0.8F, 0.99F);
        if (const auto roof = rider->find("roof"); roof != rider->end() && roof->is_number()) out.rider.roof = roof->get<float>();
        const auto& steering = Group(*rider, "steering");
        Read(steering, "node", out.rider.steeringNode);
        Read(steering, "axis", out.rider.steeringAxis);
        Read(steering, "turn_deg", out.rider.steeringTurnDeg);
        Read(steering, "pitch_deg", out.rider.steeringPitchDeg);
        Read(steering, "left_hand", out.rider.hands[0]);
        Read(steering, "right_hand", out.rider.hands[1]);
        Read(steering, "left_grip", out.rider.grips[0]);
        Read(steering, "right_grip", out.rider.grips[1]);
        Read(steering, "grip_radius", out.rider.gripRadius);
        // No axis to turn about: the hands stay the animation's.
        if (out.rider.steeringAxis.Length() < 1e-3F) out.rider.steeringNode.clear();
        const auto& pedals = Group(*rider, "pedals");
        Rider::Pedals p;
        Read(pedals, "crank", p.crank);
        Read(pedals, "left", p.pedals[0]);
        Read(pedals, "right", p.pedals[1]);
        Read(pedals, "metres_per_turn", p.metresPerTurn);
        if (!p.crank.empty() && !p.pedals[0].empty() && !p.pedals[1].empty() && p.metresPerTurn > 0) out.rider.pedals = p;
        const auto& feet = Group(*rider, "feet");
        constexpr float kUnset = std::numeric_limits<float>::quiet_NaN();
        std::array<Vec3, 2> pegs{Vec3{kUnset, kUnset, kUnset}, Vec3{kUnset, kUnset, kUnset}};
        Read(feet, "left", pegs[0]);
        Read(feet, "right", pegs[1]);
        if (!std::isnan(pegs[0].x) && !std::isnan(pegs[1].x)) out.rider.feet = pegs;
        const auto& oars = Group(*rider, "oars");
        Rider::Oars o;
        Read(oars, "left", o.nodes[0]);
        Read(oars, "right", o.nodes[1]);
        Read(oars, "handle", o.handle);
        Read(oars, "grip_radius", o.gripRadius);
        Read(oars, "catch_deg", o.catchDeg);
        Read(oars, "finish_deg", o.finishDeg);
        Read(oars, "dip_deg", o.dipDeg);
        Read(oars, "lift_deg", o.liftDeg);
        Read(oars, "feather_deg", o.featherDeg);
        Read(oars, "min_strokes_per_min", o.strokesPerMin[0]);
        Read(oars, "max_strokes_per_min", o.strokesPerMin[1]);
        Read(oars, "lean_deg", o.leanDeg);
        if (!o.nodes[0].empty() && !o.nodes[1].empty()) out.rider.oars = o;
        const auto& paddle = Group(*rider, "paddle");
        Rider::Paddle pd;
        Read(paddle, "node", pd.node);
        Read(paddle, "centre", pd.centre);
        Read(paddle, "hands", pd.hands);
        Read(paddle, "blade", pd.blade);
        Read(paddle, "grip_radius", pd.gripRadius);
        Read(paddle, "shift", pd.shift);
        Read(paddle, "ahead", pd.ahead);
        Read(paddle, "sweep_deg", pd.sweepDeg);
        Read(paddle, "dip_deg", pd.dipDeg);
        Read(paddle, "twist_deg", pd.twistDeg);
        Read(paddle, "lean_deg", pd.leanDeg);
        Read(paddle, "min_strokes_per_min", pd.strokesPerMin[0]);
        Read(paddle, "max_strokes_per_min", pd.strokesPerMin[1]);
        if (!pd.node.empty()) out.rider.paddle = pd;
    }
    const auto& turret = Group(v, "turret");
    Read(turret, "model", out.turret.model);
    Read(turret, "muzzle_node", out.turret.muzzleNode);
    Read(turret, "offset", out.turret.offset);
    Read(turret, "pitch", out.turret.pitchDeg);
    Read(turret, "yaw", out.turret.yawDeg);
    Read(turret, "roll", out.turret.rollDeg);
    Read(turret, "scale", out.turret.scale);
    if (out.turret.scale <= 0) out.turret.scale = 1.0F;
    Read(turret, "yaw_deg_per_s", out.turret.yawDegPerS);
    Read(turret, "pitch_deg_per_s", out.turret.pitchDegPerS);
    Read(turret, "carries_driver", out.turret.carriesDriver);
    if (out.turret.yawDegPerS <= 0) out.turret.yawDegPerS = Turret{}.yawDegPerS;
    if (out.turret.pitchDegPerS < 0) out.turret.pitchDegPerS = Turret{}.pitchDegPerS;
    for (const auto& [name, entry] : Group(v, "sounds").items()) {
        if (!entry.is_object()) continue;
        Sound sound{Key(entry, "start_sndr"), Key(entry, "stop_sndr"), {}, {}, {}, {}};
        Read(entry, "rtpc", sound.rtpc);
        float after = -1;
        Read(entry, "loops_after", after);
        if (after >= 0) sound.loopsAfter = after;
        const auto pair = [&entry](const char* key) -> std::optional<std::array<float, 2>> {
            const auto it = entry.find(key);
            if (it == entry.end() || !it->is_array() || it->size() != 2 || !(*it)[0].is_number() || !(*it)[1].is_number()) return std::nullopt;
            return std::array{(*it)[0].get<float>(), (*it)[1].get<float>()};
        };
        sound.throttleDb = pair("throttle_db");
        sound.pitch = pair("pitch");
        if (sound.start || sound.stop) out.sounds[name] = std::move(sound);
    }
    const auto& fx = Group(v, "fx");
    out.fx.headlight = Key(fx, "headlight");
    const auto& lamps = Group(fx, "lamps");
    if (const auto it = lamps.find("at"); it != lamps.end() && it->is_array())
        for (const auto& row : *it)
            if (row.is_array() && row.size() == 3 && row[0].is_number() && row[1].is_number() && row[2].is_number())
                out.fx.lamps.at.push_back({row[0].get<float>(), row[1].get<float>(), row[2].get<float>()});
    out.fx.boost = Key(fx, "boost");
    out.fx.verticalBoost = Key(fx, "vertical_boost");
    for (const auto& [key, nodes] : {std::pair{"thrusters", &out.fx.thrusters}, std::pair{"vertical_thrusters", &out.fx.verticalThrusters}})
        if (const auto it = fx.find(key); it != fx.end() && it->is_array())
            for (const auto& node : *it) if (node.is_string()) nodes->push_back(node.get<std::string>());
    const auto& surfaces = Group(v, "surfaces");
    if (const auto it = surfaces.find("dust"); it != surfaces.end() && it->is_array()) {
        for (const auto& row : *it) {
            if (!row.is_object()) continue;
            Dust dust{{}, Key(row, "form")};
            Read(row, "pattern", dust.pattern);
            if (!dust.pattern.empty() && dust.form) out.dust.push_back(std::move(dust));
        }
    }
    const auto& skid = Group(v, "skid");
    Read(skid, "marks", out.skidMarks);
    if (const auto it = skid.find("width"); it != skid.end() && it->is_number() && it->get<float>() > 0) out.skidMarkWidth = it->get<float>();
    for (const auto& [event, topic] : Group(v, "barks").items())
        if (topic.is_string())
            if (const auto key = ParseKey(topic.get<std::string>())) out.barks[event] = *key;
    const auto wheelIndex = [&](const Json& name) -> std::optional<std::size_t> {
        const auto at = name.is_string() ? std::ranges::find(out.wheels, name.get<std::string>(), &Wheel::node) : out.wheels.end();
        if (at == out.wheels.end()) return std::nullopt;
        return static_cast<std::size_t>(at - out.wheels.begin());
    };
    if (const auto it = v.find("tracks"); it != v.end() && it->is_array()) {
        for (const auto& row : *it) {
            if (!row.is_object()) continue;
            TrackPart part;
            Read(row, "node", part.node);
            Read(row, "radius", part.radius);
            bool ok = !part.node.empty() && part.radius > 0;
            if (const auto w = row.find("wheels"); ok && w != row.end()) {
                ok = w->is_array() && (w->size() == 1 || w->size() == 2);
                if (ok)
                    for (const auto& name : *w) {
                        const auto wheel = wheelIndex(name);
                        ok = ok && wheel;
                        if (ok) part.wheels.push_back(*wheel);
                    }
            }
            if (ok) out.tracks.push_back(std::move(part));
        }
    }
    if (const auto it = v.find("chains"); it != v.end() && it->is_array()) {
        for (const auto& row : *it) {
            if (!row.is_object()) continue;
            Chain chain;
            float count = 0;
            Read(row, "node", chain.node);
            Read(row, "count", count);
            Read(row, "x", chain.x);
            Read(row, "hinged", chain.hinged);
            chain.count = static_cast<int>(count);
            bool ok = !chain.node.empty() && chain.count > 0 && chain.count < 100;
            if (const auto p = row.find("pulleys"); p != row.end() && p->is_array())
                for (const auto& at : *p) {
                    ok = ok && at.is_array() && (at.size() == 3 || at.size() == 4) && at[0].is_number() && at[1].is_number() && at[2].is_number();
                    const auto wheel = ok && at.size() == 4 ? wheelIndex(at[3]) : std::nullopt;
                    ok = ok && (at.size() == 3 || wheel);
                    if (ok) chain.pulleys.push_back({at[0].get<float>(), at[1].get<float>(), at[2].get<float>(), wheel ? static_cast<int>(*wheel) : -1});
                }
            const auto& w = chain.pulleys;
            ok = ok && w.size() >= 2 && w.front().y > w.back().y;
            for (std::size_t i = 0; ok && i < w.size(); ++i) {
                const auto& a = w[(i + w.size() - 1) % w.size()];
                ok = w[i].r > 0 && std::hypot(w[i].y - a.y, w[i].z - a.z) > std::abs(w[i].r - a.r);
            }
            if (ok) out.chains.push_back(std::move(chain));
        }
    }
    const auto& lift = Group(v, "lift");
    Read(lift, "node", out.lift.node);
    Read(lift, "level_node", out.lift.levelNode);
    Read(lift, "max_deg", out.lift.maxDeg);
    Read(lift, "seconds", out.lift.seconds);
    if (const auto it = lift.find("cylinders"); it != lift.end() && it->is_array()) {
        for (const auto& row : *it) {
            if (!row.is_object()) continue;
            LiftCylinder cylinder;
            Read(row, "node", cylinder.node);
            Read(row, "rod", cylinder.rod);
            Read(row, "attach", cylinder.attach);
            Read(row, "stretch", cylinder.stretch);
            if (!cylinder.node.empty()) out.lift.cylinders.push_back(std::move(cylinder));
        }
    }
    if (out.lift.maxDeg == 0 || out.lift.seconds <= 0) out.lift = {};
    const auto& hook = Group(v, "hook");
    Read(hook, "node", out.hook.node);
    Read(hook, "reach", out.hook.reach);
    Read(hook, "beam", out.hook.beam);
    if (out.hook.reach <= 0 || !out.weapons.empty()) out.hook = {};
    if (const auto it = v.find("links"); it != v.end() && it->is_array()) {
        static const std::map<std::string, LinkKind> kinds{{"arm", LinkKind::Arm}, {"steer", LinkKind::Steer}, {"strut", LinkKind::Strut},
                                                           {"axle", LinkKind::Axle}};
        for (const auto& row : *it) {
            if (!row.is_object()) continue;
            Link link;
            std::string kind;
            Read(row, "node", link.node);
            Read(row, "kind", kind);
            Read(row, "rod", link.rod);
            Read(row, "spring", link.spring);
            Read(row, "target", link.target);
            Read(row, "spring_length", link.springLength);
            if (row.contains("attach")) Read(row, "attach", link.attach.emplace());
            const auto found = kinds.find(kind);
            bool ok = !link.node.empty() && found != kinds.end();
            if (ok) link.kind = found->second;
            if (const auto w = row.find("wheels"); ok && w != row.end() && w->is_array())
                for (const auto& name : *w) {
                    const auto at = name.is_string() ? std::ranges::find(out.wheels, name.get<std::string>(), &Wheel::node) : out.wheels.end();
                    ok = ok && at != out.wheels.end();
                    if (ok) link.wheels.push_back(static_cast<std::size_t>(at - out.wheels.begin()));
                }
            ok = ok && !link.wheels.empty() && link.wheels.size() <= (link.kind == LinkKind::Axle ? 2U : 1U);
            if (ok) out.links.push_back(std::move(link));
        }
    }
    if (const auto plane = v.find("plane"); plane != v.end() && plane->is_object()) {
        out.plane = true;
        out.landingGear = ParseGear(Group(*plane, "gear"));
        out.flaps = ParseGear(Group(*plane, "flaps"));
        out.ailerons = ParseGear(Group(*plane, "ailerons"));
        out.elevators = ParseGear(Group(*plane, "elevators"));
        out.rudders = ParseGear(Group(*plane, "rudders"));
        float trimPitch = 0, trimRoll = 0;
        const auto& trim = Group(*plane, "trim");
        Read(trim, "pitch_deg", trimPitch);
        Read(trim, "roll_deg", trimRoll);
        out.airframe = Compose(RotateX(trimPitch * std::numbers::pi_v<float> / 180.0F), RotateY(trimRoll * std::numbers::pi_v<float> / 180.0F));
        out.propeller = ParsePropeller(Group(*plane, "propeller"));
        // Speeds in km/h and rates in degrees a second, as the other catalog keys; one that makes no sense keeps the
        // default airframe's.
        const auto& flight = Group(*plane, "flight");
        PlaneFlight f;
        constexpr float kRad = std::numbers::pi_v<float> / 180.0F;
        float stallKmh = f.stallSpeed * 3.6F, topKmh = f.topSpeed * 3.6F, rollDeg = f.rollRate / kRad, pitchDeg = f.pitchRate / kRad;
        Read(flight, "stall_kmh", stallKmh);
        Read(flight, "top_speed_kmh", topKmh);
        Read(flight, "thrust", f.thrust);
        Read(flight, "roll_deg_per_s", rollDeg);
        Read(flight, "pitch_deg_per_s", pitchDeg);
        f = {stallKmh / 3.6F, topKmh / 3.6F, f.thrust, rollDeg * kRad, pitchDeg * kRad};
        if (f.stallSpeed > 0 && f.topSpeed > f.stallSpeed && f.thrust > 0 && f.rollRate > 0 && f.pitchRate > 0) out.flight = f;
        ReadFlames(Group(*plane, "flames"), out.flames);
    }
    // A ground vehicle's exhaust flames (`flames` beside `wheels`), lit by the accelerator.
    if (out.flames.nozzles.empty()) ReadFlames(Group(v, "flames"), out.flames);
}

inline Physics ParsePhysics(const Json& j)
{
    Physics p;
    const auto& chassis = Group(j, "chassis");
    Read(chassis, "mass", p.mass);
    Read(chassis, "gravity", p.gravity);
    Read(chassis, "unit_inertia_yaw", p.unitInertiaYaw);
    Read(chassis, "unit_inertia_roll", p.unitInertiaRoll);
    Read(chassis, "unit_inertia_pitch", p.unitInertiaPitch);
    Read(chassis, "torque_roll_factor", p.torqueRollFactor);
    Read(chassis, "torque_pitch_factor", p.torquePitchFactor);
    Read(chassis, "torque_yaw_factor", p.torqueYawFactor);
    Read(chassis, "extra_torque_factor", p.extraTorqueFactor);
    Read(chassis, "friction_equalizer", p.frictionEqualizer);
    Read(chassis, "normal_clipping_angle_cos", p.normalClippingAngleCos);
    Read(chassis, "max_friction_solver_mass_ratio", p.maxFrictionSolverMassRatio);
    Read(chassis, "max_velocity_for_positional_friction", p.maxVelocityForPositionalFriction);
    const auto& input = Group(j, "driver_input");
    Read(input, "slope_change_point_x", p.slopeChangePointX);
    Read(input, "initial_slope", p.initialSlope);
    Read(input, "dead_zone", p.deadZone);
    Read(input, "auto_reverse", p.autoReverse);
    Read(input, "steer_seconds", p.steerSeconds);
    const auto& steering = Group(j, "steering");
    Read(steering, "max_steering_angle_deg", p.maxSteeringAngleDeg);
    Read(steering, "max_speed_full_steering_angle_kmh", p.maxSpeedFullSteeringAngleKmh);
    Read(steering, "shown_steering_angle_deg", p.shownSteeringAngleDeg);
    const auto& engine = Group(j, "engine");
    Read(engine, "min_rpm", p.minRpm);
    Read(engine, "opt_rpm", p.optRpm);
    Read(engine, "max_rpm", p.maxRpm);
    Read(engine, "max_torque", p.maxTorque);
    Read(engine, "torque_factor_at_min_rpm", p.torqueFactorAtMinRpm);
    Read(engine, "torque_factor_at_max_rpm", p.torqueFactorAtMaxRpm);
    Read(engine, "resistance_factor_at_min_rpm", p.resistanceFactorAtMinRpm);
    Read(engine, "resistance_factor_at_opt_rpm", p.resistanceFactorAtOptRpm);
    Read(engine, "resistance_factor_at_max_rpm", p.resistanceFactorAtMaxRpm);
    Read(engine, "clutch_slip_rpm", p.clutchSlipRpm);
    const auto& transmission = Group(j, "transmission");
    Read(transmission, "downshift_rpm", p.downshiftRpm);
    Read(transmission, "upshift_rpm", p.upshiftRpm);
    Read(transmission, "clutch_delay_time", p.clutchDelayTime);
    Read(transmission, "reverse_gear_ratio", p.reverseGearRatio);
    Read(transmission, "top_speed_kmh", p.topSpeedKmh);
    Read(transmission, "primary_transmission_ratio", p.primaryTransmissionRatio);
    if (const auto gears = transmission.find("gear_ratios"); gears != transmission.end() && gears->is_array() && !gears->empty()) {
        std::vector<float> ratios;
        for (const auto& g : *gears) if (g.is_number() && g.get<float>() > 0) ratios.push_back(g.get<float>());
        if (ratios.size() == gears->size()) p.gearRatios = std::move(ratios);
    }
    Read(Group(j, "brake"), "wheels_min_time_to_block", p.wheelsMinTimeToBlock);
    const auto& aero = Group(j, "aerodynamics");
    Read(aero, "air_density", p.airDensity);
    Read(aero, "frontal_area", p.frontalArea);
    Read(aero, "drag_coefficient", p.dragCoefficient);
    Read(aero, "lift_coefficient", p.liftCoefficient);
    Read(aero, "extra_gravity", p.extraGravity);
    const auto& damper = Group(j, "velocity_damper");
    Read(damper, "normal_spin_damping", p.normalSpinDamping);
    Read(damper, "collision_spin_damping", p.collisionSpinDamping);
    Read(damper, "collision_threshold", p.collisionThreshold);
    return p;
}

// What the drive divides by or sizes from, which a hand-written catalog may get wrong: Havok's steering curve at full
// stick (and SteeringCurve's) divides by 1 - slope_change_point_x, a boat's spin by the unit inertias, the primary
// transmission ratio by the top speed when none is given; the instance holds kMaxGears ratios.
inline bool PhysicsUsable(const Physics& p)
{
    return p.mass > 0 && p.slopeChangePointX != 1.0F && p.unitInertiaYaw > 0 && p.unitInertiaRoll > 0 && p.unitInertiaPitch > 0 &&
           (p.primaryTransmissionRatio > 0 || p.topSpeedKmh > 0) && p.gearRatios.size() <= kMaxGears;
}

inline std::optional<Config> ParseVehicle(const Json& v)
{
    if (!v.is_object()) return std::nullopt;
    Config out;
    Read(v, "editor_id", out.editorId);
    if (const auto airship = v.find("airship"); airship != v.end()) {
        // Nothing else may write its motion, and it has no wheels to drive on.
        if (!airship->is_object() || v.contains("wheels") || v.contains("boat") || v.contains("hover") || v.contains("rotor") || v.contains("plane"))
            return std::nullopt;
        Airship a;
        constexpr float kDeg = std::numbers::pi_v<float> / 180.0F;
        float cruiseKmh = a.cruise * 3.6F, boostKmh = 0, turnDeg = a.yawRate / kDeg, turnAccelDeg = a.yawAccel / kDeg;
        Read(*airship, "cruise_kmh", cruiseKmh);
        Read(*airship, "boost_kmh", boostKmh);
        Read(*airship, "accel", a.accel);
        Read(*airship, "climb", a.climb);
        Read(*airship, "sink", a.sink);
        Read(*airship, "vertical", a.vertical);
        Read(*airship, "turn_deg_per_s", turnDeg);
        Read(*airship, "turn_accel_deg_per_s2", turnAccelDeg);
        Read(*airship, "hull_min", a.hullMin);
        Read(*airship, "hull_max", a.hullMax);
        Read(*airship, "exit", a.exit);
        a.cruise = cruiseKmh / 3.6F, a.boost = boostKmh / 3.6F, a.yawRate = turnDeg * kDeg, a.yawAccel = turnAccelDeg * kDeg;
        const auto turning = [](const Json& group, std::vector<Rotor>& into) {
            if (const auto it = group.find("nodes"); it != group.end() && it->is_array())
                for (const auto& row : *it) {
                    Rotor one;
                    if (row.is_object()) {
                        Read(row, "node", one.node);
                        Read(row, "axis", one.axis);
                    }
                    if (!one.node.empty() && one.axis.Length() > 1e-3F) into.push_back(std::move(one));
                }
        };
        const auto& props = Group(*airship, "props");
        Read(props, "rpm", a.rpm);
        turning(props, a.props);
        const auto& jets = Group(*airship, "jets");
        Read(jets, "ahead_deg", a.jetDeg);
        turning(jets, a.jets);
        if (const auto it = airship->find("spotlights"); it != airship->end() && it->is_array())
            for (const auto& name : *it)
                if (name.is_string()) a.spotlights.push_back(name.get<std::string>());
        const auto spot = [&](const Json& in, const char* key) -> std::optional<Spot> {
            const auto it = in.is_object() ? in.find(key) : in.end();
            if (it == in.end() || !it->is_array() || it->size() != 4 || !std::ranges::all_of(*it, [](const Json& n) { return n.is_number(); }))
                return std::nullopt;
            return Spot{{(*it)[0].get<float>(), (*it)[1].get<float>(), (*it)[2].get<float>()}, (*it)[3].get<float>() * kDeg};
        };
        if (const auto docks = airship->find("docks"); docks != airship->end() && docks->is_array())
            for (const auto& row : *docks) {
                const auto at = spot(row, "at");
                if (!at) return std::nullopt;
                Dock one{*at};
                Read(row, "exit", one.exit);
                if (const auto arm = row.find("arm"); arm != row.end() && arm->is_array())
                    for (const auto& part : *arm) {
                        if (!part.is_object()) continue;
                        ArmJoint joint;
                        Read(part, "node", joint.node);
                        Read(part, "axis", joint.axis);
                        Read(part, "deg", joint.deg);
                        if (!joint.node.empty() && joint.axis.Length() > 1e-3F) one.arm.push_back(std::move(joint));
                    }
                a.docks.push_back(std::move(one));
            }
        if (const auto home = airship->find("home"); home != airship->end()) {
            const auto door = spot(*home, "door"), deck = spot(*home, "deck"), arrival = spot(*home, "arrival");
            if (!door || !deck || !arrival) return std::nullopt;
            a.home = Home{*door, *deck, *arrival, spot(*home, "fore_door"), spot(*home, "fore_deck")};
            if (const auto fixtures = home->find("fixtures"); fixtures != home->end() && fixtures->is_array())
                for (const auto& row : *fixtures) {
                    std::string ref;
                    const auto at = spot(row, "at");
                    if (row.is_object()) Read(row, "ref", ref);
                    const auto key = ParseKey(ref);
                    if (!at || !key) continue;
                    ShipFixture one{key->local, *at};
                    Read(row, "loose", one.loose);
                    a.home->fixtures.push_back(one);
                }
        }
        const Vec3 size = a.hullMax - a.hullMin;
        if (a.cruise <= 0 || a.boost < 0 || a.accel <= 0 || a.climb <= 0 || a.sink <= 0 || a.vertical <= 0 || a.yawRate <= 0 || a.yawAccel <= 0 || size.x <= 0 ||
            size.y <= 0 || size.z <= 0)
            return std::nullopt;
        out.airship = std::move(a);
    }
    const auto physics = v.find("physics");
    const auto& physicsJson = physics != v.end() && physics->is_object() ? *physics : Group(v, "physics");
    out.physics = ParsePhysics(physicsJson);
    if (!PhysicsUsable(out.physics)) return std::nullopt;
    Json shared = Group(physicsJson, "wheel");
    shared.update(Group(physicsJson, "suspension"));
    shared.update(Group(physicsJson, "brake"));
    shared.erase("wheels_min_time_to_block");
    if (!out.airship) {
        const auto wheels = v.find("wheels");
        if (wheels == v.end() || !wheels->is_array()) return std::nullopt;
        bool axles[2]{};
        for (const auto& w : *wheels) {
            auto wheel = ParseWheel(w, shared);
            if (!wheel) return std::nullopt;
            axles[wheel->axle] = true;
            out.wheels.push_back(std::move(*wheel));
        }
        // hknpVehicleData's friction solver has exactly two axles.
        if (out.wheels.size() < 2 || out.wheels.size() > kMaxWheels || !axles[0] || !axles[1]) return std::nullopt;
    }
    if (const auto collide = v.find("wheel_collide"); collide != v.end()) {
        if (*collide == "raycast") out.wheelCollide = WheelCollide::kRayCast;
        else if (*collide == "linearcast") out.wheelCollide = WheelCollide::kLinearCast;
        else return std::nullopt;
    }
    if (const auto boat = v.find("boat"); boat != v.end()) {
        Boat b;
        if (boat->is_object()) {
            Read(*boat, "draft", b.draft);
            Read(*boat, "half_beam", b.halfBeam);
            Read(*boat, "half_length", b.halfLength);
            Read(*boat, "propeller", b.propeller);
            Read(*boat, "thrust", b.thrust);
            Read(*boat, "top_speed_kmh", b.topSpeedKmh);
            Read(*boat, "turn_deg_per_s", b.turnDegPerS);
            Read(*boat, "turns_at_rest", b.turnsAtRest);
            Read(*boat, "spray", b.spray);
            Read(*boat, "trim_deg", b.trimDeg);
            // `propeller` is the push's point; the screws that are drawn turning are `propeller_spin`.
            if (auto spin = ParsePropeller(Group(*boat, "propeller_spin")); spin.rpm > 0) out.propeller = std::move(spin);
        }
        if (b.draft <= 0 || b.halfBeam <= 0 || b.halfLength <= 0 || b.thrust <= 0 || b.topSpeedKmh <= 0 || b.turnDegPerS < 0) return std::nullopt;
        out.boat = b;
    }
    if (const auto hover = v.find("hover"); hover != v.end()) {
        Hover h;
        if (hover->is_object()) {
            Read(*hover, "height", h.height);
            Read(*hover, "half_beam", h.halfBeam);
            Read(*hover, "half_length", h.halfLength);
            Read(*hover, "thrust", h.thrust);
            Read(*hover, "top_speed_kmh", h.topSpeedKmh);
            Read(*hover, "turn_deg_per_s", h.turnDegPerS);
        }
        // A boat or a plane writes the chassis' velocity too: one of them would undo the other every frame.
        if (out.boat || v.contains("plane") || h.height <= 0 || h.halfBeam <= 0 || h.halfLength <= 0 || h.thrust <= 0 || h.topSpeedKmh <= 0 ||
            h.turnDegPerS < 0)
            return std::nullopt;
        out.hover = h;
    }
    if (const auto rotor = v.find("rotor"); rotor != v.end()) {
        // A hover car or a plane writes the chassis' velocity too; a boat floats only while it does not fly.
        if (!rotor->is_object() || out.hover || v.contains("plane")) return std::nullopt;
        Rotorcraft r;
        auto& f = r.flight;
        const auto& flight = Group(*rotor, "flight");
        float cruiseKmh = f.cruise * 3.6F, boostKmh = f.boost * 3.6F, turnDeg = f.yawRate * 180.0F / std::numbers::pi_v<float>;
        Read(flight, "cruise_kmh", cruiseKmh);
        Read(flight, "boost_kmh", boostKmh);
        Read(flight, "climb", f.climb);
        Read(flight, "sink", f.sink);
        Read(flight, "turn_deg_per_s", turnDeg);
        Read(flight, "cruise_lean_deg", f.cruiseLean);
        f.cruiseLean *= std::numbers::pi_v<float> / 180.0F;
        f.cruise = cruiseKmh / 3.6F, f.boost = std::max(boostKmh / 3.6F, f.cruise), f.yawRate = turnDeg * std::numbers::pi_v<float> / 180.0F;
        if (f.cruise <= 0 || f.climb <= 0 || f.sink <= 0 || f.yawRate <= 0) return std::nullopt;
        const auto& rotors = Group(*rotor, "rotors");
        Read(rotors, "rpm", r.rpm);
        if (const auto it = rotors.find("nodes"); it != rotors.end() && it->is_array())
            for (const auto& row : *it) {
                Rotor one;
                if (row.is_object()) {
                    Read(row, "node", one.node);
                    Read(row, "axis", one.axis);
                }
                if (!one.node.empty() && one.axis.Length() > 1e-3F) r.rotors.push_back(std::move(one));
            }
        const auto& nacelles = Group(*rotor, "nacelles");
        if (const auto it = nacelles.find("nodes"); it != nacelles.end() && it->is_array())
            for (const auto& name : *it)
                if (name.is_string() && !name.get<std::string>().empty()) r.nacelles.push_back(name.get<std::string>());
        Read(nacelles, "axis", r.nacelleAxis);
        Read(nacelles, "hover_deg", r.hoverDeg);
        Read(nacelles, "cruise_deg", r.cruiseDeg);
        if (r.nacelleAxis.Length() < 1e-3F) r.nacelles.clear();
        const auto& flames = Group(*rotor, "flames");
        if (const auto it = flames.find("nodes"); it != flames.end() && it->is_array())
            for (const auto& name : *it)
                if (name.is_string() && !name.get<std::string>().empty()) r.flames.nodes.push_back(name.get<std::string>());
        Read(flames, "size", r.flames.size);
        out.rotor = std::move(r);
        out.landingGear = ParseGear(Group(*rotor, "gear"));
    }
    if (const auto dock = v.find("dock"); (out.rotor || v.contains("plane")) && dock != v.end() && dock->is_object()) {
        Docking d;
        Read(*dock, "mark", d.mark);
        Read(*dock, "rotor_deg", d.rotorDeg);
        Read(*dock, "level", d.level);
        Read(*dock, "splay_deg", d.splayDeg);
        if (const auto folds = dock->find("fold"); folds != dock->end() && folds->is_array())
            for (const auto& row : *folds) {
                if (!row.is_object()) continue;
                DockFold one;
                Read(row, "pivot", one.pivot);
                Read(row, "axis", one.axis);
                Read(row, "deg", one.deg);
                if (const auto nodes = row.find("nodes"); nodes != row.end() && nodes->is_array())
                    for (const auto& name : *nodes)
                        if (name.is_string()) one.nodes.push_back(name.get<std::string>());
                if (one.axis.Length() > 1e-3F) d.folds.push_back(std::move(one));
            }
        if (const auto moves = dock->find("moves"); moves != dock->end() && moves->is_array())
            for (const auto& row : *moves) {
                if (!row.is_object()) continue;
                DockMove one;
                Read(row, "node", one.node);
                if (const auto keys = row.find("keys"); keys != row.end() && keys->is_array())
                    for (const auto& key : *keys)
                        if (key.is_array() && key.size() == 4 && std::ranges::all_of(key, [](const auto& n) { return n.is_number(); }))
                            one.keys.push_back({key[0].template get<float>(), key[1].template get<float>(), key[2].template get<float>(), key[3].template get<float>()});
                std::ranges::stable_sort(one.keys, {}, &DockMove::Key::time);
                if (!one.node.empty() && !one.keys.empty()) d.moves.push_back(std::move(one));
            }
        out.dock = std::move(d);
    }
    if (const auto seats = v.find("seats"); seats != v.end() && seats->is_array()) {
        for (const auto& s : *seats) {
            if (!s.is_object()) continue;
            Seat seat;
            Read(s, "marker", seat.marker);
            Read(s, "keyword", seat.keyword);
            Read(s, "offset", seat.offset);
            Read(s, "stand", seat.stand);
            out.seats.push_back(std::move(seat));
        }
    }
    Read(v, "back", out.back);
    if (const auto it = v.find("interior"); it != v.end()) {
        // A misspelt one would leave the player shut inside: the vehicle is malformed.
        const auto entry = it->is_object() ? Key(*it, "entry") : std::nullopt;
        const auto exits = it->is_object() ? it->find("exits") : it->end();
        const auto door = it->is_object() ? it->find("door") : it->end();
        if (!entry || exits == it->end() || !exits->is_array() || exits->empty() || door == it->end() || !door->is_array() || door->size() != 3 ||
            !std::ranges::all_of(*door, [](const Json& n) { return n.is_number(); }))
            return std::nullopt;
        Interior interior{*entry};
        for (const auto& exit : *exits) {
            const auto key = exit.is_string() ? ParseKey(exit.get<std::string>()) : std::nullopt;
            if (!key) return std::nullopt;
            interior.exits.push_back(*key);
        }
        Read(*it, "door", interior.door);
        if (const auto stops = it->find("stops"); stops != it->end()) {
            const auto place = it->find("stop_place");
            if (!stops->is_object() || place == it->end() || !place->is_array() || place->size() != 4 ||
                !std::ranges::all_of(*place, [](const Json& n) { return n.is_number(); }))
                return std::nullopt;
            for (const auto& [exit, at] : stops->items()) {
                const auto from = ParseKey(exit);
                const auto to = at.is_string() ? ParseKey(at.get<std::string>()) : std::nullopt;
                if (!from || !to) return std::nullopt;
                interior.stops.emplace_back(*from, *to);
            }
            interior.stopAt = {(*place)[0].get<float>(), (*place)[1].get<float>(), (*place)[2].get<float>()};
            interior.stopYawDeg = (*place)[3].get<float>();
        }
        out.interior = std::move(interior);
    }
    ParseWeapons(v, out);
    ParseGunners(v, out);
    ParseExtras(v, out);
    // A malformed trailer is dropped and the truck drives alone.
    if (const auto t = v.find("trailer"); t != v.end() && t->is_object()) {
        const auto form = Key(*t, "form");
        auto vehicle = ParseVehicle(*t);
        if (form && vehicle && t->contains("hitch") && t->contains("kingpin") && t->contains("axle")) {
            Trailer trailer{*form, {}, {}, {}, std::move(*vehicle)};
            Read(*t, "hitch", trailer.hitch);
            Read(*t, "kingpin", trailer.kingpin);
            Read(*t, "axle", trailer.axle);
            if (t->contains("dog")) Read(*t, "dog", trailer.dog.emplace());
            out.trailer = std::make_shared<const Trailer>(std::move(trailer));
        }
    }
    return out;
}
}

// Malformed or unkeyed vehicles are counted in `skipped`.
inline VehicleData ParseVehicleData(const nlohmann::json& document)
{
    VehicleData out;
    if (!document.is_object()) return out;
    if (const auto vehicles = document.find("vehicles"); vehicles != document.end() && vehicles->is_object()) {
        for (const auto& [key, value] : vehicles->items()) {
            const auto form = ParseKey(key);
            auto config = detail::ParseVehicle(value);
            if (form && config) out.vehicles[*form] = std::move(*config);
            else ++out.skipped;
        }
    }
    if (const auto paints = document.find("paints"); paints != document.end() && paints->is_object()) {
        for (const auto& [key, value] : paints->items()) {
            const auto form = ParseKey(key);
            auto list = detail::ParsePaints(value);
            if (form && !list.empty()) out.extraPaints[*form] = std::move(list);
            else ++out.skipped;
        }
    }
    return out;
}

// Each catalog `hulks` base and the vehicle (FURN) it is restored into. A hulk two vehicles name goes to the one with
// the lower key; `shared` counts them.
struct HulkTable {
    std::map<FormKey, FormKey> vehicleOf;
    std::set<FormKey> kept;
    std::size_t shared = 0;
};

inline HulkTable Hulks(const std::map<FormKey, Config>& vehicles)
{
    HulkTable out;
    for (const auto& [vehicle, config] : vehicles) {
        for (const auto& hulk : config.hulks)
            if (!out.vehicleOf.try_emplace(hulk, vehicle).second && out.vehicleOf[hulk] != vehicle) ++out.shared;
        out.kept.insert(config.keptWrecks.begin(), config.keptWrecks.end());
    }
    return out;
}

// Merges one catalog file into everything read so far: the first file to ship a vehicle keeps it, and top-level
// paints wait for AddExtraPaints.
inline void MergeCatalog(VehicleData& all, VehicleData one)
{
    all.skipped += one.skipped;
    all.vehicles.merge(one.vehicles);
    for (auto& [key, paints] : one.extraPaints) {
        auto& to = all.extraPaints[key];
        to.insert(to.end(), paints.begin(), paints.end());
    }
}

// Once every catalog is read, each vehicle's own paints are followed by the ones other catalogs add for it. An added
// entry with no swap (the model's own look) only starts the list of a vehicle with no paints yet.
inline void AddExtraPaints(VehicleData& all)
{
    for (const auto& [key, paints] : all.extraPaints) {
        const auto vehicle = all.vehicles.find(key);
        if (vehicle == all.vehicles.end()) continue;
        auto& own = vehicle->second.paints;
        for (const auto& paint : paints)
            if (paint.swap || own.empty()) own.push_back(paint);
    }
    all.extraPaints.clear();
}

// Havok hknpVehicleDefaultTransmission::calculatePrimaryTransmissionRatio.
inline float PrimaryTransmissionRatio(float topSpeedKmh, float wheelRadius, float maxRpm, float topGearRatio)
{
    constexpr float kRpmToRadPerSec = 2.0F * 3.14159265F / 60.0F;
    const float wheelRadPerSec = (topSpeedKmh / 3.6F) / wheelRadius;
    return (maxRpm * kRpmToRadPerSec) / (wheelRadPerSec * topGearRatio);
}

inline float ReverseGearRatio(const Physics& p) { return p.reverseGearRatio > 0 ? p.reverseGearRatio : p.gearRatios.front(); }

// The suspension hardpoint (top of its travel) `above` a wheel whose rest centre is `wheelCentre`, chassis space.
inline Vec3 Hardpoint(Vec3 wheelCentre, float above) { return wheelCentre + kUp * above; }

// hknpVehicleLinearCastWheelCollide sweeps the wheel's centre from the hardpoint down the suspension length
// (updateWheelState: to hardpoint + length x direction) but reports the raycast's measure, (radius + length) x hit
// fraction - radius, and the length with no hit (getCollisionOutputFromCastResult, getCollisionOutputWithoutHit): the
// centre is this far below the hardpoint.
inline float CastCentreLength(float reported, float length, float radius) { return (reported + radius) * length / (length + radius); }

// The catalog's suspension is in metres the wheel's centre moves: unloaded it hangs `suspension_length` below the
// hardpoint, at rest `suspension_sag` above that, and the spring pushes `suspension_strength` (x chassis mass) per
// metre risen (Havok's spring has no preload). The linear cast's measure moves (length + radius) / length per metre
// of centre travel, so its strength is scaled by length / (length + radius); unscaled the springs are 2-3.5 times too
// stiff. Damping acts on contact speed and needs no scaling. hknpVehicleRayCastWheelCollide reports the centre's own
// distance, so a ray-cast vehicle takes the catalog's strength as is.
struct CastSuspension {
    float restBelowHardpoint, strength;
};

inline CastSuspension ForCast(const Wheel& w, bool rayCast)
{
    const float strength = rayCast ? w.suspensionStrength : w.suspensionStrength * w.suspensionLength / (w.suspensionLength + w.radius);
    return {w.suspensionLength - w.suspensionSag, strength};
}

// The models' wheel wells sit 0-2 units over the tyre tops, but the catalogs let a wheel rise 7-16 units to its
// hardpoint, so a tyre on a kerb would clip into the bodywork. A ray-cast ground wheel gets a bump stop kArchRise over
// the modelled pose (`ArchStop`, a reading below the hardpoint; 0 = none): past it the spring is kArchStopStiffness
// times stiffer, so the corner lifts instead, and the wheel is never drawn higher.
inline constexpr float kArchRise = 0.02F, kArchStopStiffness = 8.0F;
inline float ArchStop(const Wheel& w) { return std::max(0.0F, w.suspensionLength - w.suspensionSag - kArchRise); }

// The reading Havok's spring gets for a ray's `reading`: from the arch stop to the hardpoint it moves
// kArchStopStiffness times as fast, then past the hardpoint (BumpStopReading's range) as the ray's.
inline float ArchStopReading(float reading, float stop)
{
    if (reading >= stop) return reading;
    return stop - kArchStopStiffness * (stop - std::max(reading, 0.0F)) + std::min(reading, 0.0F);
}

// How far a wheel rides above the pose the model shows, from Havok's reported suspension length: down its whole
// droop (-sag) with nothing under it, up to the hardpoint (length - sag) at most, or its arch stop (`stop`, a ray
// cast's) when it has one. The drawn wheel and the suspension links (UpdateLinks) both ride on it. A ray that hits
// within a radius of the hardpoint reads down to -r; the wheel is still drawn at the hardpoint.
inline float WheelLift(const Wheel& w, float reported, bool rayCast, float stop = 0.0F)
{
    const float below = rayCast ? std::clamp(reported, stop, w.suspensionLength)
                                : CastCentreLength(std::clamp(reported, -w.radius, w.suspensionLength), w.suspensionLength, w.radius);
    return ForCast(w, rayCast).restBelowHardpoint - below;
}

// A swept tyre touching a kerb takes the edge's normal, and hknpVehicleInstance::applySuspensionForces pushes along it,
// scaled by 1 / cos so the upward part stays the spring's: the push back is the wheel's load x tan. FO4's 23 cm sidewalk
// kerb meets a 40 cm wheel at 65 degrees, twice the load, a wall to first gear. No more than 20 degrees from the
// suspension, an edge pushes back as a 20 degree ramp would under that wheel, which every vehicle's first gear beats.
inline constexpr float kKerbNormalMaxCos = 0.93969262F, kKerbNormalMaxSin = 0.34202014F;

inline Vec3 KerbNormal(Vec3 normal, Vec3 up)
{
    const float along = Dot(normal, up);
    if (along >= kKerbNormalMaxCos) return normal;
    const Vec3 side = normal - up * along;
    const float length = side.Length();
    if (length < 1e-6F) return up;
    return up * kKerbNormalMaxCos + side * (kKerbNormalMaxSin / length);
}

// --- Seated controls --------------------------------------------------------------------------------------

enum class Device { kKeyboard, kMouse, kGamepad };

enum class Control {
    kNone,
    kForward,
    kBack,
    kLeft,
    kRight,
    kExit,
    kAimDownSights,
    kFire,
    kBoost,
    kVerticalBoost,
    kTogglePov,
    kChangeWeapon,
    kSurvey,
    kHeadlights,
    kHorn,
    kLift,
    kDescend,  // aircraft only (plane::MapPlaneButton)
    kZoomIn,  // the mouse wheel: the chase view's distance while the POV key is held
    kZoomOut,
    kUnstuck,
    kLand,  // a rotorcraft's landing (plane::MapPlaneButton); any vehicle's Park in a workshop bay
    kHop,   // a vehicle that hops only (hop::MapHopButton)
    kRudderLeft,  // planes only (plane::MapPlaneButton)
    kRudderRight,
    kStop,  // airships only (airship::MapAirshipButton)
    kRoute,
    kThrottle,  // the triggers layout's pedals (MapTriggerButton), analog
    kBrake,
};

// Button codes as RE::ButtonEvent::GetBSButtonCode() reports them (keyboard = Windows virtual keys, mouse
// buttons 0-2, gamepad = 0x10000 | XInput mask; LT/RT are FO4's 0x10009/0x1000A).
namespace codes {
inline constexpr std::uint32_t kW = 0x57, kA = 0x41, kS = 0x53, kD = 0x44, kE = 0x45, kQ = 0x51, kF = 0x46, kR = 0x52, kH = 0x48, kV = 0x56, kC = 0x43, kZ = 0x5A, kU = 0x55, kL = 0x4C, kP = 0x50;
inline constexpr std::uint32_t kLShift = 0xA0, kLControl = 0xA2, kSpace = 0x20;
inline constexpr std::uint32_t kMouseLeft = 0, kMouseRight = 1, kMouseMiddle = 2;
// BSPCMouseDevice::Poll sends a wheel turn as these buttons.
inline constexpr std::uint32_t kWheelUp = 0x800, kWheelDown = 0x900;
inline constexpr std::uint32_t kDpadUp = 0x10001, kDpadDown = 0x10002, kDpadLeft = 0x10004, kDpadRight = 0x10008;
inline constexpr std::uint32_t kLTrigger = 0x10009, kRTrigger = 0x1000A, kBack = 0x10020, kLStick = 0x10040, kRStick = 0x10080;
inline constexpr std::uint32_t kLShoulder = 0x10100, kRShoulder = 0x10200, kAButton = 0x11000, kBButton = 0x12000, kXButton = 0x14000, kYButton = 0x18000;
}

// E / A enter through the vanilla furniture activation and, held, get out (A as power armor's exit is held Activate;
// B until 2026-12-11). Seated, B works a loader's lift (as Z does). Headlights (R / X), horn (H / right-stick click),
// the lift and unstuck (U / D-pad down) are this port's own binds: Starfield's table has none for them. L parks in a
// workshop bay, as it lands an aircraft; on the gamepad B does while the prompt shows (Vehicles.cpp Press).
inline Control MapButton(Device device, std::uint32_t code)
{
    using namespace codes;
    switch (device) {
    case Device::kKeyboard:
        switch (code) {
        case kW: return Control::kForward;
        case kS: return Control::kBack;
        case kA: return Control::kLeft;
        case kD: return Control::kRight;
        case kE: return Control::kExit;
        case kLShift: return Control::kBoost;
        case kSpace: return Control::kVerticalBoost;
        case kQ: return Control::kChangeWeapon;
        case kF: return Control::kSurvey;
        case kR: return Control::kHeadlights;
        case kH: return Control::kHorn;
        case kZ: return Control::kLift;
        case kU: return Control::kUnstuck;
        case kL: return Control::kLand;
        // FO4's own Toggle POV key: the driving input hook keeps it from the game's handler.
        case kV: return Control::kTogglePov;
        default: return Control::kNone;
        }
    case Device::kMouse:
        switch (code) {
        case kMouseLeft: return Control::kFire;
        case kMouseRight: return Control::kAimDownSights;
        case kMouseMiddle: return Control::kTogglePov;
        case kWheelUp: return Control::kZoomIn;
        case kWheelDown: return Control::kZoomOut;
        default: return Control::kNone;
        }
    case Device::kGamepad:
        switch (code) {
        case kAButton: return Control::kExit;
        case kRTrigger: return Control::kFire;
        case kLTrigger: return Control::kAimDownSights;
        case kRShoulder:
        case kLStick: return Control::kBoost;
        case kYButton: return Control::kVerticalBoost;
        case kBack: return Control::kTogglePov;
        case kDpadUp:
        case kDpadLeft:
        case kDpadRight: return Control::kChangeWeapon;
        case kDpadDown: return Control::kUnstuck;
        case kLShoulder: return Control::kSurvey;
        case kXButton: return Control::kHeadlights;
        case kRStick: return Control::kHorn;
        case kBButton: return Control::kLift;
        default: return Control::kNone;
        }
    }
    return Control::kNone;
}

// The gamepad layouts ([Vehicles] sGamepadLayout). "triggers", the default, is a racing game's, RT going and LT stopping:
// - Ground vehicles, boats and hover cars: RT the throttle, LT the brake and then reverse once stopped (Havok's
//   auto-reverse), both analog, the left stick only steering. Fire moves to RB and aim to LB; RB's handbrake goes to Y
//   (free on those vehicles), LB's survey to D-pad up, so the weapon switch keeps D-pad left / right, and boost to the
//   left-stick click alone (a hop keeps it).
// - Rotorcraft, airships and the rocket ship: RT climbs and takes off (as Y still does), LT descends (LB's), fire RB,
//   aim LB, flying fast the left-stick click (RB's). The stick still flies ahead and back.
// - Planes: RT the throttle (which takes it off), LT the brake and air brake, fire RB, aim the right-stick click (an
//   aircraft has no horn); Y and LB keep the nose.
// One table per kind maps the buttons and names them for the controls panel (PadKeyFor).
enum class PadLayout { kStandard, kTriggers };
// [Vehicles] sCamera, the first-person view: free_cam stays level and looks where the mouse or stick left it;
// fixed_cam tilts with the seat and faces its way unless fire or aim is held; free_look (the default) tilts with it and looks freely.
enum class CameraMode { kFreeCam, kFixedCam, kFreeLook };
inline CameraMode CameraModeOf(std::string_view name)
{
    return name == "fixed_cam" ? CameraMode::kFixedCam : name == "free_cam" ? CameraMode::kFreeCam : CameraMode::kFreeLook;
}
inline PadLayout PadLayoutOf(std::string_view name) { return name == "standard" ? PadLayout::kStandard : PadLayout::kTriggers; }

struct PadBind {
    std::uint32_t code;
    Control control;
    const char* key;
};
inline constexpr std::array<PadBind, 9> kTriggerBinds{{
    {codes::kRTrigger, Control::kThrottle, "RT"},
    {codes::kLTrigger, Control::kBrake, "LT"},
    {codes::kRShoulder, Control::kFire, "RB"},
    {codes::kLShoulder, Control::kAimDownSights, "LB"},
    {codes::kYButton, Control::kVerticalBoost, "Y"},
    {codes::kLStick, Control::kBoost, "L stick click"},
    {codes::kDpadUp, Control::kSurvey, "D-pad up"},
    {codes::kDpadLeft, Control::kChangeWeapon, "D-pad left / right"},
    {codes::kDpadRight, Control::kChangeWeapon, "D-pad left / right"},
}};
inline constexpr std::array<PadBind, 5> kRotorTriggerBinds{{
    {codes::kRTrigger, Control::kVerticalBoost, "RT"},
    {codes::kLTrigger, Control::kDescend, "LT"},
    {codes::kRShoulder, Control::kFire, "RB"},
    {codes::kLShoulder, Control::kAimDownSights, "LB"},
    {codes::kLStick, Control::kBoost, "L stick click"},
}};
inline constexpr std::array<PadBind, 4> kPlaneTriggerBinds{{
    {codes::kRTrigger, Control::kThrottle, "RT"},
    {codes::kLTrigger, Control::kBrake, "LT"},
    {codes::kRShoulder, Control::kFire, "RB"},
    {codes::kRStick, Control::kAimDownSights, "R stick click"},
}};

// The triggers layout's table for the vehicle `c`: a plane's, a rotorcraft's or airship's, else the ground's.
template <class C>
inline std::span<const PadBind> TriggerBinds(const C& c)
{
    if (c.plane) return kPlaneTriggerBinds;
    if (c.rotor || c.airship) return kRotorTriggerBinds;
    return kTriggerBinds;
}

// The triggers layout over the standard mapping (MapButton and the vehicle's own: handbrake, hop, a plane's keys).
inline Control MapTriggerButton(Device device, std::uint32_t code, Control mapped, std::span<const PadBind> binds)
{
    if (device != Device::kGamepad || mapped == Control::kHop) return mapped;
    for (const auto& bind : binds)
        if (bind.code == code) return bind.control;
    return mapped;
}

// The gamepad key of `control` in `layout`; `standard` is the standard layout's.
inline const char* PadKeyFor(PadLayout layout, std::span<const PadBind> binds, Control control, const char* standard)
{
    if (layout == PadLayout::kTriggers)
        for (const auto& bind : binds)
            if (bind.control == control) return bind.key;
    return standard;
}

// --- The driving HUD -------------------------------------------------------------------------------------

// It draws only while the game's own HUD would (fusionui::fo4::hud::Visible), and not under the console either, where
// FO4 keeps its own HUD up.
inline constexpr std::array<std::string_view, 1> kHudAlsoHiddenBy{"Console"};

// Fusion HUD's [Status] sDistanceUnits ("metric", its default, "imperial" or "generic"): imperial reads the speedometer
// in MPH; metric and generic (raw game units, which give no speed to read) in KM/H.
inline bool ImperialUnits(std::string_view distanceUnits) { return distanceUnits == "imperial"; }

struct SpeedReading {
    float value;
    const char* unit;
};

inline SpeedReading SpeedShown(float kmh, bool imperial)
{
    constexpr float kKmPerMile = 1.609344F;
    return imperial ? SpeedReading{kmh / kKmPerMile, "MPH"} : SpeedReading{kmh, "KM/H"};
}

// The fastest the vehicle goes under its own power (km/h): what the speedometer's scale has to reach.
inline float TopSpeedKmh(const Config& c)
{
    float top = c.plane ? c.flight.topSpeed * 3.6F
              : c.rotor ? c.rotor->flight.boost * 3.6F
              : c.boat  ? c.boat->topSpeedKmh
              : c.hover ? c.hover->topSpeedKmh
                        : c.physics.topSpeedKmh;
    if (c.boost) top = std::max(top, c.boostTuning.forwardMaxSpeed * 3.6F);
    return top;
}

// The speedometer's scale: a label every `step`, ending on the first one past 110% of the top speed shown, with at
// most 8 steps.
struct SpeedScale {
    float max, step;
};

inline SpeedScale SpeedScaleFor(float topShown)
{
    const float reach = std::max(topShown, 1.0F) * 1.1F;
    for (const float step : {10.0F, 20.0F, 25.0F, 50.0F, 100.0F, 200.0F}) {
        const float max = std::ceil(reach / step) * step;
        if (max <= step * 8.0F) return {max, step};
    }
    return {std::ceil(reach / 500.0F) * 500.0F, 500.0F};
}

// --- The controls panel ----------------------------------------------------------------------------------

struct KeyHint {
    const char* key;
    const char* action;
};

// A boat that flies on rockets (the Constitution): it floats while its rockets are cold and flies once they lift it.
inline bool RocketShip(const Config& c) { return c.rotor && c.boat; }

// A dead engine leaves the pedal only its brake; a rocket ship's sails need no engine.
inline bool PedalNeedsPower(const Config& c) { return !RocketShip(c); }

// Space / RB (Control::kVerticalBoost) hold the handbrake on a wheeled ground vehicle; a plane's nose and the REV-8's
// vertical boost keep the key, and a boat or a hover car has no wheels to lock.
inline bool HasHandbrakeKey(const Config& c) { return !c.plane && !c.rotor && !c.boat && !c.hover && !c.boost && !c.wheels.empty(); }

// A vehicle with the handbrake key holds it on a gamepad with RB, a button of its own (Y takes the right thumb off the
// camera). RB is otherwise only the boost of a vehicle with `boost`, which has no handbrake key;
// Y keeps the aircraft's climb and the REV-8's vertical boost.
inline Control MapHandbrakeButton(Device device, std::uint32_t code, Control mapped)
{
    if (device != Device::kGamepad) return mapped;
    if (code == codes::kRShoulder) return Control::kVerticalBoost;
    return code == codes::kYButton ? Control::kNone : mapped;
}

// The front-wheel hop (HopRules.h, C / left-stick click) is a wheeled ground vehicle's: not a tracked one's, nor one with the REV-8's
// boost, whose vertical boost is its jump.
inline bool Hops(const Config& c) { return HasHandbrakeKey(c) && c.tracks.empty() && c.hopHeight > 0; }

// The vehicles the triggers layout puts on analog pedals (RT, LT): all but those that hover (rotorcraft, airships).
inline bool TriggerPedals(const Config& c) { return !c.rotor && !c.airship; }

// The keys this vehicle answers to (MapButton, plane::MapPlaneButton for a plane), keyboard and mouse or gamepad.
// `holdToLook`: the view is fixed unless the aim is held (CameraMode::kFixedCam in first person).
inline std::vector<KeyHint> DriveHints(const Config& c, bool gamepad, PadLayout layout = PadLayout::kStandard, bool holdToLook = false)
{
    const bool pedals = layout == PadLayout::kTriggers && TriggerPedals(c);
    const auto key = [gamepad](const char* keyboard, const char* pad) { return gamepad ? pad : keyboard; };
    const auto binds = TriggerBinds(c);
    const auto pad = [layout, binds](Control control, const char* standard) { return PadKeyFor(layout, binds, control, standard); };
    std::vector<KeyHint> hints;
    if (c.plane)
        hints = {
            {key("W", pedals ? "RT" : "L stick up"), "Throttle"},
            {key("S", pedals ? "LT" : "L stick down"), "Brake / air brake"},
            {key("A / D", "L stick"), pedals ? "Steer / bank; back: nose up" : "Steer / bank"},
            {key("Z / C", "D-pad left / right"), "Rudder"},
            {key("Space", "Y"), "Nose up"},
            {key("Ctrl", "LB"), "Nose down"},
        };
    else if (c.rotor || c.airship)
        hints = {
            {key("W", "L stick up"), c.boat ? "Sail / fly ahead" : "Fly ahead"},
            {key("S", "L stick down"), c.boat ? "Astern / brake" : "Brake / back off"},
            {key("A / D", "L stick"), "Turn"},
            {key("Space", pad(Control::kVerticalBoost, "Y")), c.boat ? "Fire the rockets / climb" : "Climb / take off"},
            {key("Ctrl", pad(Control::kDescend, "LB")), "Descend"},
            {key("L", "B"), c.boat ? "Land on water" : "Land"},
        };
    else if (c.boat || c.hover)
        hints = {
            {key("W", pedals ? "RT" : "L stick up"), "Throttle"},
            {key("S", pedals ? "LT" : "L stick down"), c.boat ? "Astern" : "Reverse"},
            {key("A / D", "L stick"), c.boat ? "Rudder" : "Steer"},
        };
    else
        hints = {
            {key("W", pedals ? "RT" : "L stick up"), "Accelerate"},
            {key("S", pedals ? "LT" : "L stick down"), "Brake, then reverse"},
            {key("A / D", "L stick"), c.pivotDegPerS > 0 ? "Steer / turn on the spot" : "Steer"},
        };
    if (c.airship) {
        hints.push_back({key("U", "D-pad down"), "Emergency stop"});
        hints.push_back({key("P", "D-pad up"), "Plan route"});
    }
    if (c.rotor || (c.airship && c.airship->boost > c.airship->cruise)) hints.push_back({key("Shift", pad(Control::kBoost, "RB")), "Fly fast"});
    if (HasHandbrakeKey(c)) hints.push_back({key("Space", pad(Control::kVerticalBoost, "RB")), "Handbrake"});
    if (Hops(c)) hints.push_back({key("C", "L stick click"), "Front-wheel hop"});
    if (c.boost) {
        hints.push_back({key("Shift", pad(Control::kBoost, "RB")), "Boost"});
        hints.push_back({key("Space", "Y"), "Vertical boost"});
    }
    if (!c.weapons.empty()) {
        hints.push_back({key("Mouse", "R stick"), "Aim"});
        hints.push_back({key("Right click", pad(Control::kAimDownSights, "LT")), "Zoom"});
        hints.push_back({key("Left click", pad(Control::kFire, "RT")), "Fire"});
        // The view picks a broadside (BroadsideRules.h); the switch steps through the rest.
        if (std::ranges::count_if(c.weapons, [](const Weapon& w) { return !w.broadside; }) > 1)
            hints.push_back({key("Q", c.plane ? "D-pad up" : pad(Control::kChangeWeapon, "D-pad up / left / right")), "Switch weapon"});
    }
    if (holdToLook) hints.push_back({key("Right click", pad(Control::kAimDownSights, "LT")), "Look around (hold)"});
    if (!c.lift.node.empty()) hints.push_back({key("Z", "B"), "Lift (hold to move)"});
    if (!c.hook.node.empty()) hints.push_back({key("Left click", pad(Control::kFire, "RT")), c.hook.beam ? "Beam: grab / drop" : "Hook: grab / drop"});
    if (c.survey) hints.push_back({key("F", pad(Control::kSurvey, "LB")), "Survey"});
    if (c.fx.headlight || (c.airship && !c.airship->spotlights.empty())) hints.push_back({key("R", "X"), "Headlights"});
    if (c.sounds.contains("horn")) hints.push_back({key("H", "R stick click"), "Horn"});
    if (c.firstPerson) hints.push_back({key("V", "Back"), "First person / chase"});
    if (!gamepad) hints.push_back({"V + wheel", "Camera distance"});
    // An airship has no unstuck: nothing holds it.
    if (!c.airship) hints.push_back({key("Hold U", "Hold D-pad down"), c.boat ? "Back to open water" : "Reset if stuck"});
    hints.push_back({key("Hold E", "Hold A"), "Get out"});
    return hints;
}

// A gamepad key of DriveHints as the panel draws it: `before`, the buttons' glyphs
// (FUSIONUI_PAD_*), `after`. Keyboard keys have none and stay written out, as FO4's hint bars write them.
struct PadKey {
    std::string_view before;
    std::vector<std::uint32_t> buttons;
    std::string_view after;
};

inline std::optional<PadKey> PadKeyOf(std::string_view key)
{
    if (key.starts_with("Hold ")) {
        auto held = PadKeyOf(key.substr(5));
        if (held) held->before = "Hold";
        return held;
    }
    static const std::map<std::string_view, PadKey> kKeys{
        {"A", {{}, {FUSIONUI_PAD_A}}},
        {"B", {{}, {FUSIONUI_PAD_B}}},
        {"X", {{}, {FUSIONUI_PAD_X}}},
        {"Y", {{}, {FUSIONUI_PAD_Y}}},
        {"LB", {{}, {FUSIONUI_PAD_LB}}},
        {"RB", {{}, {FUSIONUI_PAD_RB}}},
        {"LT", {{}, {FUSIONUI_PAD_LT}}},
        {"RT", {{}, {FUSIONUI_PAD_RT}}},
        {"Back", {{}, {FUSIONUI_PAD_BACK}}},
        {"L stick", {{}, {FUSIONUI_PAD_LS}}},
        {"L stick up", {{}, {FUSIONUI_PAD_LS}, "up"}},
        {"L stick down", {{}, {FUSIONUI_PAD_LS}, "down"}},
        {"R stick", {{}, {FUSIONUI_PAD_RS}}},
        {"L stick click", {{}, {FUSIONUI_PAD_LS}, "click"}},
        {"R stick click", {{}, {FUSIONUI_PAD_RS}, "click"}},
        {"D-pad up / left / right", {{}, {FUSIONUI_PAD_DPAD_UP, FUSIONUI_PAD_DPAD_LEFT, FUSIONUI_PAD_DPAD_RIGHT}}},
        {"D-pad up", {{}, {FUSIONUI_PAD_DPAD_UP}}},
        {"D-pad left / right", {{}, {FUSIONUI_PAD_DPAD_LEFT, FUSIONUI_PAD_DPAD_RIGHT}}},
        {"D-pad down", {{}, {FUSIONUI_PAD_DPAD_DOWN}}},
    };
    const auto found = kKeys.find(key);
    if (found == kKeys.end()) return std::nullopt;
    return found->second;
}

// The POV key works as FO4's TogglePOV does on foot (ThirdPersonState::HandleEvent): a tap switches the view when it
// is let go; held, the mouse wheel moves the chase view instead and the release switches nothing.
struct PovKey {
    bool held = false, zoomed = false;
    void Press()
    {
        held = true;
        zoomed = false;
    }
    // A tap: switch the view.
    bool Release() { return std::exchange(held, false) && !zoomed; }
    // Whether a wheel turn zooms (the key is held).
    bool Wheel() { return held && (zoomed = true); }
};

// Game units behind the driver: each wheel notch moves the chase view by kChaseZoomFactor, between the limits.
inline constexpr float kChaseZoomFactor = 1.15F, kChaseMin = 250.0F, kChaseMax = 4000.0F, kAirshipChaseMax = 20000.0F;
inline float ChaseZoomed(float distance, bool in, float most = kChaseMax)
{
    return std::clamp(in ? distance / kChaseZoomFactor : distance * kChaseZoomFactor, kChaseMin, most);
}

// The chase view's distance on its way to `wanted`: the gap shrinks by the same share every second whatever its
// size, 95 % of it gone in kChaseEaseSeconds, so the APC's 1600 units out settle as soon as a notch.
inline constexpr float kChaseEaseSeconds = 0.3F;
inline float ChaseEased(float shown, float wanted, float dt, float seconds = kChaseEaseSeconds)
{
    return wanted + (shown - wanted) * std::pow(0.05F, dt / seconds);
}

// How far along its line from the driver's eye the chase camera may go while something has blocked that line (game
// units). A block pulls it in at once, so it never looks through a wall. It holds there for kChaseHoldSeconds after
// something last came onto the line, then eases out over kChaseRecoverSeconds, never past what still blocks it.
// Without the hold, every object crossing the line snaps the view in and out and it flickers. Trees never block
// (InTree).
inline constexpr float kChaseHoldSeconds = 0.5F, kChaseRecoverSeconds = 1.0F;
struct ChaseBlock {
    // Unset: nothing has blocked the line since the camera was last all the way out.
    std::optional<float> reach;
    float since = 0;
    bool was = false;
};
inline float ChaseReach(ChaseBlock& block, float wanted, std::optional<float> blocked, float dt)
{
    const bool arrived = blocked && !block.was;
    block.was = blocked.has_value();
    if (blocked && (!block.reach || *blocked < *block.reach)) {
        block.reach = *blocked;
        block.since = 0;
    } else if (block.reach && (block.since = arrived ? 0 : block.since + dt) >= kChaseHoldSeconds) {
        block.reach = ChaseEased(*block.reach, blocked.value_or(wanted), dt, kChaseRecoverSeconds);
        if (!blocked && *block.reach >= wanted - 1.0F) block.reach.reset();
    }
    return std::min(wanted, block.reach.value_or(wanted));
}

// Where the chase camera's line from the driver's `eye` to `to` is first blocked (game units from the eye), as a ball
// of `radius` swept along it: the line plus four rays offset `radius` to the sides, above and below. FO4's own camera
// cast (ThirdPersonState::HandleCameraCollision) sweeps a ball of fCameraCasterSize:Camera, so a single ray would miss
// trunk edges that cast still catches, and the view would flip as the vehicle moved. A hit nearer the ray's start than
// `skip` is the inside of something the ray starts in (a bush round the driver's eye): the ray goes on from just past
// it, twice at most. A `through` hit (a tree) is passed the same way at any distance, up to kThroughPasses per ray.
// `pick(from, to)` returns the fraction of the way to the first hit and whether the camera may pass it.
struct CameraHit {
    CameraHit(float fraction, bool through = false) : fraction(fraction), through(through) {}
    float fraction;
    bool through;
};
inline constexpr int kThroughPasses = 24;

template <class Pick>
std::optional<float> LineBlock(Vec3 eye, Vec3 to, float radius, float skip, Pick&& pick)
{
    const float length = (to - eye).Length();
    if (length < 1e-3F) return std::nullopt;
    const Vec3 along = (to - eye) * (1.0F / length);
    const float flat = std::hypot(along.x, along.y);
    const Vec3 side = flat > 1e-3F ? Vec3{along.y / flat, -along.x / flat, 0} : kRight;
    const Vec3 up{side.y * along.z - side.z * along.y, side.z * along.x - side.x * along.z, side.x * along.y - side.y * along.x};
    std::optional<float> first;
    for (const Vec3 offset : {Vec3{}, side * radius, side * -radius, up * radius, up * -radius}) {
        float from = 0;
        int skipped = 0, passed = 0;
        while (from < length) {
            const std::optional<CameraHit> hit = pick(eye + offset + along * from, to + offset);
            if (!hit) break;
            const float at = from + hit->fraction * (length - from);
            if (hit->through) {
                if (++passed > kThroughPasses) break;
            } else {
                if (at >= from + skip || skipped == 2) {
                    if (!first || at < *first) first = at;
                    break;
                }
                ++skipped;
            }
            from = at + 1.0F;
        }
    }
    return first;
}

// An armed vehicle's chase view looks level by default, so the crosshair and the guns are on the horizon, from this
// far above the driver's line of sight, which puts the vehicle low on the screen. An unarmed one looks down at it by
// kChaseLookDown (FO4's look pitch: positive is down).
inline constexpr float kChaseRaise = 8.0F * std::numbers::pi_v<float> / 180.0F;
inline constexpr float kChaseLookDown = 0.2F;

// The camera's offset from the driver's eye in the vertical plane of the view's heading (game units).
struct ChaseOffset {
    float along, up;
};

// The camera turns about the driver's eye with the look pitch (positive down), `distance` behind and `raise` above the
// line of sight, but never goes below `floor` over the eye: looking further up it stays there and only the view turns,
// so the aim keeps rising while the camera stays out from under the vehicle.
inline ChaseOffset ChaseCameraAt(float pitch, float distance, float raise, float floor)
{
    const float reach = std::hypot(distance, raise), lift = std::atan2(raise, distance);
    // Its height reach * sin(pitch + lift) rises with the pitch; the pitch that puts it on the floor:
    const float lowest = std::asin(std::clamp(floor / reach, -1.0F, 1.0F)) - lift;
    const float p = std::max(pitch, lowest);
    return {-distance * std::cos(p) + raise * std::sin(p), distance * std::sin(p) + raise * std::cos(p)};
}

struct DriveKeys {
    bool forward = false, back = false, left = false, right = false;
    // The handbrake key (HasHandbrakeKey), held.
    bool handbrake = false;
    // Left stick, -1..1.
    float stickX = 0, stickY = 0;
    // The triggers layout (MapTriggerButton): RT and LT, 0..1, are the pedals and the stick only steers.
    bool pedals = false;
    float gas = 0, brake = 0;
};

// hknpVehicleDriverInputAnalogStatus: positionY <= 0 is the accelerator, > 0 the brake (auto-reverse);
// positionX is the steering wheel, -1..1.
struct AnalogInput {
    float positionX = 0;
    float positionY = 0;
};

inline constexpr float kStickDeadZone = 0.15F;

inline AnalogInput Analog(const DriveKeys& keys)
{
    const float keySteer = float(keys.right) - float(keys.left);
    const float keyThrottle = float(keys.forward) - float(keys.back);
    const bool stick = std::abs(keys.stickX) > kStickDeadZone || std::abs(keys.stickY) > kStickDeadZone;
    const float steer = stick && std::abs(keys.stickX) > kStickDeadZone ? keys.stickX : keySteer;
    const float pedal = keys.gas - keys.brake;
    const float throttle = keys.pedals ? (std::max(keys.gas, keys.brake) > kStickDeadZone ? pedal : keyThrottle)
                         : stick && std::abs(keys.stickY) > kStickDeadZone ? keys.stickY : keyThrottle;
    return {std::clamp(steer, -1.0F, 1.0F), std::clamp(-throttle, -1.0F, 1.0F)};
}

// Havok's default engine keeps its torque at max rpm and the REV-8 has no air drag, so nothing in the Havok
// vehicle holds the top speed: the pedal stops pushing along the direction of travel once the rover is at it
// (braking still works). `alongKmh` is the speed along the chassis' forward axis, negative in reverse.
inline float LimitedPedal(float positionY, float alongKmh, float topSpeedKmh)
{
    return std::abs(alongKmh) >= topSpeedKmh && positionY * alongKmh < 0 ? 0.0F : positionY;
}

// Havok's reverse gear idles at min rpm (the released rover creeps backward at about 5 km/h for ever, too fast to
// exit) and nothing holds a stopped rover on a slope: with no pedal and little speed the handbrake locks the
// wheels the catalog connects to it.
inline constexpr float kIdleBrakeKmh = 8.0F;

inline bool IdleHandbrake(float positionY, float speedKmh)
{
    return positionY == 0.0F && speedKmh < kIdleBrakeKmh;
}

// The handbrake key locks the same wheels at any speed and pedal (the rear ones slide, the vehicle slows), on top of
// the idle hold.
inline bool Handbrake(bool keyHeld, float positionY, float speedKmh) { return keyHeld || IdleHandbrake(positionY, speedKmh); }

// The brake lamps light for the handbrake key and for the brake pedal (the left trigger, S; `positionY` positive)
// while rolling ahead. Havok's auto-reverse makes that pedal the accelerator once it reverses, and an accelerator
// lights no brake lamp.
inline constexpr float kBrakeLampKmh = 1.0F;

inline bool BrakeLampsLit(bool handbrakeKey, float positionY, float alongKmh)
{
    return handbrakeKey || (positionY > 0.0F && alongKmh > kBrakeLampKmh);
}

// The catalog's extra gravity (Havok's aerodynamics adds mass x it to the chassis every step, in world space) is a
// downforce: on its wheels and near upright the vehicle is pressed along its own down axis, so a ramp holds it back
// with gravity alone (in world space the default -5 pulls it downhill at 1.5 g); in the air or tipped over it pulls
// straight down.
inline constexpr float kPressedUprightCos = 0.7071F;

inline Vec3 ExtraGravity(Vec3 configured, const Basis& chassis, bool onWheels)
{
    return onWheels && chassis.c2.z > kPressedUprightCos ? chassis.Apply(configured) : configured;
}

// The automatic's selector on the HUD: R while Havok's transmission reverses, P once the idle handbrake has the
// vehicle stopped, D otherwise. Havok's transmission is always in a gear: the HUD shows N only while there is none.
inline constexpr float kParkedKmh = 1.0F;

inline char Selector(bool reversing, float positionY, float speedKmh)
{
    if (reversing) return 'R';
    return IdleHandbrake(positionY, speedKmh) && speedKmh < kParkedKmh ? 'P' : 'D';
}

// How loud a honk is to the AI ([Vehicles] sHornAlert): "off" or one of the engine's sound levels, as a weapon's or an
// explosion's. Its detection value is that level's game setting (AiFormulas::GetSoundLevelValue's), none when off.
inline constexpr std::array<std::string_view, 5> kHornAlerts{"off", "quiet", "normal", "loud", "very_loud"};
inline const char* HornAlertSetting(std::string_view level)
{
    if (level == "quiet") return "iSoundLevelQuiet";
    if (level == "normal") return "iSoundLevelNormal";
    if (level == "loud") return "iSoundLevelLoud";
    if (level == "very_loud") return "iSoundLevelVeryLoud";
    return nullptr;
}

// The back-up alarm (`reverse` sound) beeps while the selector is in R and the vehicle backs up or S is held: Havok's
// transmission stays in reverse after S is let go, and a parked vehicle in R would beep for ever.
inline bool BackingUp(bool reversing, float positionY, float alongKmh) { return reversing && (positionY > 0 || alongKmh < -kParkedKmh); }

// A gear change is felt (the nose dips by kShiftPitch, rad/s about the chassis X axis), except the run down through
// the gears as the vehicle stops or crashes.
inline constexpr float kShiftFeltKmh = 5.0F;
inline constexpr float kShiftPitch = 0.15F;

inline bool ShiftFelt(int fromGear, int toGear, float speedKmh) { return fromGear != toGear && speedKmh >= kShiftFeltKmh; }

// The `gear_change` sound is heard only pulling up through the gears: one gear up, pedal ahead (Havok's positionY below
// 0), a felt shift's speed, kGearQuietSeconds after the last downshift (a kerb drops a gear or two and climbs straight
// back: a clunk on every one is metal on metal) and kGearSoundGap after the last one heard.
inline constexpr float kGearQuietSeconds = 2.0F;
inline constexpr float kGearSoundGap = 4.0F;
struct GearSound {
    float sinceDown = kGearQuietSeconds, sinceHeard = kGearSoundGap;
    bool Heard(int fromGear, int toGear, float positionY, float speedKmh, float dt)
    {
        sinceDown += dt;
        sinceHeard += dt;
        if (toGear < fromGear) sinceDown = 0;
        if (toGear != fromGear + 1 || positionY >= 0 || speedKmh < kShiftFeltKmh || sinceDown < kGearQuietSeconds || sinceHeard < kGearSoundGap)
            return false;
        sinceHeard = 0;
        return true;
    }
};

// --- Exit -------------------------------------------------------------------------------------------------

inline constexpr float kExitHoldSeconds = 0.5F;
inline constexpr float kExitMaxSpeedKmh = 5.0F;

enum class ExitVerdict { kHold, kTooFast, kBlocked, kExit };

// Hold E / hold B: exits once held long enough, the rover is nearly stopped and one side is clear.
// The exit key counts as held only from a fresh press: the E or A that got the player in is still down as the drive
// begins, and held on it would get them out again.
inline bool ExitDown(bool wasDown, bool down, bool pressed) { return down && (pressed || wasDown); }

inline ExitVerdict Exit(float heldSeconds, float speedKmh, bool clear)
{
    if (heldSeconds < kExitHoldSeconds) return ExitVerdict::kHold;
    if (speedKmh > kExitMaxSpeedKmh) return ExitVerdict::kTooFast;
    return clear ? ExitVerdict::kExit : ExitVerdict::kBlocked;
}

// Only a two-wheeler (`lean_node`: the bicycle, the dirt bike, the motorcycles) is got on and off with the sit and
// get-up animations. Anything else seats the player at once (`Activate`) and puts them on the exit spot at once, as a
// flooded exit is: climbing out of a car's seat with the get-up looks wrong, and so does getting in through the hull
// with the sit.
inline bool StepsOff(const Config& config) { return !config.leanNode.empty(); }

// An owned vehicle's icon on Fusion HUD's compass and FusionMap (Owned.cpp): a map-marker key of FusionFramework's
// icon pack. `fo4_` keys are FO4's traced symbols (the fo76 style swaps in its own); `b21_` ones are our own art.
inline const char* MarkerIcon(const Config& config)
{
    if (config.airship) return "fo4_Prydwen";
    if (config.boat && config.rotor) return "fo4_USSConstitution";
    if (config.boat) return "b21_Boat";
    if (config.plane) return "b21_Plane";
    if (config.rotor) return config.hook.beam ? "b21_UFO" : "b21_Helicopter";
    if (!config.fuel && config.rider.pedals) return "b21_Bicycle";
    if (!config.leanNode.empty()) return "b21_Motorcycle";
    if (config.armored) return "b21_Tank";
    return "fo4_Car";
}

// The vehicle menu's Reset vehicle (Vehicles.cpp ResetParked): a flooded one to dry land (the flood reset), a boat onto
// open water, the rest upright on clear ground. None for a wreck or an airship (it is summoned and berthed instead).
enum class ParkedReset { kNone, kDryLand, kWater, kGround };
inline ParkedReset ParkedResetOf(const Config& config, bool wrecked, bool flooded)
{
    if (wrecked || config.airship) return ParkedReset::kNone;
    if (config.boat) return ParkedReset::kWater;
    return flooded ? ParkedReset::kDryLand : ParkedReset::kGround;
}

// The stand-up (Standing) runs on the engine's sit state. Seated, the player is walked out (auto-move) and from
// kStandAskSeconds also asked to stand; the engine returns the state to normal only when the get-up animation ends
// (AIProcess::ProcessGetUp). Anything that interrupts it (a stagger, a hit) leaves the player stuck in between for
// good. So a flooded or wrecked exit is finished at once, and any other that has not finished in
// kStandWatchdogSeconds (a normal one takes about 2.1 s) is forced, both with Actor::StopInteractingQuick.
enum class SitPhase { kNormal, kSeated, kBetween };
enum class StandStep { kWalk, kAskToStand, kWait, kLeft, kForce };
inline constexpr float kStandAskSeconds = 0.75F, kStandWatchdogSeconds = 5.0F;

// The engine's SIT_SLEEP_STATE (0 normal, 3 sitting; 1-2 on the way down, 4 wanting to stand, 5-8 sleep's).
inline SitPhase PhaseOf(std::int32_t sitSleepState)
{
    if (sitSleepState == 0) return SitPhase::kNormal;
    return sitSleepState == 3 ? SitPhase::kSeated : SitPhase::kBetween;
}

inline StandStep NextStandStep(SitPhase phase, float seconds, bool atOnce)
{
    if (phase == SitPhase::kNormal) return StandStep::kLeft;
    if (atOnce || seconds >= kStandWatchdogSeconds) return StandStep::kForce;
    if (phase == SitPhase::kBetween) return StandStep::kWait;
    return seconds >= kStandAskSeconds ? StandStep::kAskToStand : StandStep::kWalk;
}

// A vehicle outruns FO4's cell loading: the loaded grid waits on its middle cells' queued references
// (TES::UpdateCurrentGridCell), falls behind (LOD round the player), then shifts several cells at once. A shift queues
// the new cells' grass on the IO thread (AddCellGrassTask) and removes the old cells' on the main thread
// (BGSGrassManager::RemoveCellGrass); both use one instance shape per grass type and 12x12 cells, which the removal can
// free under the add (a crash at AE +33AC1E, 2 s after leaving an APC). Faster than a sprint, vehicles use the
// engine's high-speed loading, the vertibird's (GameIDs.h UpdateHighSpeedLoadingFlag): the grid keeps up and cells
// attached meanwhile get their grass and clutter only when it ends.
inline constexpr float kFastLoadingOnKmh = 40.0F, kFastLoadingOffKmh = 25.0F;
inline bool FastLoading(bool on, float speedKmh) { return speedKmh > (on ? kFastLoadingOffKmh : kFastLoadingOnKmh); }

// High-speed loading also gives every texture the engine's lowest level (GameIDs.h GetDesiredDegradeLevel), fine
// under a vertibird but blurry on a vehicle and the road beside it. While a vehicle holds it, the level goes by
// distance as on foot: one more per degrade distance the object's near side lies past `from`.
inline std::uint32_t DegradeLevel(Vec3 centre, float radius, Vec3 from, const std::array<float, 2>& distances)
{
    const float past = (centre - from).Length() - radius;
    std::uint32_t level = 0;
    while (level < distances.size() && past > distances[level]) ++level;
    return level;
}

// The cells that kept their grass through high-speed loading: attached when it began and at every update since.
template <class Cell>
void KeepAttached(std::vector<Cell>& kept, const std::vector<Cell>& attached)
{
    std::erase_if(kept, [&](const Cell& cell) { return std::ranges::find(attached, cell) == attached.end(); });
}

// Points beside the seat the stand-up may use, chassis space (game units): right, left, then behind.
inline std::array<Vec3, 3> ExitProbes(Vec3 seat, float sideDistance)
{
    return {seat + kRight * sideDistance, seat - kRight * sideDistance, seat - kForward * sideDistance};
}

inline constexpr float kExitSide = 150.0F;

// Where the next companion rides with `taken` seats beside the driver's full: that seat of `seats`, or kInBack, or nowhere.
// `fits`: a person or a dog; a super mutant, a robot or power armor takes the back where there is one.
inline constexpr std::size_t kInBack = 0;
inline std::optional<std::size_t> RideOf(const Config& config, std::size_t taken, bool fits)
{
    if ((fits || !config.back) && taken + 1 < config.seats.size()) return taken + 1;
    return config.back ? std::optional(kInBack) : std::nullopt;
}

// The vehicle's footprint, chassis space (game units): its FURN's object bounds.
struct Box {
    Vec3 min, max;
    Vec3 Middle() const { return (min + max) * 0.5F; }
};

// A workshop bay's room for one vehicle (game units, Vehicles.cpp Spots): how wide and long, and under a roof how high
// over its origin, which stands on the floor. The carport's bay lies between its middle and its slanted posts (243), its
// floor 830 long, its roof 206 over the floor; the motor pool's between its middle and a side's barricades (487), from
// its back row to its open front (1486).
struct BayRoom {
    float width, length, height = std::numeric_limits<float>::infinity();
};
inline constexpr BayRoom kCarportRoom{240.0F, 830.0F, 202.0F}, kMotorPoolRoom{480.0F, 1480.0F};

inline bool FitsBay(const Box& box, const BayRoom& room)
{
    return box.max.x - box.min.x <= room.width && box.max.y - box.min.y <= room.length && box.max.z <= room.height;
}

// Whether two footprints on the ground, each its Box turned by `heading` (as RotateZ(-heading)) and set at `at`, come
// closer than `gap` (separating axes of the two rectangles; heights ignored). FreeSpot's test of a bay's place.
inline bool FootprintsOverlap(const Box& a, Vec3 aAt, float aHeading, const Box& b, Vec3 bAt, float bHeading, float gap)
{
    const auto corners = [](const Box& box, Vec3 at, float heading) {
        const Basis yaw = RotateZ(-heading);
        return std::array{at + yaw.Apply({box.min.x, box.min.y, 0}), at + yaw.Apply({box.max.x, box.min.y, 0}),
                          at + yaw.Apply({box.max.x, box.max.y, 0}), at + yaw.Apply({box.min.x, box.max.y, 0})};
    };
    const auto ca = corners(a, aAt, aHeading), cb = corners(b, bAt, bHeading);
    const auto separated = [&](Vec3 axis) {
        const auto span = [&](const auto& cs) {
            float lo = Dot(cs[0], axis), hi = lo;
            for (const Vec3 c : cs) lo = std::min(lo, Dot(c, axis)), hi = std::max(hi, Dot(c, axis));
            return std::pair{lo, hi};
        };
        const auto [aLo, aHi] = span(ca);
        const auto [bLo, bHi] = span(cb);
        return aHi + gap <= bLo || bHi + gap <= aLo;
    };
    for (const float heading : {aHeading, bHeading}) {
        const Basis yaw = RotateZ(-heading);
        if (separated(yaw.c0) || separated(yaw.c1)) return false;
    }
    return true;
}

// The perks a terminal's build of a vehicle needs, all of them: its class's, Gun Nut 4 with mounted weapons (Gun Nut 2
// for an advanced aircraft's or a bomber's own guns, 4 for door gunners), Nuclear Physicist 1 when it runs on fusion
// cores. Each rank is a perk of its own (Vehicles.cpp).
enum class BuildPerk : std::uint8_t { kBlacksmith1, kBlacksmith2, kBlacksmith3, kScience2, kScience3, kScience4, kGunNut2, kGunNut4, kNuclearPhysicist1, kArmorer1, kArmorer2, kArmorer3 };

inline std::optional<BuildPerk> ClassPerk(BuildClass c)
{
    switch (c) {
    case BuildClass::kCar:
    case BuildClass::kMotorboat:
    case BuildClass::kLightAircraft: return BuildPerk::kBlacksmith1;
    case BuildClass::kBigRoad:
    case BuildClass::kBigBoat: return BuildPerk::kBlacksmith2;
    case BuildClass::kHeavy: return BuildPerk::kBlacksmith3;
    case BuildClass::kBomber: return BuildPerk::kScience2;
    case BuildClass::kHover: return BuildPerk::kScience3;
    case BuildClass::kAdvancedAircraft:
    case BuildClass::kStrange:
    case BuildClass::kFlagship: return BuildPerk::kScience4;
    default: return std::nullopt;
    }
}

inline std::vector<BuildPerk> BuildPerksOf(const Config& c)
{
    std::vector<BuildPerk> out;
    if (auto perk = ClassPerk(c.buildClass)) {
        // Armorer's ranks follow Blacksmith's in BuildPerk, one for one.
        if (c.armored && *perk <= BuildPerk::kBlacksmith3)
            perk = static_cast<BuildPerk>(static_cast<int>(BuildPerk::kArmorer1) + static_cast<int>(*perk) - static_cast<int>(BuildPerk::kBlacksmith1));
        out.push_back(*perk);
    }
    if (!c.gunners.empty() || (!c.weapons.empty() && c.buildClass != BuildClass::kAdvancedAircraft && c.buildClass != BuildClass::kBomber)) out.push_back(BuildPerk::kGunNut4);
    else if (!c.weapons.empty()) out.push_back(BuildPerk::kGunNut2);
    if (c.fuel && c.fuelType == fuel::Type::kCore) out.push_back(BuildPerk::kNuclearPhysicist1);
    return out;
}

// The Fuel stat's icon (fuel::IconKey); none for a vehicle that burns nothing.
inline std::string FuelIcon(const Config& c) { return c.fuel && c.fuelType != fuel::Type::kItem ? fuel::IconKey(c.fuelType) : ""; }

// The game's ground has friction 0.5, so a driven axle alone slips on such a climb: at low speed every wheel drives.
inline constexpr float kAllWheelKmh = 30.0F, kOwnDriveKmh = 40.0F;

// The drive layout a player picks in Customize (garage): the catalog's own, or every driven wheel of the front axle
// (Havok axle 0), the rear (axle 1) or both. The engine's torque is split evenly over the chosen wheels, so the shares
// still add up to 1: all-wheel drive spreads the same power, it does not add any.
enum class DriveLayout : std::uint8_t { kOwn, kFront, kRear, kAll };

inline bool DrivenIn(const Wheel& w, DriveLayout layout)
{
    return w.driven && (layout == DriveLayout::kAll || w.axle == (layout == DriveLayout::kFront ? 0 : 1));
}

// A choice only for a wheeled ground vehicle with two driven wheels on each axle: two-wheelers, sidecars, tricycles,
// tracked, pedalled, flying, floating and hover vehicles keep theirs.
inline bool DriveChoosable(const Config& c)
{
    if (c.plane || c.rotor || c.boat || c.hover || c.airship || !c.tracks.empty() || c.skidSteer || !c.leanNode.empty() || c.rider.pedals)
        return false;
    const auto on = [&](int axle) { return std::ranges::count_if(c.wheels, [&](const Wheel& w) { return w.driven && w.axle == axle; }); };
    return on(0) >= 2 && on(1) >= 2;
}

inline float DriveShare(const Config& c, std::size_t wheel, float speedKmh, DriveLayout layout = DriveLayout::kOwn)
{
    const auto& w = c.wheels[wheel];
    if (layout != DriveLayout::kOwn && DriveChoosable(c)) {
        const auto n = std::ranges::count_if(c.wheels, [&](const Wheel& x) { return DrivenIn(x, layout); });
        if (n) return DrivenIn(w, layout) ? 1.0F / float(n) : 0.0F;
    }
    const auto drivable = std::ranges::count_if(c.wheels, &Wheel::driven);
    const float equal = w.driven && drivable ? 1.0F / float(drivable) : 0.0F, own = w.torqueRatio;
    if (own < 0) return equal;
    const bool driven = std::any_of(c.wheels.begin(), c.wheels.end(), [](const Wheel& x) { return x.torqueRatio != 0.0F; });
    if (!driven) return own;
    return std::lerp(equal, own, std::clamp((std::abs(speedKmh) - kAllWheelKmh) / (kOwnDriveKmh - kAllWheelKmh), 0.0F, 1.0F));
}

// What the catalog's own drive is at speed (past the low-speed all-wheel help): front, rear or all; kOwn when no wheel
// drives.
inline DriveLayout OwnLayout(const Config& c)
{
    bool front = false, rear = false;
    for (std::size_t i = 0; i < c.wheels.size(); ++i)
        if (DriveShare(c, i, kOwnDriveKmh) > 0.0F) (c.wheels[i].axle == 0 ? front : rear) = true;
    return front && rear ? DriveLayout::kAll : front ? DriveLayout::kFront : rear ? DriveLayout::kRear : DriveLayout::kOwn;
}

inline std::string_view LayoutName(DriveLayout layout)
{
    return layout == DriveLayout::kFront ? "Front" : layout == DriveLayout::kRear ? "Rear" : layout == DriveLayout::kAll ? "All wheels" : "Default";
}

// A build terminal's stats box for a vehicle, in this order: health, top speed, fuel (and its use), trunk, seats, guns,
// rider cover and mass. Every vehicle has every row, so two vehicles' rows line up for `Compared`.
inline std::vector<Stat> VehicleStats(const Config& c)
{
    const float kmh = c.airship ? std::max(c.airship->cruise, c.airship->boost) * 3.6F
        : c.rotor               ? c.rotor->flight.boost * 3.6F
        : c.plane               ? c.flight.topSpeed * 3.6F
        : c.boat                ? c.boat->topSpeedKmh
        : c.hover               ? c.hover->topSpeedKmh
                                : c.physics.topSpeedKmh;
    const std::string fuelName = !c.fuel                          ? i18n::Text("None")
                               : c.fuelType == fuel::Type::kOil     ? i18n::Text("Oil")
                               : c.fuelType == fuel::Type::kCoolant ? i18n::Text("Coolant")
                               : c.fuelType == fuel::Type::kItem    ? i18n::Text("Item")
                                                                    : i18n::Text("Fusion core");
    const auto whole = [](float v) { return static_cast<int>(std::lround(v)); };
    const auto guns = static_cast<int>(c.weapons.size() + c.gunners.size());
    const float fuelUse = c.fuel ? c.fuelRate : 0.0F;
    std::vector<Stat> out;
    out.push_back({i18n::Text("Health"), std::to_string(c.health), static_cast<float>(c.health)});
    out.push_back({i18n::Text("Top speed"), i18n::Format("{} km/h", whole(kmh)), kmh});
    out.push_back({.label = i18n::Text("Fuel"), .value = fuelName, .icon = FuelIcon(c)});
    // Per half hour at full load: a car's is 1.
    out.push_back({i18n::Text("Fuel use"), c.fuel ? i18n::Format("{:.1f}", fuelUse) : i18n::Text("None"), fuelUse, false, 1});
    out.push_back({i18n::Text("Trunk"), c.trunk > 0 ? std::to_string(whole(c.trunk)) : i18n::Text("None"), c.trunk});
    out.push_back({i18n::Text("Seats"), std::to_string(c.seats.size()), static_cast<float>(c.seats.size())});
    out.push_back({i18n::Text("Guns"), std::to_string(guns), static_cast<float>(guns)});
    // The share of the riders' damage the hull takes for them (`armor`).
    out.push_back({i18n::Text("Rider cover"), i18n::Format("{}%", whole(c.armor * 100.0F)), c.armor * 100.0F});
    out.push_back({i18n::Text("Mass"), i18n::Format("{} kg", whole(c.physics.mass)), c.physics.mass, false});
    if (const auto own = OwnLayout(c); DriveChoosable(c) && own != DriveLayout::kOwn) out.push_back({.label = i18n::Text("Drive"), .value = i18n::Text(LayoutName(own))});
    return out;
}

// The camera's place on the line from the driver's eye `from` to `to` (chassis space) kept out of the vehicle's
// bounds grown by `margin`: from an eye inside them it goes out to where the line leaves them, from one outside it is
// pulled back to where the line enters them. The engine's camera casts pass through the chassis (it is in the
// camera's collision group), so a short chase view would sit inside the hull.
inline Vec3 OutOfBox(const Box& box, Vec3 from, Vec3 to, float margin)
{
    const Vec3 grow{margin, margin, margin}, lo = box.min - grow, hi = box.max + grow;
    const auto inside = [&](Vec3 p) { return p.x > lo.x && p.x < hi.x && p.y > lo.y && p.y < hi.y && p.z > lo.z && p.z < hi.z; };
    if (!inside(to)) return to;
    const Vec3 line = to - from;
    float enters = -std::numeric_limits<float>::infinity(), leaves = std::numeric_limits<float>::infinity();
    for (const auto axis : {&Vec3::x, &Vec3::y, &Vec3::z}) {
        if (std::abs(line.*axis) < 1e-6F) continue;
        const float a = (lo.*axis - from.*axis) / line.*axis, b = (hi.*axis - from.*axis) / line.*axis;
        enters = std::max(enters, std::min(a, b));
        leaves = std::min(leaves, std::max(a, b));
    }
    // A line of no length (the camera pulled all the way in to the eye) has no way out: 0 * inf would be NaN.
    if (std::isinf(leaves)) return to;
    return from + line * (inside(from) ? leaves : enters);
}

// How far along `direction` (a unit vector, the box's frame) a line from `from` enters `box`: 0 from inside it, none
// when it misses or the box is behind.
inline std::optional<float> RayEnters(const Box& box, Vec3 from, Vec3 direction)
{
    float enters = 0.0F, leaves = std::numeric_limits<float>::infinity();
    for (const auto axis : {&Vec3::x, &Vec3::y, &Vec3::z}) {
        if (std::abs(direction.*axis) < 1e-6F) {
            if (from.*axis < box.min.*axis || from.*axis > box.max.*axis) return std::nullopt;
            continue;
        }
        const float a = (box.min.*axis - from.*axis) / direction.*axis, b = (box.max.*axis - from.*axis) / direction.*axis;
        enters = std::max(enters, std::min(a, b));
        leaves = std::min(leaves, std::max(a, b));
    }
    return enters <= leaves ? std::optional(enters) : std::nullopt;
}

// How far `point` is from `box` (0 inside it), the box's frame.
inline float BoxDistance(const Box& box, Vec3 point)
{
    const Vec3 nearest{std::clamp(point.x, box.min.x, box.max.x), std::clamp(point.y, box.min.y, box.max.y), std::clamp(point.z, box.min.z, box.max.z)};
    return (point - nearest).Length();
}

// The activate pick never names a precombined wreck (its collision is part of the cell's combined meshes, with no
// reference to find), so one is aimed at by its object bounds: the line from the camera enters them and the player's
// waist is within kWreckAimReach of them (a wreck may hang over the ground or be sunk in it). Reach is measured from
// the player, not the entry point: a third-person camera beside a large wreck can sit inside its bounds. Returns the
// distance along the line, for picking the nearest; all in the bounds' frame.
inline constexpr float kWreckAimReach = 80.0F, kWaistHeight = 60.0F;

inline std::optional<float> AimEnters(const Box& box, Vec3 eye, Vec3 look, Vec3 waist)
{
    if (BoxDistance(box, waist) > kWreckAimReach) return std::nullopt;
    return RayEnters(box, eye, look);
}

// What the chase camera lets through (else it zooms in at every trunk): trees and bushes. Vanilla ones are STATs
// whose model sits under Landscape\Trees or Landscape\Plants (the one TREE record is a test object). Most are on
// L_STATIC, so a hit's layer cannot tell them from a building, and a precombined one has no reference to ask. So a
// hit is a tree's when it lies inside the tree's object bounds, turned, scaled and grown by kTreeMargin. That also
// passes a static inside a canopy's bounds; terrain and ground are picked separately, so those still block.
inline bool IsTreeModel(std::string_view model)
{
    std::string path(model);
    for (char& c : path) c = c == '/' ? '\\' : static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return path.find("landscape\\trees\\") != std::string::npos || path.find("landscape\\plants\\") != std::string::npos;
}

struct Tree {
    Vec3 at;
    float heading, scale;
    Box bounds;
};
inline constexpr float kTreeMargin = 20.0F;

// shortcut: heading only; a tree leaning on its X or Y axis keeps its upright box, whose margin and size take the lean.
inline bool InTree(const Tree& tree, Vec3 point)
{
    const Vec3 local = RotateZ(-tree.heading).ApplyInverse(point - tree.at) * (1.0F / (tree.scale > 0 ? tree.scale : 1.0F));
    return local.x >= tree.bounds.min.x - kTreeMargin && local.x <= tree.bounds.max.x + kTreeMargin &&
        local.y >= tree.bounds.min.y - kTreeMargin && local.y <= tree.bounds.max.y + kTreeMargin &&
        local.z >= tree.bounds.min.z - kTreeMargin && local.z <= tree.bounds.max.z + kTreeMargin;
}

inline bool InTrees(const std::vector<Tree>& trees, Vec3 point)
{
    return std::ranges::any_of(trees, [&](const Tree& tree) { return InTree(tree, point); });
}

// Whether the camera passes a hit at `fraction` of a ray of `rayLength`: one inside a tree, unless it is the ground's
// own, which `ground` (the fraction the terrain and ground layers alone are hit at on that ray) says when it is the
// same surface, to within kSameSurface units.
inline constexpr float kSameSurface = 2.0F;
inline bool ThroughHit(bool inTree, std::optional<float> ground, float fraction, float rayLength)
{
    return inTree && !(ground && (*ground - fraction) * rayLength <= kSameSurface);
}

// The point of the footprint's outline nearest `p` (`p` itself inside it), at `p`'s height.
inline Vec3 NearestOnFootprint(const Box& box, Vec3 p)
{
    return {std::clamp(p.x, box.min.x, box.max.x), std::clamp(p.y, box.min.y, box.max.y), p.z};
}

// The same in the world, for a vehicle at `origin` turned by `chassis`: where a melee attacker at `p` measures its reach
// to a rider inside the hull.
inline Vec3 NearestOnHull(const Box& box, const Basis& chassis, Vec3 origin, Vec3 p)
{
    return origin + chassis.Apply(NearestOnFootprint(box, chassis.ApplyInverse(p - origin)));
}

// With no room beside the seat the driver is teleported out to the first of these with room: the middles of the
// footprint's sides and ends and its corners, grown by each of kRingGaps, at its floor, nearest the seat first.
inline constexpr std::array<float, 2> kRingGaps{60.0F, 200.0F};

inline std::vector<Vec3> RingProbes(const Box& box, Vec3 seat)
{
    const Vec3 mid = box.Middle();
    std::vector<Vec3> ring;
    for (const float gap : kRingGaps) {
        const float xs[] = {box.min.x - gap, mid.x, box.max.x + gap};
        const float ys[] = {box.min.y - gap, mid.y, box.max.y + gap};
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j)
                if (i != 1 || j != 1) ring.push_back({xs[i], ys[j], box.min.z});
    }
    const auto away = [&](Vec3 p) { return (p.x - seat.x) * (p.x - seat.x) + (p.y - seat.y) * (p.y - seat.y); };
    std::ranges::stable_sort(ring, {}, away);
    return ring;
}

// A navmesh point closer to the footprint than this is under the vehicle's edge.
inline constexpr float kStandClearance = 20.0F;

inline bool OffFootprint(const Box& box, Vec3 p)
{
    return p.x < box.min.x - kStandClearance || p.x > box.max.x + kStandClearance || p.y < box.min.y - kStandClearance ||
        p.y > box.max.y + kStandClearance;
}

enum class ExitWay { kNone, kBeside, kRing, kRoof, kNavmesh };

struct ExitPlace {
    ExitWay way = ExitWay::kNone;
    Vec3 spot;
};

// Getting out never fails while there is anywhere to stand: beside the seat (the stand-up), else teleported to the
// first ring probe with room, else onto the roof (a spot below the footprint's middle height is the ground under it,
// seen through a gap), else to the navmesh point nearest a ring probe that is off the footprint. kNone keeps the
// driver in. `room(probe)` is the floor at a probe with room to stand on it, `navmesh(probe)` the nearest navmesh
// point; both chassis space.
template <class Room, class Navmesh>
ExitPlace ChooseExit(Vec3 seat, const Box& box, Room&& room, Navmesh&& navmesh)
{
    for (const auto probe : ExitProbes(seat, kExitSide))
        if (const auto at = room(probe)) return {ExitWay::kBeside, *at};
    const auto ring = RingProbes(box, seat);
    for (const auto probe : ring)
        if (const auto at = room(probe)) return {ExitWay::kRing, *at};
    const Vec3 mid = box.Middle();
    if (const auto at = room(Vec3{mid.x, mid.y, box.max.z}); at && at->z >= mid.z) return {ExitWay::kRoof, *at};
    for (const auto probe : ring)
        if (const auto at = navmesh(probe); at && OffFootprint(box, *at)) return {ExitWay::kNavmesh, *at};
    return {};
}

// --- Unstuck ----------------------------------------------------------------------------------------------

// Held kUnstuckHoldSeconds below kUnstuckMaxKmh, the unstuck key moves the vehicle off its spot, since righting it in
// place would leave it stuck. It goes back along its trail to the newest clean pose (ChooseTrail), else to the nearest
// clear spot round it (ChooseUnstuck), heading kept, set down upright kUnstuckDrop above the ground so it drops onto
// its wheels; then it rests for the cooldown.
inline constexpr float kUnstuckHoldSeconds = 0.5F, kUnstuckCooldownSeconds = 3.0F, kUnstuckMaxKmh = 20.0F, kUnstuckDrop = 20.0F;
// The ground it is set on: a plane fitted to picks over the footprint, no steeper than kUnstuckMaxSlope (rise per
// unit), with no pick further than kUnstuckBump off it (a rock, a wall, a wreck or a ditch under the vehicle). The
// fit takes up part of a step: one under a whole side of the footprint is off it by a third of its height.
inline constexpr float kUnstuckMaxSlope = 0.4F, kUnstuckBump = 15.0F;
// Picks start this far above where the vehicle's top would be and reach kUnstuckDepth below its origin.
inline constexpr float kUnstuckHeadroom = 30.0F, kUnstuckDepth = 1000.0F;
// Space left between the footprint where the vehicle is and where it is moved to.
inline constexpr float kUnstuckGap = 30.0F;
// The ring search: rings this far apart, out to this far.
inline constexpr float kResetStep = 150.0F, kResetReach = 2000.0F;
// The box at a spot must be clear (Vehicles.cpp BoxClear) from this far over its bottom: the ground below is
// FootprintGround's, which takes bumps up to kUnstuckBump.
inline constexpr float kClearFloor = 30.0F;
// The flood reset's search (ChooseDryLand): how far out and how far apart, the most a resting place may slope and
// how far above the water's surface its ground must be.
inline constexpr float kDryLandStep = 200.0F, kDryLandReach = 4000.0F, kDryLandMaxSlope = 0.1F, kDryMargin = 5.0F;

// A key that does its thing once it has been held `seconds`, once a hold.
struct HoldKey {
    bool down = false, fired = false;
    float held = 0;
    void Press(bool isDown)
    {
        down = isDown;
        if (!isDown) held = 0, fired = false;
    }
    bool Step(float dt, float seconds)
    {
        if (!down || fired) return false;
        held += dt;
        return held >= seconds && (fired = true);
    }
};

// The footprint's points the ground is picked at, chassis x and y: three across, five along.
inline std::vector<Vec3> FootprintSamples(const Box& box)
{
    std::vector<Vec3> points;
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 5; ++j)
            points.push_back({box.min.x + (box.max.x - box.min.x) * float(i) / 2.0F, box.min.y + (box.max.y - box.min.y) * float(j) / 4.0F, 0});
    return points;
}

// Offsets round a point, nearest first: the point, then rings `step` apart out to `reach`, with points about `step`
// apart round each.
inline std::vector<Vec3> RingOffsets(float step, float reach)
{
    std::vector<Vec3> offsets{{}};
    for (int ring = 1; float(ring) * step <= reach; ++ring) {
        const float radius = float(ring) * step;
        const int count = int(std::ceil(2.0F * std::numbers::pi_v<float> * radius / step));
        for (int i = 0; i < count; ++i) {
            const float angle = 2.0F * std::numbers::pi_v<float> * float(i) / float(count);
            offsets.push_back({radius * std::cos(angle), radius * std::sin(angle), 0});
        }
    }
    return offsets;
}

// Where the ring search may put the origin, chassis x and y from where it is stuck, nearest first: RingOffsets out to
// kResetReach, less every spot whose footprint (plus kUnstuckGap) overlaps the one it is stuck in.
inline std::vector<Vec3> ResetOffsets(const Box& box)
{
    const float width = box.max.x - box.min.x + kUnstuckGap, length = box.max.y - box.min.y + kUnstuckGap;
    auto offsets = RingOffsets(kResetStep, kResetReach);
    std::erase_if(offsets, [&](Vec3 p) { return std::abs(p.x) < width && std::abs(p.y) < length; });
    return offsets;
}

// The least-squares plane through ground points: its height at `middle` and its rise per unit along x and y.
struct GroundFit {
    Vec3 middle;
    float slopeX = 0, slopeY = 0;
    // The furthest any point is above or below it.
    float worst = 0;
    float At(float x, float y) const { return middle.z + slopeX * (x - middle.x) + slopeY * (y - middle.y); }
};

inline GroundFit FitGround(const std::vector<Vec3>& points)
{
    GroundFit fit;
    if (points.empty()) return fit;
    for (const auto p : points) fit.middle = fit.middle + p * (1.0F / float(points.size()));
    float xx = 0, yy = 0, xy = 0, xz = 0, yz = 0;
    for (const auto p : points) {
        const Vec3 d = p - fit.middle;
        xx += d.x * d.x, yy += d.y * d.y, xy += d.x * d.y, xz += d.x * d.z, yz += d.y * d.z;
    }
    if (const float det = xx * yy - xy * xy; std::abs(det) > 1e-6F) {
        fit.slopeX = (xz * yy - yz * xy) / det;
        fit.slopeY = (yz * xx - xz * xy) / det;
    }
    for (const auto p : points) fit.worst = std::max(fit.worst, std::abs(p.z - fit.At(p.x, p.y)));
    return fit;
}

// Axes standing on the fitted ground: up along its normal, forward still along +Y seen from above.
inline Basis UprightOn(const GroundFit& g)
{
    const auto unit = [](Vec3 v) { return v * (1.0F / v.Length()); };
    const Vec3 up = unit({-g.slopeX, -g.slopeY, 1}), right = unit({1, 0, g.slopeX});
    return {right, {up.y * right.z - up.z * right.y, up.z * right.x - up.x * right.z, up.x * right.y - up.y * right.x}, up};
}

struct UnstuckPlace {
    // Where the origin goes and its axes. ChooseUnstuck works in the frame turned to the vehicle's heading, origin
    // where it is now; FindUnstuck (Vehicles.cpp) hands them back in the world.
    Vec3 origin;
    Basis axes;
};

// The ground under the footprint with the origin moved by `offset`, in the footprint's own x and y; none where part of
// it has none. `ground(x, y, top)` is the height of the first surface under (x, y) picked down from `top`. The middle
// is picked from above the vehicle's current top (it may lie on its side or roof), the rest from above the top it
// would have there. With `water` (the surface's height over the origin) ground less than kDryMargin above it is none.
// shortcut: 15 picks a footprint, so a post between them is missed; BoxClear's lines cross it above kClearFloor.
template <class Ground>
std::optional<std::vector<Vec3>> FootprintGround(const Box& box, Ground& ground, Vec3 offset, std::optional<float> water = std::nullopt)
{
    const Vec3 middle = box.Middle();
    const auto wet = [&](std::optional<float> height) { return !height || (water && *height < *water + kDryMargin); };
    const auto centre = ground(offset.x + middle.x, offset.y + middle.y, water.value_or(0.0F) + box.max.z + kUnstuckHeadroom);
    if (wet(centre)) return std::nullopt;
    std::vector<Vec3> hits;
    for (const auto s : FootprintSamples(box)) {
        const float climb = kUnstuckMaxSlope * std::hypot(s.x - middle.x, s.y - middle.y);
        const auto height = ground(offset.x + s.x, offset.y + s.y, *centre + box.max.z + kUnstuckHeadroom + climb);
        if (wet(height)) return std::nullopt;
        hits.push_back({s.x, s.y, *height});
    }
    return hits;
}

// The vehicle with its origin moved by `offset`, upright on the ground fitted under its footprint: none where part of
// it has no ground, the ground is steeper than kUnstuckMaxSlope, or a pick is further than kUnstuckBump off it.
template <class Ground>
std::optional<UnstuckPlace> PlaceOn(const Box& box, Ground&& ground, Vec3 offset)
{
    const auto hits = FootprintGround(box, ground, offset);
    if (!hits) return std::nullopt;
    const auto fit = FitGround(*hits);
    if (std::hypot(fit.slopeX, fit.slopeY) > kUnstuckMaxSlope || fit.worst > kUnstuckBump) return std::nullopt;
    return UnstuckPlace{{offset.x, offset.y, fit.At(0, 0)}, UprightOn(fit)};
}

// The ring search: the nearest of ResetOffsets where PlaceOn sets the vehicle and `clear(place)` finds nothing in its
// box (statics, vehicles, actors: Vehicles.cpp BoxClear). Never where it is stuck; nowhere when no spot in reach is
// clear.
template <class Ground, class Clear>
std::optional<UnstuckPlace> ChooseUnstuck(const Box& box, Ground&& ground, Clear&& clear)
{
    for (const auto offset : ResetOffsets(box))
        if (auto place = PlaceOn(box, ground, offset); place && clear(*place)) return place;
    return std::nullopt;
}

// A lone workshop terminal's ground for a new vehicle (Vehicles.cpp NearTerminal), as the unstuck ring search but with
// two boxes: `level`, the footprint that must stand on level ground (PlaceOn's test), and `room`, the bounds that must
// be clear (`clear`) and that keep the ring off the terminal. An aircraft's bounds take in its rotor disc or wings,
// over the ground, so its level footprint is the middle half of them, where its gear stands (LevelFootprint); the
// whole rotor disc almost never finds level ground. `stats` counts why spots were passed over, for the log.
struct GroundSearch {
    int tried = 0, noGround = 0, notLevel = 0, notClear = 0;
    float steepest = 0, roughest = 0;
};

inline Box LevelFootprint(const Box& bounds, bool aircraft)
{
    if (!aircraft) return bounds;
    const Vec3 middle = bounds.Middle(), half{(bounds.max.x - bounds.min.x) * 0.25F, (bounds.max.y - bounds.min.y) * 0.25F, 0};
    return {{middle.x - half.x, middle.y - half.y, bounds.min.z}, {middle.x + half.x, middle.y + half.y, bounds.max.z}};
}

template <class Ground, class Clear>
std::optional<UnstuckPlace> ChooseOpenGround(const Box& level, const std::vector<Vec3>& offsets, Ground&& ground, Clear&& clear, GroundSearch& stats)
{
    for (const auto offset : offsets) {
        ++stats.tried;
        const auto hits = FootprintGround(level, ground, offset);
        if (!hits) {
            ++stats.noGround;
            continue;
        }
        const auto fit = FitGround(*hits);
        const float slope = std::hypot(fit.slopeX, fit.slopeY);
        stats.steepest = std::max(stats.steepest, slope);
        stats.roughest = std::max(stats.roughest, fit.worst);
        if (slope > kUnstuckMaxSlope || fit.worst > kUnstuckBump) {
            ++stats.notLevel;
            continue;
        }
        const UnstuckPlace place{{offset.x, offset.y, fit.At(0, 0)}, UprightOn(fit)};
        if (clear(place)) return place;
        ++stats.notClear;
    }
    return std::nullopt;
}

template <class Ground, class Clear>
std::optional<UnstuckPlace> ChooseOpenGround(const Box& level, const Box& room, Ground&& ground, Clear&& clear, GroundSearch& stats)
{
    return ChooseOpenGround(level, ResetOffsets(room), ground, clear, stats);
}

// A restored wreck's vehicle beside its precombined hulk (Repair.cpp RestoreWreck): the lone terminal's search, so an
// aircraft needs level ground only where its gear stands. Through the unstuck search (its whole bounds level) a
// vertibird's 1632 by 1193 rotor disc found no spot on any crash site (2026-12-11). Every vehicle looks round the
// player first (`player`, in the wreck's frame: where they stand is walkable), nearest them first, then round the
// wreck (ResetOffsets); every spot within kResetReach of the wreck and off its footprint, facing the wreck's way.
inline std::vector<Vec3> BesideOffsets(const Box& bounds, Vec3 player)
{
    const float width = bounds.max.x - bounds.min.x + kUnstuckGap, length = bounds.max.y - bounds.min.y + kUnstuckGap;
    auto offsets = RingOffsets(kResetStep, kResetReach);
    for (auto& p : offsets) p = {p.x + player.x, p.y + player.y, 0};
    std::erase_if(offsets, [&](Vec3 p) { return std::hypot(p.x, p.y) > kResetReach || (std::abs(p.x) < width && std::abs(p.y) < length); });
    const auto round = ResetOffsets(bounds);
    offsets.insert(offsets.end(), round.begin(), round.end());
    return offsets;
}

template <class Ground, class Clear>
std::optional<UnstuckPlace> ChooseRoomBeside(const Box& bounds, bool aircraft, Vec3 player, Ground&& ground, Clear&& clear, GroundSearch& stats)
{
    return ChooseOpenGround(LevelFootprint(bounds, aircraft), BesideOffsets(bounds, player), ground, clear, stats);
}

// The poses the vehicle drove through cleanly, oldest first: one each kTrailSpacing travelled while it is upright (up
// within 30 degrees) and held up as it drives (every wheel on the ground; a hover car on its cushion, a boat afloat,
// an aircraft in the air), the last kTrailLength kept (about 40 m). Spaced by distance, not time, so wheels spinning
// in a ditch add nothing and the poses before it stay.
inline constexpr float kTrailSpacing = 100.0F, kTrailUprightCos = 0.866F;
inline constexpr std::size_t kTrailLength = 40;

struct TrailPose {
    Vec3 origin;
    float heading = 0;
    // On its wheels: set back on the ground fitted under it there. Riding, afloat or flying: put back level at its origin.
    bool grounded = true;
};

struct Trail {
    std::vector<TrailPose> poses;
    void Step(const TrailPose& pose, bool held, float uprightCos)
    {
        if (!held || uprightCos < kTrailUprightCos) return;
        if (!poses.empty() && (pose.origin - poses.back().origin).Length() < kTrailSpacing) return;
        poses.push_back(pose);
        if (poses.size() > kTrailLength) poses.erase(poses.begin());
    }
};

// The farthest a corner of the footprint is from its origin, seen from above.
inline float FootprintReach(const Box& box) { return std::hypot(std::max(-box.min.x, box.max.x), std::max(-box.min.y, box.max.y)); }

// The newest trail pose whose footprint, whichever way either faces, is off the one it is stuck in (their FootprintReach
// circles apart, plus kUnstuckGap: the chassis and its riders are never in the way) and where `place(pose)` sets it
// (the ground and its box clear: Vehicles.cpp), with its index in the trail.
struct TrailPick {
    std::size_t index;
    UnstuckPlace place;
};

template <class Place>
std::optional<TrailPick> ChooseTrail(const Trail& trail, const Box& box, Vec3 stuck, Place&& place)
{
    for (std::size_t i = trail.poses.size(); i-- > 0;)
        if ((trail.poses[i].origin - stuck).Length() >= 2.0F * FootprintReach(box) + kUnstuckGap)
            if (auto spot = place(trail.poses[i])) return TrailPick{i, *spot};
    return std::nullopt;
}

// A parked vehicle is keyframed where its reference stands (Settle), so one placed in the air (console placeatme, a
// restored wreck's spot) would hang there. Where it stands, in ChooseUnstuck's frame: its bounds' bottom on the ground
// fitted under its footprint, upright on it (level on the highest pick where the ground is too steep or rough to fit).
// None when nothing is under it or it already rests: bottom within kRestAbove over and kRestBelow under that ground (a
// driven vehicle parks with its suspension sagged), and `up` within kRestTiltCos of the ground's, since a level
// reference loaded on a slope has one end in it. `over`: a hover car's ride height over ground or water.
inline constexpr float kRestAbove = 8.0F, kRestBelow = 30.0F, kRestTiltCos = 0.9986F;  // 3 degrees

template <class Ground>
std::optional<UnstuckPlace> ChooseRest(const Box& box, Ground&& ground, float over = 0.0F, Vec3 up = kUp)
{
    const auto hits = FootprintGround(box, ground, {});
    if (!hits) return std::nullopt;
    const auto fit = FitGround(*hits);
    const bool fits = std::hypot(fit.slopeX, fit.slopeY) <= kUnstuckMaxSlope && fit.worst <= kUnstuckBump;
    const float under = (fits ? fit.At(0, 0) : std::ranges::max(*hits, {}, &Vec3::z).z) + over;
    // On rough ground a wheel on a rock or a rotor over a wall is no sign of sinking: only a vehicle above all of it
    // is moved, else a landed vertibird would be lifted by its rotor's reach.
    const bool square = !fits || Dot(up, UprightOn(fit).c2) >= kRestTiltCos;
    if (const float gap = box.min.z - under; gap <= kRestAbove && (gap >= -kRestBelow || !fits) && square) return std::nullopt;
    return UnstuckPlace{{0, 0, under - box.min.z}, fits ? UprightOn(fit) : Basis{}};
}

// --- Water ------------------------------------------------------------------------------------------------

// Water FloodDepth above the vehicle's origin floods it: the engine dies, the riders get out (onto dry land where
// ChooseDryLand finds some) and the vehicle offers only a reset, which moves it onto dry land. A catalog's
// `flood_depth` is where the engine takes in air; without one, half the vehicle's `height` (its bounds' top over the
// origin), about a car's bonnet. The seat marker is no measure: it is the sit animation's root, 1 to 30 units over the
// floor of most models.
inline float FloodDepth(const Config& c, float height) { return c.floodDepth.value_or(height * 0.5F); }
inline bool Flooded(std::optional<float> water, float originZ, float floodDepth) { return water && *water - originZ >= floodDepth; }

// Whether a body whose collision filter info is `filter` is on one of `layers` (bits by COL_LAYER). FO4's layer-masked
// pick lets through any body with no group bits (the top 16 bits 0) whatever its layer, so a NIF's leftover static
// body (filter 0x00000001, e.g. a PhysicsMerged node) would read as water.
inline bool LayerIn(std::uint64_t layers, std::uint32_t filter) { return (layers >> (filter & 0x7F)) & 1; }

// The first standing water's surface picked down from `top` to `bottom` (heights). `pick(top, bottom)` gives the next
// L_WATER hit's height and whether it is standing water; the rest are passed. L_WATER also holds the volumes of
// waterfalls and river current zones: TESObjectREFR::InitHavok gives a reference with currents a bhkWaterfall, whose
// GetWaterHeight is 0 and GetIsSwimmable false, and such a volume can stand hundreds of units over a river bank.
template <class Pick>
std::optional<float> StandingWater(float top, float bottom, Pick&& pick)
{
    constexpr int kMostPassed = 8;
    for (int i = 0; i <= kMostPassed && top > bottom; ++i) {
        const std::optional<std::pair<float, bool>> hit = pick(top, bottom);
        if (!hit) return std::nullopt;
        if (hit->second) return hit->first;
        top = hit->first - 1.0F;
    }
    return std::nullopt;
}

// An aircraft in flight is never flooded: with no wheel down it flies while it moves faster than kAfloatSpeed (m/s) or
// a powered rotor holds it up, and rests on water only once nearly still with nothing holding it. Water picked under
// one in flight is not water it sits in: stray L_WATER volumes turn up high over converted worlds.
inline constexpr float kAfloatSpeed = 2.0F;
inline bool InFlight(bool aircraft, bool wheelsDown, float speed, bool lifted) { return aircraft && !wheelsDown && (lifted || speed > kAfloatSpeed); }

// The wake is the engine's own wading trail. Each frame the water-displacement simulation
// (ImageSpaceEffectWaterDisplacement::Render) draws every queued pair as a stroke about 10 units wide, from the last
// point to this one. Points are in the quad's units: the offset from the player over the 1024-unit quad round them, as
// TESWaterSystem::UpdateActorInWater queues a wading actor. A moving stroke's waves spread into a V behind it; a slow
// hull leaves a faint wake. TESWaterSystem::AddRipple is no use: it queues a fixed +X +Y stroke, which leaves long
// straight streaks.
inline constexpr float kWakeQuad = 1024.0F, kWakeQuadReach = 500.0F, kWakeJump = 200.0F;
struct WakeStroke {
    float x, y, lastX, lastY;
};
// None for a point beyond the quad round the player, one that jumped (a teleport, a reset) or one standing still.
inline std::optional<WakeStroke> WakeStrokeOf(Vec3 last, Vec3 now, Vec3 player)
{
    const auto inQuad = [&](Vec3 p) { return std::abs(p.x - player.x) < kWakeQuadReach && std::abs(p.y - player.y) < kWakeQuadReach; };
    const float moved = std::hypot(now.x - last.x, now.y - last.y);
    if (!inQuad(now) || !inQuad(last) || moved > kWakeJump || moved < 0.01F) return std::nullopt;
    return WakeStroke{(now.x - player.x) / kWakeQuad, (now.y - player.y) / kWakeQuad, (last.x - player.x) / kWakeQuad, (last.y - player.y) / kWakeQuad};
}
// Where on the waterline (chassis space, z 0) the wake comes from: the stem and the transom's corners, with a point
// every kWakeSpacing between them on a wide stern (up to kMaxWakePoints in all), so a bigger hull leaves a wider wake.
inline constexpr float kWakeSpacing = 60.0F;
inline constexpr std::size_t kMaxWakePoints = 7;
inline std::vector<Vec3> WakePoints(const Box& hull)
{
    const float width = hull.max.x - hull.min.x;
    const auto stern = std::clamp<std::size_t>(static_cast<std::size_t>(width / kWakeSpacing) + 1, 2, kMaxWakePoints - 1);
    std::vector<Vec3> points{{hull.Middle().x, hull.max.y, 0}};
    for (std::size_t i = 0; i < stern; ++i)
        points.push_back({hull.min.x + width * static_cast<float>(i) / static_cast<float>(stern - 1), hull.min.y, 0});
    return points;
}

// Where a flooded vehicle (or its riders) may go, chassis x and y from where it is, nearest first: where it is, then
// rings kDryLandStep apart out to `reach`, with points about kDryLandStep apart round each.
inline std::vector<Vec3> DryLandOffsets(float reach = kDryLandReach) { return RingOffsets(kDryLandStep, reach); }

// The nearest of DryLandOffsets where the whole footprint stands on ground above `water` (the surface's height over
// the origin) that is clear as ChooseUnstuck's and nearly level: a parked vehicle is not simulated, so it is set down
// level, on the highest of its picks, where it stays. `ground` as ChooseUnstuck's.
// shortcut: dry is "above this water's surface"; ground beside a higher pond nearby counts as dry.
template <class Ground>
std::optional<Vec3> ChooseDryLand(const Box& box, Ground&& ground, float water, float reach = kDryLandReach)
{
    for (const auto offset : DryLandOffsets(reach)) {
        const auto hits = FootprintGround(box, ground, offset, water);
        if (!hits) continue;
        const auto fit = FitGround(*hits);
        if (std::hypot(fit.slopeX, fit.slopeY) > kDryLandMaxSlope || fit.worst > kUnstuckBump) continue;
        return Vec3{offset.x, offset.y, std::ranges::max(*hits, {}, &Vec3::z).z};
    }
    return std::nullopt;
}

// The heading a vehicle keeps when it is set upright: its forward's, unless that points up or down (on its nose or
// tail), when it is the way its roof faces, turned as tipping it back onto its wheels would turn it.
inline float UprightHeading(const Basis& chassis)
{
    if (std::hypot(chassis.c1.x, chassis.c1.y) >= 0.5F) return Heading(chassis.c1);
    return Heading(chassis.c1.z < 0.0F ? chassis.c2 : chassis.c2 * -1.0F);
}

// --- Gameplay -------------------------------------------------------------------------------------------
// Values named after a GMST are SFBGS004's; the rest are this port's guesses (README lists them).

inline constexpr float kPi = 3.14159265F;
inline constexpr float kDegToRad = kPi / 180.0F;

// The steepest bump climbed from rest: one axle's load pushed back by a face leant kKerbNormalMaxCos from the suspension,
// on a 24 degree slope, the steepest broken road a heavy vehicle has to climb.
inline constexpr float kClimbSlopeDeg = 24.0F;

inline float ClimbForce(const Config& c)
{
    const float slope = kClimbSlopeDeg * kDegToRad, press = 9.8F * std::cos(slope) + c.physics.extraGravity.Length();
    constexpr float face = kKerbNormalMaxSin / kKerbNormalMaxCos;
    const float towed = c.trailer ? c.trailer->vehicle.physics.mass : 0.0F;
    return (c.physics.mass + towed) * 9.8F * std::sin(slope) + 0.5F * c.physics.mass * press * face;
}

// The catalog's gears, under as many lower ones as its first lacks for ClimbForce. Each step is small enough that an
// upshift lands well over downshiftRpm, unless kMaxGears leaves too few: then the steps are wider, and the top gear kept.
inline std::vector<float> ClimbGears(const Config& c)
{
    const auto& p = c.physics;
    auto gears = p.gearRatios;
    if (c.plane || c.rotor || c.boat || c.hover || c.airship) return gears;
    float perRatio = 0;
    for (std::size_t i = 0; i < c.wheels.size(); ++i) perRatio += DriveShare(c, i, 0) / c.wheels[i].radius;
    perRatio *= 0.9F * p.maxTorque *
                (p.primaryTransmissionRatio > 0 ? p.primaryTransmissionRatio : PrimaryTransmissionRatio(p.topSpeedKmh, c.wheels.front().radius, p.maxRpm, gears.back()));
    const float need = 1.1F * ClimbForce(c);
    // Negated so NaN (a catalog value dividing by zero somewhere) adds no gears.
    if (!(perRatio > 0) || perRatio * gears.front() >= need || gears.size() >= kMaxGears) return gears;
    const float lowest = need / perRatio;
    const float steps = std::min(std::ceil(std::log(lowest / gears.front()) / std::log(1.4F)), static_cast<float>(kMaxGears - gears.size()));
    const float step = std::pow(lowest / gears.front(), 1.0F / steps);
    for (int i = 0; i < int(steps); ++i) gears.insert(gears.begin(), gears.front() * step);
    return gears;
}

// The headlight's beam leans down so its middle meets level ground half the light's reach ahead of a lamp `height`
// above it (a level beam spends its upper half on the sky).
inline float BeamDip(float height, float reach) { return reach > 0 ? std::atan2(height, 0.5F * reach) : 0.0F; }
// The light's node: a spot shines along its +X, so the chassis turned a quarter left about up (+X forward), then down.
inline Basis BeamBasis(const Basis& chassis, float dip) { return Compose(chassis, Compose(RotateX(-dip), RotateZ(kPi / 2.0F))); }

// The steering wheel's turn, -1..1 (right positive), from the first steered wheel's Havok angle (radians), undoing its
// steer ratio (a counter-steering wheel, the forklift's rear or the Megaloader's, has the angle negated).
inline float SteeringShown(const std::vector<Wheel>& wheels, const float* angles, float maxSteeringAngleDeg)
{
    for (std::size_t i = 0; i < wheels.size() && maxSteeringAngleDeg > 0; ++i)
        if (wheels[i].steerRatio != 0.0F)
            return std::atan(std::tan(angles[i]) / wheels[i].steerRatio) / (maxSteeringAngleDeg * kDegToRad);
    return 0.0F;
}
// fVehicleAimModeTimeScale.
inline constexpr float kAimTimeScale = 0.5F;
// fVehicleAimSlowMoOxygenDrainPerSec, of Starfield's 100 oxygen; drains that share of max Action Points.
inline constexpr float kAimOxygenPerSecond = 60.0F;
inline constexpr float kAimFovScale = 0.7F;
// fVehicle_VelocityForNoDamageToActor / MaxDamageToActor / Knockdown, m/s of closing speed.
// 14 to 72 km/h for a car's mass (RamMassScale).
inline constexpr float kNoDamageSpeed = 4.0F;
inline constexpr float kMaxDamageSpeed = 20.0F;
inline constexpr float kKnockdownSpeed = 6.0F;
// fVehicleBoostCeiling: an airborne vehicle's boosts stop pushing this many metres above where it left the ground.
inline constexpr float kBoostCeiling = 80.0F;

// A barrel's recoil, 0..1 of its travel, `sinceShot` seconds after it fired: back in kRecoilKick, then home
// over kRecoilReturn, easing in.
inline constexpr float kRecoilKick = 0.06F, kRecoilReturn = 0.6F;

inline float RecoilShare(float sinceShot)
{
    if (sinceShot < 0.0F) return 0.0F;
    if (sinceShot < kRecoilKick) return sinceShot / kRecoilKick;
    const float home = std::min(1.0F, (sinceShot - kRecoilKick) / kRecoilReturn);
    return 1.0F - home * home * (3.0F - 2.0F * home);
}

// The weapon meter's label: with two or more barrels, the one that fires next.
inline std::string WeaponLabel(std::string_view name, std::size_t barrels, std::size_t shots)
{
    std::string label(name);
    if (barrels >= 2) label += (label.empty() ? "barrel " : " - barrel ") + std::to_string(shots % barrels + 1) + "/" + std::to_string(barrels);
    return label;
}

// Turret yaw is free; pitch is limited like a roof mount, low enough to reach the ground a few metres out.
inline constexpr float kTurretPitchMin = -25.0F * kDegToRad;
inline constexpr float kTurretPitchMax = 60.0F * kDegToRad;

// Starfield power weapon: each shot spends 1 / shotsPerCharge; the meter refills over rechargeSeconds once
// the trigger has rested for kRechargeDelay. Every weapon has its own, stepped whether selected or not. `endless` (god
// mode): it stays full, so a magazine (`ammo`) never empties and nothing is reloaded from the inventory.
struct PowerMeter {
    static constexpr float kRechargeDelay = 0.25F;
    float charge = 1.0F;
    float sinceShot = 1.0F;
    // Seconds before the next shot: the `interval` the last one gave.
    float cooldown = 0;

    bool TryFire(const Weapon& w, float interval, bool endless = false)
    {
        const float cost = 1.0F / w.shotsPerCharge;
        if (endless) charge = 1.0F;
        if (cooldown > 0 || charge + 1e-4F < cost) return false;
        if (!endless) charge = std::max(0.0F, charge - cost);
        sinceShot = 0;
        cooldown = interval;
        return true;
    }
    void Step(float dt, const Weapon& w)
    {
        sinceShot += dt;
        cooldown = std::max(0.0F, cooldown - dt);
        if (sinceShot >= kRechargeDelay) charge = std::min(1.0F, charge + dt / w.rechargeSeconds);
    }
};

// A looping fire sound (an automatic weapon's) plays while the trigger is held and the shots keep coming: it
// ends when the trigger is let go or the meter runs dry, so no shot for longer than the weapon's own interval.
inline constexpr float kFireLoopSlack = 0.1F;
inline bool FireLoopOn(bool triggerHeld, float sinceShot, float shotInterval) { return triggerHeld && sinceShot <= shotInterval + kFireLoopSlack; }

// The wheel casts take the chassis' collision group (so they skip it) on L_TRIGGER_FALLINGTRAP (Fallout4.esm COLL
// layer 48), which meets statics, anim statics, terrain, ground, props, clutter and stair helpers but no water,
// trigger volumes, actors' controllers, bodies, corpses or trees. A layer that meets those would stop a swept tyre
// starting inside one at once (CastStartsInside).
inline constexpr std::uint32_t kWheelCastLayer = 48;
inline std::uint32_t WheelFilter(std::uint32_t chassisFilter) { return (chassisFilter & ~0x7Fu) | kWheelCastLayer; }

// A swept tyre that starts inside a body (bottomed out by a hard landing, a step above its hardpoint, sunk into the
// ground) hits it at fraction 0, which reads -r: the suspension at its end. With the cast's strength (ForCast) the
// spring then pushes suspension_strength x length, 1.8 to four times the vehicle's weight, so a sunk vehicle climbs
// out on its springs. Counting such a hit as none would leave a hard-landed tank on its hull for good.
inline bool CastStartsInside(float reported, float length, float radius) { return reported + radius <= 0.01F * (length + radius); }

// What a hit gives Havok's spring: never past the bump stop, so a cast that starts inside a body pushes at most the
// catalog's suspension_strength x length. A swept tyre's bump stop reads -r (its strength is scaled, ForCast); a ray's
// reads 0. A ray hitting within a radius of the hardpoint can read down to -r, and at full strength would push
// (length + r) / length times the bump stop, 8-11 times on big tractor wheels, which launches the vehicle.
inline float CastReading(float reported, float radius, bool rayCast) { return std::max(reported, rayCast ? 0.0F : -radius); }

// A ray from the hardpoint finds nothing under ground that is above it, or the land under a road it has sunk through, so
// it starts this much higher (m), inside the body. Havok still takes the hit's share of the ray as one of length +
// radius: this is the reading it stands for.
inline constexpr float kRayReach = 0.3F;
inline float RaisedReading(float reported, float length, float radius)
{
    const float fraction = (reported + radius) / (length + radius);
    return fraction * (length + radius + kRayReach) - kRayReach - radius;
}

// At the bump stop the spring's push no longer grows, so a hard hit would drive the tyres into the ground. Past it
// (`reading` under 0) the wheel carries its share of the chassis toward a slow climb out, by the reading at which
// Havok's spring and damper push that much (or the bump stop's, where that already pushes more). The push eases off as
// the wheel rises (`rise`, m/s), so unlike a stiffer spring it throws nothing.
// kBumpStopCarry: gravity and the catalogs' extra gravity.
inline constexpr float kBumpStopSeconds = 0.05F, kBumpStopRisePerMetre = 4.0F, kBumpStopMaxRise = 1.0F, kBumpStopCarry = 15.0F;
struct WheelSpring {
    float length, strength, dampingCompression, dampingRelaxation;
};
inline float BumpStopReading(float reading, float rise, const WheelSpring& spring, float scaling, std::size_t wheels, float dt)
{
    if (reading >= 0.0F) return reading;
    const float shortfall = std::min(-reading * kBumpStopRisePerMetre, kBumpStopMaxRise) - rise;
    if (shortfall <= 0.0F) return 0.0F;
    // Two steps at least: a light corner answers a push more than its share of the mass would.
    const float push = (shortfall / std::max(kBumpStopSeconds, 2.0F * dt) + kBumpStopCarry) / static_cast<float>(wheels);
    const float damping = (rise >= 0.0F ? spring.dampingRelaxation : spring.dampingCompression) * rise;
    return std::min(0.0F, spring.length - (push + damping) / (spring.strength * scaling));
}

// Half or more of a vehicle's tyres starting inside something: it has sunk into the ground (logged as it sinks and as it
// climbs out).
inline bool Sunk(std::size_t inside, std::size_t wheels) { return wheels > 0 && 2 * inside >= wheels; }

// A bump taken hard puts tyres on their bump stops for a moment, which CastStartsInside cannot tell from starting inside
// the ground (both hit at fraction 0): only half the tyres held there kSinkSeconds is a sink. The warning comes at most
// once every kSinkWarnSeconds, and "back on its wheels" only after one, so bottoming out over bumps does not flood
// the log.
inline constexpr float kSinkSeconds = 0.5F, kSinkWarnSeconds = 10.0F;
struct SinkWatch {
    float held = 0, sinceWarned = kSinkWarnSeconds;
    bool warned = false;
    // 1 when it has just sunk (warn), -1 when it is back on its wheels after a warning, else 0.
    int Step(bool sunk, float delta)
    {
        sinceWarned += delta;
        if (!sunk) {
            held = 0;
            return std::exchange(warned, false) ? -1 : 0;
        }
        held += delta;
        if (warned || held < kSinkSeconds || sinceWarned < kSinkWarnSeconds) return 0;
        warned = true;
        sinceWarned = 0;
        return 1;
    }
};

// Which boosts push this frame.
struct BoostPush {
    bool forward = false, vertical = false;
};

// Starfield's boost meter (sf 1.16.244 0x13211f0): one charge both boosts drain while held, each at its own rate
// (both held, both rates); none pushes on an empty meter or at the ceiling (`atCeiling`). It refills `rechargeDelay`
// after the last push, over `rechargeSeconds` from empty. `endless` (god mode): it stays full.
struct BoostMeter {
    float charge = 1.0F;
    float rested = 0;

    BoostPush Step(const BoostTuning& t, float dt, bool forward, bool vertical, bool atCeiling, bool endless = false)
    {
        if (endless) charge = 1.0F;
        BoostPush push{forward, vertical};
        if (charge <= 0 || atCeiling) push = {};
        if (!push.forward && !push.vertical) {
            rested = std::min(rested + dt, t.rechargeDelay);
            if (rested >= t.rechargeDelay) charge = t.rechargeSeconds <= 0 ? 1.0F : std::min(1.0F, charge + dt / t.rechargeSeconds);
            return push;
        }
        rested = 0;
        if (!endless) charge = std::max(0.0F, charge - (push.forward ? dt / t.forwardSeconds : 0.0F) - (push.vertical ? dt / t.verticalSeconds : 0.0F));
        return push;
    }
};

// A pushing boost's velocity change over `dt` (m/s, world axes): the forward force along the chassis while its speed
// that way is under the tuned top speed, the vertical straight up, each over the chassis `mass`.
// shortcut: Starfield blends in ForwardBoostForceInWater by the share of wheels in water and scales both forces by
// 1 - |g| / 9.81 (fVehicle*BoostGravityAdjustment); neither is here: FO4 is 1 g, and no wheel is tested for water.
inline Vec3 BoostDelta(const BoostTuning& t, BoostPush push, const Basis& chassis, Vec3 velocity, float mass, float dt)
{
    Vec3 delta{};
    const Vec3 forward = chassis.Apply(kForward);
    if (push.forward && Dot(velocity, forward) < t.forwardMaxSpeed) delta = forward * (t.forwardForce / mass * dt);
    if (push.vertical) delta.z += t.verticalForce / mass * dt;
    return delta;
}

struct Aim {
    float yaw = 0, pitch = 0;
};

// Yaw (clockwise from +Y) and pitch (up) of a chassis-space direction.
inline Aim AimAngles(Vec3 local)
{
    return {std::atan2(local.x, local.y), std::atan2(local.z, std::sqrt(local.x * local.x + local.y * local.y))};
}

// Where the barrel points once PoseTurret has posed the head for `aim` (the head's +Y).
inline Vec3 AimDirection(const Basis& chassis, Aim aim) { return Compose(Compose(chassis, RotateZ(-aim.yaw)), RotateX(aim.pitch)).c1; }

// Game units: how far down the camera's line the guns look for what the player aims at (gunfire::SightPoint).
inline constexpr float kAimRange = 8000.0F;

// The part of the camera's line of sight (`eye`, unit `look`) searched for what the guns aim at: from level with the
// guns out to `range` from the eye.
struct SightLine {
    Vec3 start, end;
};

inline SightLine SightLineOf(Vec3 eye, Vec3 look, Vec3 guns, float range)
{
    return {eye + look * std::max(0.0F, Dot(guns - eye, look)), eye + look * range};
}

// The first surface on the line (`hit`, a fraction of it). With none, a line looking down meets the ground beyond its
// end: the guns aim where it meets the plane of `ground` (the height of what is under them), else a point `range` out
// along a parallel line from them, so a sight on the sky points the barrels the way the camera looks. Converging on
// the line's end instead would tip them up, since the camera sits hundreds of units above the guns.
inline Vec3 SightTarget(const SightLine& line, Vec3 look, Vec3 guns, float range, std::optional<float> hit, std::optional<float> ground)
{
    if (hit) return line.start + (line.end - line.start) * *hit;
    if (ground && look.z < 0 && line.end.z > *ground) return line.end + look * ((line.end.z - *ground) / -look.z);
    return guns + look * range;
}

// A turning gun: where it points, and how fast each axis turns now (rad/s).
struct GunAim {
    Aim at, rate;
};

// Seconds a gun takes from rest to its full rate, and from that rate to a stop.
inline constexpr float kSlewSeconds = 0.3F;

// One axis turning toward `target` at up to `maxRate` (rad/s), gaining and losing speed at maxRate / kSlewSeconds:
// it brakes in time to stop on the target and never passes it. `wraps` (a yaw) goes the short way round.
inline void Slew(float& angle, float& rate, float target, float maxRate, float dt, bool wraps)
{
    const float accel = maxRate / kSlewSeconds;
    const float error = wraps ? std::remainder(target - angle, 2.0F * kPi) : target - angle;
    const float want = std::copysign(std::min(maxRate, std::sqrt(2.0F * accel * std::abs(error))), error);
    rate += std::clamp(want - rate, -accel * dt, accel * dt);
    const float step = rate * dt;
    if (step * error >= error * error) angle = target, rate = 0;
    else angle += step;
    if (wraps) angle = std::remainder(angle, 2.0F * kPi);
}

// Turns toward `target` at up to `maxRate` (rad/s an axis), yaw the short way round, pitch within the mount's limits.
inline GunAim StepAim(GunAim gun, Aim target, Aim maxRate, float dt)
{
    Slew(gun.at.yaw, gun.rate.yaw, target.yaw, maxRate.yaw, dt, true);
    Slew(gun.at.pitch, gun.rate.pitch, std::clamp(target.pitch, kTurretPitchMin, kTurretPitchMax), maxRate.pitch, dt, false);
    return gun;
}

// A point on a turret turned `yaw` (StepAim's: right is positive, as PoseTurret turns it) about its `pivot`, chassis
// space: the seat of a driver it carries.
inline Vec3 OnTurret(Vec3 point, Vec3 pivot, float yaw) { return pivot + RotateZ(-yaw).Apply(point - pivot); }

// Hull guns do not turn: a shot goes toward the camera's aim point, but no further off the hull's line than its arc.
inline Aim HullGunAim(Aim target, const HullArc& arc = {})
{
    return {std::clamp(target.yaw, -arc.yaw * kDegToRad, arc.yaw * kDegToRad), std::clamp(target.pitch, arc.down * kDegToRad, arc.up * kDegToRad)};
}

// Share of the struck actor's max health a hit at `speed` (m/s) takes: none below kNoDamageSpeed, all at
// kMaxDamageSpeed (a guess: Starfield's damage at max speed is not a GMST).
inline float ImpactDamageFraction(float speed)
{
    return std::clamp((speed - kNoDamageSpeed) / (kMaxDamageSpeed - kNoDamageSpeed), 0.0F, 1.0F);
}

// A ram's damage for the vehicle's mass (kg) against a car's (1500): a motorcycle's 300 hits at half, a bus at twice.
inline float RamMassScale(float mass) { return std::clamp(std::sqrt(mass / 1500.0F), 0.5F, 2.0F); }

// Whether a point `local` (chassis frame: x right, y forward) is in the way of the chassis' box [lo, hi] over
// its next `sweep` of travel; `girth` is the room the actor standing at the point takes.
inline bool InPath(Vec3 local, Vec3 lo, Vec3 hi, Vec3 sweep, float girth)
{
    return local.x > lo.x + std::min(0.0F, sweep.x) - girth && local.x < hi.x + std::max(0.0F, sweep.x) + girth &&
           local.y > lo.y + std::min(0.0F, sweep.y) - girth && local.y < hi.y + std::max(0.0F, sweep.y) + girth;
}

// Camera shake strength (0 = none) for touching down at `fallSpeed` m/s.
inline float LandingShake(float fallSpeed) { return std::clamp((fallSpeed - 4.0F) / 8.0F, 0.0F, 1.0F); }

// --- Health ---------------------------------------------------------------------------------------------

// The engine's destruction stages (DestructibleObjectStage) every catalog vehicle gets, highest health first: it
// smokes below 40%, catches fire below 20% and burns down to nothing in kBurnSeconds (as a burning vanilla car
// does), and at 0 it is destroyed with the catalog's explosion. `modelStage` is what the model's BSDamageStage
// nodes are shown for: 1-3 smoke, 2-3 fire; 4 is vanilla's destroying stage, whose hulks (the catalog `wreck`)
// keep their burnt parts under DamageStage4.
struct DamageStage {
    std::int8_t percent;
    std::int8_t modelStage;
    // Health a second the engine takes off while this stage lasts.
    std::uint32_t burnPerSecond;
    bool destroys;
};
inline constexpr float kBurnSeconds = 10.0F;
inline constexpr std::int8_t kSmokePercent = 40, kFirePercent = 20;

inline std::array<DamageStage, 3> DamageStages(std::uint32_t health)
{
    const auto burn = static_cast<std::uint32_t>(std::max(1.0F, std::round(static_cast<float>(health) * kFirePercent / 100.0F / kBurnSeconds)));
    return {{{kSmokePercent, 1, 0, false}, {kFirePercent, 2, burn, false}, {0, 4, 0, true}}};
}

// The vehicle's health on the HUD, 0..1. `current` is the reference's ExtraObjectHealth (none, or the engine's -1, until
// it is first damaged).
inline float HealthFraction(std::optional<float> current, std::uint32_t max)
{
    if (!current || *current < 0.0F || max == 0) return 1.0F;
    return std::clamp(*current / static_cast<float>(max), 0.0F, 1.0F);
}

// Motion vectors (TAA, motion blur, F4FS's upscalers) are each rigid geometry's world against its previousWorld at the
// draw (BSDFPrePassShader::SetupGeometry). NiAVObject::UpdateWorldData copies world to previousWorld on every update,
// so a node updated twice between draws is drawn with a previous from the same frame. The vehicle is updated by the
// engine after the physics step and posed again by the plugin before the draw, so its posed parts (wheels, steering,
// turrets, a lean node) would show no motion and TAA would smear them. `Previous` hands back the world each node had at
// the last draw, whatever updated it in between. `Key` is the node, `Transform` NiTransform in the plugin.
template <class Key, class Transform>
struct DrawnWorlds {
    std::unordered_map<Key, Transform> last, next;

    // The node's world at the last draw (none if it was not drawn then); `world` is kept for the next.
    const Transform* Previous(const Key& node, const Transform& world)
    {
        next.insert_or_assign(node, world);
        const auto found = last.find(node);
        return found != last.end() ? &found->second : nullptr;
    }
    // After every node of this draw.
    void Drawn()
    {
        last.swap(next);
        next.clear();
    }
};

// The engine aims at (rollover, E, R) a furniture reference only while its up axis, from its reference angles (x, y, z:
// NiMatrix3::FromEulerAnglesXYZ), is within fFurnitureUprightAngle degrees of vertical: ViewCaster::IsActivatable ->
// TESObjectREFR::QIsUpright, cos x cos y against that angle's cosine.
inline bool Upright(float angleX, float angleY, float uprightDeg)
{
    return std::cos(angleX) * std::cos(angleY) >= std::cos((uprightDeg + 0.001F) * kDegToRad);
}

// A crash is a run of frames whose horizontal velocity changes faster than kCrashAccel (braking and the engine stay
// under it). Its size is the speed the run took away, from before it to after it, so the frame rate does not matter
// and a kick that comes back cancels out. Speed turned, not lost, is no crash: a kerb swinging the chassis sideways
// can change its velocity by 15 m/s while it keeps its speed. A fall's speed down is the suspension's, so it is left
// out. Past kCrashFreeSpeed (the engine's fPhysicsDamageSpeedMin, 500 units/s) it is damage, kCrashDamagePerMps a m/s,
// and one crash takes at most kCrashMaxShare of the health, which leaves a healthy vehicle smoking, short of fire
// (kFirePercent). A run longer than kCrashSeconds is a hard turn or a slide and counts for nothing. 100 km/h into a
// wall: about 620.
inline constexpr float kCrashAccel = 30.0F;       // m/s^2, about 3 g
inline constexpr float kCrashFreeSpeed = 7.0F;    // m/s, 25 km/h
inline constexpr float kCrashDamagePerMps = 30.0F;
inline constexpr float kCrashMaxShare = 0.75F;
inline constexpr float kCrashSeconds = 0.3F;

inline float CrashDamage(float change, std::uint32_t health)
{
    return std::min(std::max(0.0F, change - kCrashFreeSpeed) * kCrashDamagePerMps, kCrashMaxShare * static_cast<float>(health));
}

struct CrashMeter {
    // The velocity before the crash under way (m/s) and how long it has lasted.
    std::optional<Vec3> before;
    float seconds = 0;
    // A run too long to be a crash: nothing counts until the velocity settles.
    bool sustained = false;
    // The last crash's velocity before and after it, for the log.
    Vec3 from, to;
    // `last`: the velocity a frame ago, `now`: this frame's (m/s). Returns the size (m/s) of a crash that just ended.
    float Step(Vec3 last, Vec3 now, float delta)
    {
        const Vec3 flat{now.x - last.x, now.y - last.y, 0.0F};
        if (delta > 0.0F && flat.Length() > kCrashAccel * delta) {
            if (!before && !sustained) before = last, seconds = 0;
            if (before && (seconds += delta) > kCrashSeconds) before.reset(), sustained = true;
            return 0.0F;
        }
        sustained = false;
        if (!before) return 0.0F;
        from = *std::exchange(before, std::nullopt);
        to = last;
        const Vec3 a{from.x, from.y, std::max(from.z, 0.0F)}, b{to.x, to.y, std::max(to.z, 0.0F)};
        // Thrown back the way it came: what it keeps going back was stopped first, so it counts twice.
        const float back = a.Length() > 0.0F ? std::max(0.0F, -Dot(a, b) / a.Length()) : 0.0F;
        return std::max(0.0F, a.Length() - b.Length()) + 2.0F * back;
    }
};

inline float AimActionPointDrain(float dt, float maxActionPoints) { return kAimOxygenPerSecond / 100.0F * maxActionPoints * dt; }

// How far an engine loop's RTPC is through its range, 0 to 1: idle to max RPM (or standstill to top speed for a
// "speed" RTPC, closed to full throttle for a "throttle" one).
inline float EngineShare(float rpm, float speedKmh, const Physics& p, std::string_view rtpc, float throttle = 0)
{
    const float t = rtpc == "throttle" ? throttle
                    : rtpc == "speed"  ? speedKmh / std::max(1.0F, p.topSpeedKmh)
                                       : (rpm - p.minRpm) / std::max(1.0F, p.maxRpm - p.minRpm);
    return std::clamp(t, 0.0F, 1.0F);
}

// Engine loop pitch multiplier: `range` (by default 0.8 to 1.6) over its EngineShare.
inline constexpr std::array kEnginePitch{0.8F, 1.6F};
inline float EnginePitch(float rpm, float speedKmh, const Physics& p, std::string_view rtpc, float throttle = 0,
    const std::array<float, 2>& range = kEnginePitch)
{
    return range[0] + (range[1] - range[0]) * EngineShare(rpm, speedKmh, p, rtpc, throttle);
}

// An engine with an `engine_start` sound plays it as it comes alive and its loops `loops_after` seconds in, under the
// start's tail; one without loops_after (the aircraft: the vertibird's start runs 5.3 s, its rotors spool in 2) starts
// its loops with it and spins them up (EngineSpinPitch). Waiting for such a start to end left them silent that long.
inline float LoopsAfter(std::optional<float> loopsAfter) { return loopsAfter.value_or(0.0F); }
inline bool EngineStarting(float sinceStart, float loopsAfter) { return sinceStart < loopsAfter; }

// How far a boat's speed through the water is toward its top speed, 0 to 1 (either way: astern rushes as ahead does).
inline float WaterShare(float speedKmh, const Boat& boat) { return std::clamp(std::abs(speedKmh) / std::max(1.0F, boat.topSpeedKmh), 0.0F, 1.0F); }

// A rowed or paddled boat's water loops play only while it is rowed (otherwise they lap at full volume
// drifting and at rest): as loud as the stroke's eased effort (Rowing::effort, which fades them out
// over about 0.7 s once the keys are let go), at most kRowedWaterGain (-6 dB). Silent under kRowedWaterFrom.
inline constexpr float kRowedWaterGain = 0.5F, kRowedWaterFrom = 0.05F;
inline float RowedWaterGain(float effort) { return effort > kRowedWaterFrom ? kRowedWaterGain * std::min(effort, 1.0F) : 0.0F; }

// A loop's static attenuation (hundredths of a dB, BSSoundHandle::SetStaticAttenuation's unit) between its dB at the
// bottom and top of its EngineShare. A dB past 0 holds at full volume, so [0, 100] and [30, -60] cross two loops over
// the share's first third.
inline std::uint16_t ThrottleAttenuation(const std::array<float, 2>& db, float throttle)
{
    const float t = std::clamp(throttle, 0.0F, 1.0F);
    return static_cast<std::uint16_t>(std::lround(std::clamp(db[0] + (db[1] - db[0]) * t, 0.0F, 600.0F) * 100.0F));
}

// An engine with an `idle` and a `motor` (drive) recording crosses them equal-power. The drive's place in the cross (0
// the idle alone, 1 the drive alone) is the rpm's EngineShare over its first kCrossShare, or kPedalCross of the pedal,
// whichever is more: the pedal pressed at idle brings the drive in before the wheels turn the engine up.
inline constexpr float kCrossShare = 1.0F / 3.0F, kPedalCross = 0.5F;
inline float EngineCross(float share, float pedal) { return std::clamp(std::max(share / kCrossShare, pedal * kPedalCross), 0.0F, 1.0F); }
// The heard rpm and the cross move at most this much a second (rpm; the whole cross is 1), so a shift's step or a
// pedal snapped down glides instead of jumping.
inline constexpr float kRevsPerSecond = 10000.0F, kCrossPerSecond = 2.5F;
// The idle's and the drive's gains at `cross`: a quarter turn's cosine and sine, so their powers add to one all the way.
inline std::array<float, 2> CrossGains(float cross)
{
    const float turn = std::clamp(cross, 0.0F, 1.0F) * std::numbers::pi_v<float> * 0.5F;
    return {std::cos(turn), std::sin(turn)};
}
// After an engine_start with `loops_after`, the loops come in under its tail, which fades over kStartFade seconds
// (fusion_start: a raised cosine from 2.5 to 4 s; the APC's and the tank's own decays take about as long): their gain
// keeps the two at one power together.
inline constexpr float kStartFade = 1.5F;
inline float LoopsFadeIn(float sinceLoops)
{
    const float start = 0.5F * (1.0F + std::cos(std::numbers::pi_v<float> * std::clamp(sinceLoops / kStartFade, 0.0F, 1.0F)));
    return std::sqrt(1.0F - start * start);
}
// Loops that start with their engine_start spin up with it: their pitch is this share of the catalog's at rest, all of it
// once spun up (a rotorcraft's rotor spool, else kStartSpinSeconds after the start). Their volume is left to the SNDRs
// (SetStaticAttenuation would replace their own per-layer attenuations) but for throttle_db loops, which LoopsFadeIn
// brings in over kStartFade.
inline constexpr float kRestPitch = 0.5F, kStartSpinSeconds = 2.0F;
inline float EngineSpinPitch(float spun) { return kRestPitch + (1.0F - kRestPitch) * std::clamp(spun, 0.0F, 1.0F); }
// A gain as a static attenuation (hundredths of a dB), kSilentDb for none.
inline constexpr float kSilentDb = 100.0F;
inline std::uint16_t GainAttenuation(float gain)
{
    const float db = gain > 0.0F ? std::min(kSilentDb, -20.0F * std::log10(std::min(gain, 1.0F))) : kSilentDb;
    return static_cast<std::uint16_t>(std::lround(db * 100.0F));
}

// `*` matches any run; case-insensitive (VMRT patterns against FO4 material names).
inline bool GlobMatch(std::string_view pattern, std::string_view text)
{
    const auto lower = [](char c) { return static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c); };
    std::size_t p = 0, t = 0, star = std::string_view::npos, mark = 0;
    while (t < text.size()) {
        if (p < pattern.size() && pattern[p] == '*') star = p++, mark = t;
        else if (p < pattern.size() && lower(pattern[p]) == lower(text[t])) ++p, ++t;
        else if (star != std::string_view::npos) p = star + 1, t = ++mark;
        else return false;
    }
    while (p < pattern.size() && pattern[p] == '*') ++p;
    return p == pattern.size();
}

inline const Dust* DustFor(const std::vector<Dust>& table, std::string_view material)
{
    for (const auto& row : table) if (GlobMatch(row.pattern, material)) return &row;
    return nullptr;
}

// Passenger barks: per-event cooldowns (fVehiclePassengerDialogueCooldown_*) and the shared _Any one.
inline float BarkCooldown(std::string_view event)
{
    if (event == "engage_boost" || event == "aim_mounted_weapon" || event == "kill_with_weapon") return 30.0F;
    if (event == "vertical_collision" || event == "kill_with_collision") return 15.0F;
    if (event == "non_moving_idle" || event == "horizontal_collision") return 10.0F;
    return 0.0F;
}
inline constexpr float kBarkAnyCooldown = 30.0F;

class BarkGate {
public:
    // True (and the cooldowns start) when `event` may play at `now` seconds.
    bool Take(const std::string& event, double now)
    {
        if (now < anyReady_) return false;
        if (const auto it = ready_.find(event); it != ready_.end() && now < it->second) return false;
        anyReady_ = now + kBarkAnyCooldown;
        ready_[event] = now + BarkCooldown(event);
        return true;
    }

private:
    std::map<std::string, double> ready_;
    double anyReady_ = 0;
};

// --- Tracks and lift ------------------------------------------------------------------------------------

// How far a track has run (its top run forward): the ground under it moved along the chassis' forward axis, which is
// how far the chassis moved forward plus how far it turned (radians, positive turning left) times the track's
// distance right of the centre line (game units). Turning on the spot, the two sides run opposite ways.
inline double TrackTravel(double forward, double turn, float x) { return forward + turn * double(x); }

// A sprocket's turn about the chassis X axis (radians, kept within a turn) once its track has run `travel` game units
// forward: it falls, as a wheel's does rolling forward.
inline float TrackSpin(const TrackPart& part, double travel) { return float(std::remainder(-travel / part.radius, 6.283185307179586)); }

// How far every link has moved on from its rest place, within one link spacing: the links all look alike, so the
// track looks the same a spacing on.
inline float LoopShift(double travel, float spacing) { return float(travel - spacing * std::floor(travel / spacing)); }

// One leg of a tread's loop: the straight that comes onto pulley `i` from the one before it (from p to q, on the
// belt's outward normal n), then the arc round pulley `i` by `turn` radians. The belt runs clockwise seen from the
// right (+X): forward along the top, back along the ground.
struct Leg {
    float py, pz, qy, qz, ny, nz, straight, turn;
};

// The outward normal of the straight from pulley a to pulley b: it touches both on the outside.
inline std::pair<float, float> BeltNormal(const Pulley& a, const Pulley& b)
{
    const float dy = b.y - a.y, dz = b.z - a.z, d = std::hypot(dy, dz), uy = dy / d, uz = dz / d;
    const float sn = (a.r - b.r) / d, cs = std::sqrt(std::max(0.0F, 1.0F - sn * sn));
    return {-cs * uz + sn * uy, cs * uy + sn * uz};
}

// The belt's turn round pulley `i` (radians, clockwise from the normal coming in to the one going out): negative where
// the pulley is above the line between its neighbours (a road wheel a bump lifted), which the belt then passes in a
// kink just below it.
inline float TurnAt(const std::vector<Pulley>& w, std::size_t i)
{
    const std::size_t n = w.size();
    const auto [ny, nz] = BeltNormal(w[(i + n - 1) % n], w[i]);
    const auto [oy, oz] = BeltNormal(w[i], w[(i + 1) % n]);
    const float turn = std::atan2(nz, ny) - std::atan2(oz, oy);
    return turn - 2.0F * kPi * std::floor((turn + kPi / 2.0F) / (2.0F * kPi));
}

// Where the belt's straight on normal (ny, nz) meets pulley `i`: on it, or at the kink where the straights either side
// of it cross, r / cos(turn / 2) out along their mean normal.
inline std::pair<float, float> Meets(const std::vector<Pulley>& w, std::size_t i, float ny, float nz)
{
    const auto& p = w[i];
    if (TurnAt(w, i) >= 0) return {p.y + p.r * ny, p.z + p.r * nz};
    const std::size_t n = w.size();
    const auto [ay, az] = BeltNormal(w[(i + n - 1) % n], p);
    const auto [by, bz] = BeltNormal(p, w[(i + 1) % n]);
    const float k = p.r / (1.0F + ay * by + az * bz);
    return {p.y + k * (ay + by), p.z + k * (az + bz)};
}

inline Leg LegTo(const std::vector<Pulley>& w, std::size_t i)
{
    const std::size_t before = (i + w.size() - 1) % w.size();
    const auto [ny, nz] = BeltNormal(w[before], w[i]);
    const auto [py, pz] = Meets(w, before, ny, nz);
    const auto [qy, qz] = Meets(w, i, ny, nz);
    return {py, pz, qy, qz, ny, nz, std::hypot(qy - py, qz - pz), std::max(0.0F, TurnAt(w, i))};
}

// A belt's loop round its pulleys where they are now, worked out once for every link on it.
struct Loop {
    std::vector<Pulley> pulleys;
    std::vector<Leg> legs;
    float length = 0;
};

inline Loop MakeLoop(std::vector<Pulley> pulleys)
{
    Loop loop{std::move(pulleys), {}, 0};
    for (std::size_t i = 0; i < loop.pulleys.size(); ++i) {
        loop.legs.push_back(LegTo(loop.pulleys, i));
        loop.length += loop.legs[i].straight + loop.pulleys[i].r * loop.legs[i].turn;
    }
    return loop;
}

// The pulleys with each road wheel's lifted by its physics wheel's travel (`lifts`: per Config::wheels, game units up).
inline std::vector<Pulley> Lifted(std::vector<Pulley> pulleys, const std::vector<float>& lifts)
{
    for (auto& p : pulleys)
        if (p.wheel >= 0 && static_cast<std::size_t>(p.wheel) < lifts.size()) p.z += lifts[static_cast<std::size_t>(p.wheel)];
    return pulleys;
}

// A road wheel's travel (game units up): its physics wheel's, or the middle of the two it sits between.
inline float TrackLift(const TrackPart& part, const std::vector<float>& lifts)
{
    float sum = 0;
    for (const auto w : part.wheels) sum += w < lifts.size() ? lifts[w] : 0.0F;
    return part.wheels.empty() ? 0.0F : sum / float(part.wheels.size());
}

// Where a link sits `s` game units round its loop (chassis y, z), and its turn about the chassis X axis from lying on
// the ground run. The loop starts at the rear end of the top run (where the straight onto the first pulley starts)
// and goes the way a link goes as the vehicle drives forward.
struct LoopPoint {
    float y, z, angle;
};

inline LoopPoint OnLoop(const Loop& loop, float s)
{
    s -= loop.length * std::floor(s / loop.length);
    float y = 0, z = 0, ty = 1, tz = 0;
    for (std::size_t i = 0; i < loop.legs.size(); ++i) {
        const auto& leg = loop.legs[i];
        const auto& p = loop.pulleys[i];
        if (s < leg.straight) {
            ty = (leg.qy - leg.py) / leg.straight, tz = (leg.qz - leg.pz) / leg.straight;
            y = leg.py + ty * s, z = leg.pz + tz * s;
            break;
        }
        s -= leg.straight;
        // Round the pulley (the last one takes what rounding left over).
        if (s < p.r * leg.turn || i + 1 == loop.legs.size()) {
            const float phi = std::atan2(leg.nz, leg.ny) - std::min(s / p.r, leg.turn), cs = std::cos(phi), sn = std::sin(phi);
            y = p.y + p.r * cs, z = p.z + p.r * sn, ty = sn, tz = -cs;
            break;
        }
        s -= p.r * leg.turn;
    }
    // A link on the ground run points back (-Y) with its outer face down (-Z); RotateX takes -Y to the tangent.
    return {y, z, std::atan2(-tz, -ty)};
}

// A hinged link pinned at `s` and `s + spacing` round the loop, straight between its pins: its middle and its turn, as
// OnLoop gives a link's. Round a wheel it cuts the corner, as a track's plates do.
inline LoopPoint Hinged(const Loop& loop, float s, float spacing)
{
    const auto a = OnLoop(loop, s), b = OnLoop(loop, s + spacing);
    return {(a.y + b.y) * 0.5F, (a.z + b.z) * 0.5F, std::atan2(a.z - b.z, a.y - b.y)};
}

// Link `k` once its track has run `travel` (game units): the links move round as far as the track runs, spread evenly
// over the loop as it is now. A loop its road wheels have stretched from `restLength` spreads them out with it, and
// they run that much faster round it.
inline LoopPoint LinkPlace(const Chain& c, const Loop& loop, float restLength, double travel, int k)
{
    const float rest = restLength / float(c.count), spacing = loop.length / float(c.count);
    const float s = (float(k) + LoopShift(travel, rest) / rest) * spacing;
    return c.hinged ? Hinged(loop, s, spacing) : OnLoop(loop, s);
}

// Turning on the spot: a vehicle that can (`pivotDegPerS`), nearly stopped, with a steering key and no pedal.
inline constexpr float kPivotMaxKmh = 5.0F;
// The wheels' grip while it turns on the spot, as a share of the catalog's: next to none, but never a zero
// coefficient for Havok's friction solver.
inline constexpr float kPivotGrip = 0.01F;

inline bool Pivoting(float pivotDegPerS, float positionY, float steer, float speedKmh)
{
    return pivotDegPerS > 0 && positionY == 0.0F && steer != 0.0F && speedKmh < kPivotMaxKmh;
}

// Skid steering (`skid_steer`): driving, a tracked vehicle's wheels stay straight and the steering slows the inner
// track, so the hull turns about its middle at the rate the two tracks' speeds differ, radians a second (right
// positive, as the steer; reversing, the other way, as a car's): its pivot rate at full lock, but no faster than the
// tracks' side grip holds the turn at its speed (kSkidSideGrip, m/s^2).
inline constexpr float kSkidSideGrip = 3.0F;
inline float SkidYawRate(float steer, float pivotDegPerS, float alongMs)
{
    const float rate = std::min(pivotDegPerS * kDegToRad, kSkidSideGrip / std::max(std::abs(alongMs), 0.1F));
    return (alongMs < 0 ? -steer : steer) * rate;
}
// The slowed inner track takes the hull's speed down with it: at full lock it is locked and the hull goes at half the
// outer track's speed.
inline float SkidTopSpeed(float topSpeedKmh, float steer) { return topSpeedKmh * (1.0F - 0.5F * std::abs(steer)); }

// The lift button works like a garage door's: held, the arms move; let go, they stop and the next press moves them
// the other way, as does a press at the end they were moving to. `position` runs from 0 (the model's pose) to 1.
struct LiftDrive {
    float position = 0, direction = 1;
    bool held = false;

    void Press(bool down)
    {
        if (down && !held && (direction > 0 ? position >= 1.0F : position <= 0.0F)) direction = -direction;
        if (held && !down) direction = -direction;
        held = down;
    }
    void Step(float dt, float seconds)
    {
        if (held) position = std::clamp(position + direction * dt / seconds, 0.0F, 1.0F);
    }
    // The arms are on their way (the `lift` loop plays, and its stop sound as they halt or reach the end).
    bool Moving() const { return held && (direction > 0 ? position < 1.0F : position > 0.0F); }
};

// A lift cylinder's turn about the chassis X axis (radians) and its rod's slide out (game units) once the arms have
// turned `armAngle` about `hinge`: from `pivot` it points where `attach`, a point on the arms at rest, has gone.
struct CylinderPose {
    float angle = 0, extension = 0;
};
inline CylinderPose AimCylinder(Vec3 pivot, Vec3 attach, Vec3 hinge, float armAngle)
{
    const Vec3 rest = attach - pivot;
    const Vec3 now = hinge + RotateX(armAngle).Apply(attach - hinge) - pivot;
    return {std::remainder(std::atan2(now.z, now.y) - std::atan2(rest.z, rest.y), 2.0F * kPi), now.Length() - rest.Length()};
}

// The arms' turn read back from their node's rotation about X (its `c1` column), as a lift position.
inline float LiftPosition(Vec3 forward, float maxDeg) { return std::clamp(std::atan2(forward.z, forward.y) / (maxDeg * kDegToRad), 0.0F, 1.0F); }
}
