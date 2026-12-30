#pragma once

#include "FuelRules.h"
#include "PenetrationRules.h"
#include "RepairRules.h"
#include "ShieldRules.h"
#include "StatRules.h"
#include "fusionui/Abi.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <functional>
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

// Where `cell` is in a plugin's table of its worldspace's cells (OFST), which spans the corners `min` and `max` (its
// NAM0 and NAM9, game units), as TESWorldSpace::GetIndexForCellCoord counts it; -1 outside it.
inline int CellTableIndex(Vec3 min, Vec3 max, std::array<int, 2> cell)
{
    const auto [x0, y0] = ExteriorCell(min);
    const auto [x1, y1] = ExteriorCell(max);
    const auto [x, y] = cell;
    if (x < x0 || x > x1 || y < y0 || y > y1) return -1;
    return (x - x0) + (y - y0) * (x1 - x0 + 1);
}

// hknpVehicleInstance::stepVehicleUsingWheelCollideOutput keeps each wheel's forces in hkInplaceArray<float, 16>s it
// sizes to the wheel count without reserving: a 17th wheel would write past them on the stack.
inline constexpr std::size_t kMaxWheels = 16;
// The vehicle instance's gear ratios (HavokVehicle.h) are held as many.
inline constexpr std::size_t kMaxGears = 16;

// The models' wheel wells sit 0-2 units over the tyre tops.
inline constexpr float kArchRise = 0.02F;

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
    // How far over the modelled pose its arch stop is (ArchStop); more where nothing stands over the wheel.
    float archRise = kArchRise;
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

// Where a person on a seat may point their own gun, degrees from the way the seat faces, right positive.
// `downDeg`: how far under level before the shot meets the vehicle; none = as far as the arms reach.
struct SeatGun {
    float fromDeg = 0, toDeg = 0;
    std::optional<float> downDeg;
};

struct Seat {
    std::string marker;
    std::string keyword;
    Vec3 offset;
    // A deck or cabin floor: a person stands there.
    bool stand = false;
    bool allowPowerArmor = false;
    // `offset` lies on a flat cargo floor, not under a chair: a person sits on the floor there, `openTop` lets whoever
    // fits no chair stand on it.
    bool cargoFloor = false, openTop = false;
    // A pillion seat: a person sits astride behind the driver, hands on the driver's waist (PillionPose), the soles
    // over these points (chassis axes, game units, as Rider::feet).
    std::optional<std::array<Vec3, 2>> feet;
    // Not a pillion's: a person sitting here puts their soles on these points (as `feet`), where the chair's sit would
    // hang them through the floor. None = the sit's own.
    std::optional<std::array<Vec3, 2>> footrest;
    std::optional<float> floor;
    // Which way whoever rides here faces: degrees right of ahead (180 looks out over the tail).
    float facingDeg = 0;
    // Where a dog's origin goes on it (chassis space, game units): the seat is kept for a dog that comes along (DogSeat).
    std::optional<Vec3> dog;
    std::optional<float> dogFacingDeg;
    // An open seat a person may shoot from (PassengerGunRules.h), a pistol in one hand (`gun`) or a two-handed gun at the
    // shoulder (`rifle`); none = with that they only ride.
    std::optional<SeatGun> gun, rifle;
    // How far a shooter comes up off the seat to clear a bed's side or a door's sill (game units).
    float rise = 0;
    // A boat's tiller: whoever sits here steers with it, the right hand on it (RiderPose.h HoldTiller). Its node hangs
    // directly under the NIF root and turns about its own Z, at most `deg` either way; `grip` is in the node's frame.
    struct Tiller {
        std::string node;
        Vec3 grip;
        float gripRadius = 1.0F, deg = 12.0F;
    };
    std::optional<Tiller> tiller;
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

// Turret yaw is free; pitch is limited like a roof mount's unless the catalog says less (`pitch_deg`), low enough to reach
// the ground a few metres out.
inline constexpr float kTurretPitchMinDeg = -25.0F, kTurretPitchMaxDeg = 60.0F;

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
    float pitchMinDeg = kTurretPitchMinDeg, pitchMaxDeg = kTurretPitchMaxDeg;
    // The driver sits in it (a crane's cab) and turns with it about its pivot (OnTurret).
    bool carriesDriver = false;
    // The first-person view from the turret (`view_eye`, chassis space with the turret at rest; TurretEye): it turns and
    // tilts with the gun, `view_back` game units back along the gun's line. A vehicle with one has first person.
    std::optional<Vec3> viewEye;
    float viewBack = 0;
};

// A barrel a weapon fires from: its muzzle node, and the node that slides `travel` game units back along its
// parent's -Y as it fires and returns (none = the barrel does not move).
struct Muzzle {
    std::string node, recoil;
    float travel = 0;
    // A missile tube's lid, opened before it fires (MissileRules.h); its node's parent has +X on the hinge.
    std::string hatch;
    // A hull gun's: the node that turns to where it aims, within its gun's `arc`, and the one that spins about its +Y as it fires.
    std::string aims, spins;
    // Under `aims`' gun: the node that turns with that gun's yaw only and stays level (a commander's cupola, its hatch).
    std::string slews;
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
    float reloadSeconds = 0;
    // The weapon's fire sound: FO4 plays a gun's keyword-mapped (KSSM) sound only when an actor fires it.
    std::optional<FormKey> fireSound;
    // The AMMO its shotsPerCharge-round magazine loads from the player's inventory (AmmoRules.h); none = unlimited.
    std::optional<FormKey> ammo;
    // The PROJ it fires in place of its ammo's (the cannons' tank shell); none = the WEAP's own.
    std::optional<FormKey> projectile;
    // A cannon's calibre round (an AMMO, with its own PROJ), loaded and fired in place of `ammo` and `projectile` while
    // [Vehicles] bTankShells is on (AmmoRules.h AmmoKey); none = always `ammo`.
    std::optional<FormKey> shell;
    // The ARTO on every muzzle while it fires, +Y out: a flamethrower's flame.
    std::optional<FormKey> stream;
    // A bomb: each shot leaves its muzzle (a bomb bay) with the vehicle's velocity and falls (PlaneRules.h DropOf); the
    // reticle is where it lands.
    bool drop = false;
    // `bay`: the plane's bomb bay doors (`bay_doors`) open while this weapon is selected, as for bombs: a fighter's
    // missiles, fired from under its weapons bay.
    bool bay = false;
    bool FromBay() const { return drop || bay; }
    // A mech's: thrown from this muzzle, a bone of its rig, by the aim key rather than the trigger (MechRules.h).
    bool hurled = false;
    // Seconds between shots in place of the WEAP's attack delay; 0 = the WEAP's.
    float shotSeconds = 0;
    // Missiles lobbed from upright tubes onto the aim point (MissileRules.h).
    bool lob = false;
    // What its missiles may go off with, or a gun's shells: the weapon switch steps through a missile's, the shell key
    // through a gun's, the first on getting in. A shell is an EXPL its shot goes off with, or a WEAP (`round`) fired in
    // place of the gun's own; `hit_damage` (none: 0) is the shot's damage, `speed_scale` its projectile's speed's.
    struct Warhead {
        std::string name;
        std::optional<FormKey> explosion, round;
        float hitDamage = 0, speedScale = 1.0F;
        // Shown in its gun's sight in place of the sight's own.
        std::string reticle;
        // What it does to armor (`penetration`); none: its PROJ's, WEAP's or AMMO's (Armor.cpp).
        std::optional<ballistics::Round> penetration{};
    };
    std::vector<Warhead> warheads;
    // What its rounds do to armor (`penetration`); none: as a warhead's.
    std::optional<ballistics::Round> penetration;
    // A gun sight (`sight`): aimed in first person the view zooms by `zoom`, which the sight keys step within its range,
    // and `reticle` (a PNG or DDS under Data; none: a drawn one) covers it.
    struct Sight {
        float zoomMin = 1.0F, zoomMax = 4.0F, zoomStep = 0.5F, zoomStart = 2.0F;
        std::string reticle;
    };
    std::optional<Sight> sight;
    // The aiming reticle (`crosshair`): a style (reticle::kStyleNames) or a PNG or DDS under Data; empty: the style of
    // its kind of weapon (reticle::StyleOf).
    std::string crosshair;
    // A guided missile's (`guided`): steered each frame toward the turret's aim point, turning at most this fast
    // (missile::SteerToward); none: a shot flies as fired.
    std::optional<float> guidedTurnDegPerS;
    // A broadside battery: its muzzles all fire out of this side, rippling in turn, when the view looks to it.
    std::optional<Side> broadside;
    float rippleSeconds = 1.5F;
};

// A door gun a companion mans (GunnerRules.h), and the player too with `player`: its weapon (one muzzle; `arc` off its door's line), the nodes that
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
    bool player = false;
    // Manned out of sight: a turret no one stands in (a bomber's ball, tail and chin turrets).
    bool hidden = false;
    std::optional<Vec3> firstPersonEye;
    float firstPersonPitch = 0;
    // On the trailer (its JSON's `gunners`): its nodes and numbers are the trailer's.
    bool onTrailer = false;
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
    // A node the lamps ride on (a mech's torso turns them): the beam goes from its origin along its +Y, tilted as it is.
    std::string node;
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

// Where an exhaust smokes: a `node` of the model, blowing along its +Z, or with no name a place in the model's frame
// (`at`, game units) blowing `along`, for a model without such a node; it leans with the bike.
struct ExhaustPipe {
    std::string node;
    Vec3 at, along;
};

struct Effects {
    std::optional<FormKey> headlight, boost, verticalBoost;
    Lamps lamps;
    // Nodes the boost effects sit on; names containing "Vertical" carry the vertical boost, as do the
    // `vertical_thrusters` (a model whose jets' nodes are named otherwise: the hover car's pads).
    std::vector<std::string> thrusters, verticalThrusters;
    // The art object (ARTO) at each of these while the engine runs.
    std::optional<FormKey> exhaust;
    std::vector<ExhaustPipe> exhausts;
};

// A monowheel's frame: `node`, its origin at the wheel's hub, hangs there with the seat, engine and rider, and swings
// as the wheel rolls round it (RiderRules.h SwingTarget). `gear` (under it) meshes with the wheel's inner teeth and
// turns `gearRatio` times for each turn of the wheel round the frame.
struct Swing {
    std::string node, gear;
    float degPerG = 10.0F, gearRatio = 1.0F;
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
    // The rider fires the pistol in their own right hand (RideGun.h): that hand leaves its grip to aim, the left keeps
    // its grip and steers. Only with a steering node to hold.
    bool gun = false;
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
    // Cabin floor (chassis Z, game units) and optional sole positions for a seated driver. Unlike bike pegs these
    // have no stand, lean or dismount behavior.
    std::optional<float> floor;
    std::optional<std::array<Vec3, 2>> footrest;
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
    std::string footpegModel;
    // A sidecar braces the bike upright. Keep the lean node for the mount and dismount clips.
    bool sidecar = false;
    // Past this lean (degrees), moving, the inside foot leaves its peg (RiderRules.h CornerLegReach). 0: never.
    float cornerLegDeg = 0.0F;
    // How far a held hop key pitches the drawn bike up about its rear hub, in place of the hop (Wheelies). 0: no wheelie.
    float wheelieDeg = 0.0F;
    // Rider stunts, only while [Vehicles] devRiderStunts is on. In the air the rider stands this far (game units) off the
    // seat, leaning forward, and takes the landing in the knees; backing up slowly they walk the bike back. 0: seated.
    float airStand = 0.0F;
    // How far (degrees) the drawn bike whips sideways to the steering once it has hung kHangSeconds in the air. 0: none.
    float whipDeg = 0.0F;
    // The seat's deceleration (g) in a head-on stop that throws the rider off (RiderRules.h ThrownOff), which a roll
    // onto its back at speed also does. 0: never.
    float crashG = 0.0F;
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

// A part of a lift that goes straight (a forklift's mast and carriage): `node` moves `by` (its parent's axes, game
// units) as the lift runs to its top. Its origin in the model is its parent's, so how far it has gone is its own
// translation. With `to`, the node stays and stretches instead, along the line from its origin to `to`, and that far
// end moves `by` (a lift ram's rod, a chain's straight run).
struct LiftSlide {
    std::string node;
    Vec3 by, to;
};

// A loader's arms: `node` (under the root, its origin at the hinge) turns about the chassis X axis from the model's
// pose to `maxDeg` (right-handed: positive raises what is ahead of the hinge) over `seconds`; `levelNode` (under it,
// at the carriage's hinge) turns back by as much, so the forks stay level. Every lift node has its parent's axes in
// the model. With `slides` nothing turns: they all go together, and `node` is the first one's.
struct Lift {
    std::string node, levelNode;
    float maxDeg = 0, seconds = 3.0F;
    std::vector<LiftCylinder> cylinders;
    std::vector<LiftSlide> slides;
};

enum class BuildClass : std::uint8_t;

// A crane's hook (HookRules.h): `node` is where it takes hold, under the lift's level node so it hangs plumb; the fire
// key takes the loose object under it within `reach` (game units) and lets it go again. On a vehicle with weapons it is
// the weapon switch's last entry and has the fire key only while selected.
// `beam` (the UFO's): it reels what it took up under the node (hook::Reeled) and says "beam". It takes parked vehicles too
// (LiftRules.h), none wider (its shorter side) or higher than `max_load` says: what would hang into a crane, and only
// of `max_load.classes` (empty: any).
struct Hook {
    std::string node;
    float reach = 150.0F;
    bool beam = false;
    float maxWidth = std::numeric_limits<float>::infinity(), maxHeight = maxWidth;
    float maxMechHeight = 0.0F;
    std::vector<BuildClass> classes;
    // A tow truck's (TowRules.h): it takes a vehicle's nearer end behind it, `maxMass` at most (kg), and drives the lift itself:
    // `carry` is how far down that is while it tows.
    struct Tow {
        float carry = 0.6F, maxMass = 9000.0F;
    };
    std::optional<Tow> tow;
};

// A sweeper's vacuum (VacuumRules.h): its `mouth` (the vehicle's frame, game units) and how far that is wide to either
// side; the fire key switches it, and loose items within `reach` go into the trunk. Only on a vehicle with a trunk and
// neither weapon nor hook. `reach` 0: none.
struct Vacuum {
    Vec3 mouth;
    float halfWidth = 0, reach = 0;
};

// Blades that spin and cut while fire is held (catalog `saws`): each a node of the vehicle's or a mod's connect point, its
// blade lying about the node's Z. Damage a second to whoever is within `radius` (game units) of one, however many blades are:
// a bare Ripper's, 4 a hit and 5 hits a second, raised as a held one is by the player's Strength and melee perks. No nodes: none.
struct Saws {
    std::vector<std::string> nodes;
    float rpm = 500.0F, radius = 26.0F, damage = 20.0F;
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
    // A cement mixer's drum: at `rpm` whenever the engine runs, and it stops where it is.
    bool steady = false;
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

// A place on a vehicle in its model's frame (game units), facing `heading` (radians, clockwise from the bow).
struct Spot {
    Vec3 at;
    float heading = 0;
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
    // On top of the hull, for the vehicles too big for the arms (Docking::roof); only those take it.
    bool roof = false;
    // On a carrier's flight deck (Ferry::docks), or an airship's launch deck: any aircraft that docks stands there on its wheels, wings spread.
    bool deck = false;
    // Cast off, it flies from where it stands, with no way out to fly first.
    bool launch = false;
    bool davit = false;
};

// A car ferry (a boat's `ferry`, FerryRules.h): its deck's box (its top `deckMax.z`) and the block of it that is built over, how far
// out its flat bottom goes and how high over it the hull's ends are, its two ramps, flat in the model on the hinge each `node`
// is at, and where its pilot leaves the helm to. An aircraft carrier has `docks` on its deck and no ramps.
struct FerryRamp {
    std::string node;
    Vec3 hinge;
};
struct Ferry {
    Vec3 deckMin, deckMax, houseMin, houseMax, exit;
    float flatLength = 0, endRise = 0;
    std::vector<FerryRamp> ramps;
    float rampLength = 0, rampHalfWidth = 0;
    std::vector<Dock> docks;
};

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
    // A submarine (catalog `dive`, BoatRules.h StepDive): m/s up and down, and where its driver gets out, on its deck.
    struct Dive {
        float climb = 4.0F, sink = 4.0F;
        Vec3 exit;
        // Metres it is built to dive to (`rated_depth`): the depth meter is red past it.
        std::optional<float> ratedDepth;
    };
    std::optional<Dive> dive;
    std::optional<Ferry> ferry;
    // Where a raider crew walks its decks (catalog `walks`, DeckRules.h): paths of the soles' places, chassis frame.
    std::vector<std::vector<Vec3>> walks;
    // The model's add-on node whose particles are its smoke (catalog `smoke`), shown while its engine runs on the surface.
    std::string smoke;
};

struct ShipCabin {
    Spot door, deck;
    FormKey hatch, marker, arrival;
    std::vector<FormKey> exits;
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

// The player's home aboard (Vehicles.cpp: the home aboard): its deck `door`, the `deck` spot that door lands them on
// coming out, and the `arrival` fast travel to the ship sets them down at; each [x, y, z, heading in degrees]. A second
// way out has its own two (`fore_door`, `fore_deck`), and so has the door in the nose (`nose_door`, `nose_deck`). `fixtures` are B21_Vehicles.esp references carried on the ship; a
// `loose` one (a power armor frame) only until the player takes it elsewhere.
struct ShipFixture {
    std::uint32_t local = 0;
    Spot at;
    bool loose = false;
};
struct Home {
    Spot door, deck, arrival;
    std::optional<Spot> foreDoor, foreDeck, noseDoor, noseDeck;
    std::vector<ShipFixture> fixtures;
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
    bool roof = false;
    bool davit = false;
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
    // Where "Go up to the Launch Deck" sets the player (the mod's `top_deck`): no stairs reach it.
    std::optional<Spot> topDeck;
    std::optional<Home> home;
    std::vector<Dock> docks;
};

// A mech (`mech`, MechRules.h): no wheels and no Havok vehicle either. The plugin walks it (WalkMech) and poses its bones
// from the clips in `rig`, a file beside the catalog.
struct Mech {
    std::string rig;
    // Bones: the waist the torso turns at, the neck the head does, the head the first-person eye rides, and each leg's;
    // `neck2` a second head's neck, which looks as the first (the brahmin's).
    std::string spine, neck, head, neck2;
    // A creature (catalog `creature` in place of `mech`, the brahmin): an animal ridden on its back. The rider shows, sees from
    // their own eyes and rides `saddle`, the bone under the seat, so they bob, pitch and roll with its back. Each hand is
    // carried by its bone in `hands` (left, right) from where `rider.steering`'s node and hands have it in the rest pose
    // (the idle's first frame), as on a neck. The torso never turns; the heads look with the view. Unridden it loafs: its
    // idle loops and every `idle_seconds` (least, most) it plays one of `idles` through, each a list of clips. A clip's
    // `SoundPlay.<name>` mark plays the catalog's sound `<name>`. Built only at a brahmin pen. Hit, or with a shot close by, it
    // plays one of `spooks`, listed as `idles`. With a `swim` clip it floats in water deeper than `swim` (0: it wades and stops).
    // One that leaps lands on its feet from up to `fall`; from higher it tumbles, is hurt and throws its rider.
    // With an `accel` (m/s^2) it carries its speed: it gathers and loses pace, turns wide at a run and stands before it goes the other way.
    struct Creature {
        std::string saddle;
        std::array<std::string, 2> hands;
        std::vector<std::vector<std::string>> idles, spooks;
        std::array<float, 2> idleSeconds{8.0F, 20.0F};
        float swim = 0, fall = 450.0F, accel = 0;
    };
    std::optional<Creature> creature;
    std::vector<std::array<std::string, 3>> legs;
    // From the head's bone, its own turn left out: to its eyes. And the shapes first person leaves out: the head itself.
    Vec3 eye;
    std::vector<std::string> headShapes;
    float turnRate = 0.4F, torsoRate = 1.0F, run = 1.5F;  // radians a second; times the walk
    float reach = 200.0F, wade = 500.0F;                  // game units: its middle to its front, and the water it walks in
    // The box of its body's collision above the waist: its own shots start past it.
    Vec3 trunkLo, trunkHi;
    // What a foot does where it lands: `tread` under a step, `stomp` the whole attack (damage at its middle, radius).
    struct Foot {
        float damage = 0, radius = 0;
    };
    Foot tread, stomp;
    // Its voice on the horn key: files of `folder` (under Sound\\Voice, without their type) through the SOPM `output`.
    std::string voiceFolder;
    std::optional<FormKey> voiceOutput;
    std::vector<std::string> voice;
};

// A hover car (BoatRules.h HoverAsBoat): the boat's model floats it `height` game units (its bottom, the NIF origin) over
// the ground or water under it and ahead, on a box of `half_beam` x `half_length`; its wheels cast on nothing.
// With a `flight` the land key takes it off as a rotorcraft, and landing puts it back on its cushion (FlightOf).
struct Hover {
    float height = 0, halfBeam = 0, halfLength = 0;
    float thrust = 1.0F, topSpeedKmh = 60.0F, turnDegPerS = 40.0F;
    std::optional<RotorFlight> flight;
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

// A part VATS can target and a shot can take off (catalog `vats`, PartRules.h): a node of the model, what it is, its
// VATS to-hit chance (0..100) and the share of the vehicle's health that takes it off. Negative: the kind's default.
struct VatsPart {
    // kTrack is never a catalog's: PartsOf gives a tracked vehicle its two.
    enum class Kind : std::uint8_t { kBody, kWheel, kWing, kRotor, kTrack };
    std::string node;
    Kind kind = Kind::kBody;
    float chance = -1, health = -1;
    // Nodes of their own that go with it: a vertibird's nacelle hangs on its wing.
    std::vector<std::string> with;
    // What goes off where it was (an EXPL), as a fuel tank does.
    std::optional<FormKey> explosion{};
};

// An armor model (catalog `ballistics`, Armor.cpp): a NIF whose meshes are plates, never drawn, and each one's thickness.
// A vehicle without one takes hits on its health alone.
struct Ballistics {
    struct Plate {
        std::string mesh;
        float mm = 0, strength = 1.0F;
        // The vehicle's node it turns with.
        std::string node;
    };
    std::string model;
    std::vector<Plate> plates;
    // Plates left out: no thickness.
    std::vector<std::string> malformed;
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
// Metres (`hop_height`).
inline constexpr float kTwoWheelerHop = 0.8F;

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

// A hit's kind, from the resistance the engine names with it (Vehicles.cpp KindOf): physical damage is ballistic,
// or explosive inside a blast.
enum class DamageKind : std::uint8_t { kBallistic, kEnergy, kExplosive, kFire, kRadiation, kOther };

// The share of each kind of hit a vehicle stops (catalog `resist`), -1 to 1: under 0 it takes more. Absent: a civilian
// vehicle's.
struct Resist {
    float ballistic = 0.05F, energy = 0.05F, explosive = 0, fire = 0, radiation = 0.25F;
    // `always`: applies whatever [Vehicles] bDamageResistances says, so an add-on's heavy armor holds for every player.
    bool always = false;
};

inline float Resisted(float damage, DamageKind kind, const Resist& r)
{
    float share = 0;
    switch (kind) {
    case DamageKind::kBallistic: share = r.ballistic; break;
    case DamageKind::kEnergy: share = r.energy; break;
    case DamageKind::kExplosive: share = r.explosive; break;
    case DamageKind::kFire: share = r.fire; break;
    case DamageKind::kRadiation: share = r.radiation; break;
    case DamageKind::kOther: break;
    }
    return damage * (1.0F - std::clamp(share, -1.0F, 1.0F));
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

// A hulk model's frame against its vehicle's model (catalog `hulk_frames`: [yaw, x, y]): the degrees the vehicle's heading
// is the wreck's plus, and the vehicle's origin in the hulk model's frame.
struct HulkFrame {
    float yawDeg = 0, x = 0, y = 0;
};

// The driving HUD's layout (VehicleUi.cpp): what fits the vehicle, or the catalog's `hud`.
enum class HudKind : std::uint8_t { kDial, kBars, kWalker, kFlight, kCreature, kMarine };
inline std::optional<HudKind> ParseHudKind(std::string_view text)
{
    constexpr std::array<std::pair<std::string_view, HudKind>, 6> kNames{{{"dial", HudKind::kDial}, {"bars", HudKind::kBars}, {"walker", HudKind::kWalker},
                                                                          {"flight", HudKind::kFlight}, {"creature", HudKind::kCreature}, {"marine", HudKind::kMarine}}};
    for (const auto& [name, kind] : kNames)
        if (name == text) return kind;
    return std::nullopt;
}

struct Config {
    std::string editorId;
    bool rail = false;
    // The rail provider switches this engine's lights (B21RailLights).
    bool railLights = false;
    // Catalog `hud`: overrides HudKindOf's pick.
    std::optional<HudKind> hud;
    // The engine's destructible-object health (DEST) the plugin gives the FURN, and what it goes off with at 0:
    // vanilla's car nuke, CarNukeLargeVehicles, by default.
    std::uint32_t health = kDefaultHealth;
    FormKey explosion{"Fallout4.esm", 0x023D3B};
    // Offered only with this plugin loaded (`needs_plugin`): the vehicle belongs to a DLC our plugin does not master.
    std::string needsPlugin;
    // The model it is swapped to when destroyed (a STAT; the destroying stage's replacement model). None: it keeps
    // its own model, charred.
    std::optional<FormKey> wreck;
    // The rest of a `wreck` list: each reference is wrecked into one of them all. Forms with a DEST of their own (MSTT).
    std::vector<FormKey> moreWrecks;
    // Vanilla wreck bases (burned-out hulk statics) a placed one of which the player can restore into this vehicle
    // (Restore.cpp, HulkTable).
    std::vector<FormKey> hulks;
    // Each hulk's model against the vehicle's (catalog `hulk_frames`, written by tools/fit_hulks.py; none: the same frame).
    std::map<FormKey, HulkFrame> hulkFrames;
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
    // The basic and the improved kits a full repair or a wreck's rebuild takes (catalog `repair_kits`: {"basic": n,
    // "improved": n}); 0: that kind does not mend it.
    std::array<std::uint32_t, 2> repairKits{repair::kKitsForFull, repair::kImprovedKitsForFull};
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
    // `enclosed`: its seats are roofed and walled in (cars, vans, cabs, cockpits), so a rider is out of the weather
    // (Shelter.h). `heater`: fitted with the Heater (vmods/Shared/Heater.json).
    bool enclosed = false;
    bool heater = false;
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
    Vacuum vacuum;
    // Flown with PlaneRules.h on top of the Havok vehicle, which only taxis it.
    bool plane = false;
    bool soloGunner = false;
    // The airframe's axes in the model's frame (`plane.trim`): a model parked nose-up and banked is flown level.
    Basis airframe;
    LandingGear landingGear;
    // A plane's flaps (`deg` down), and its ailerons and rudders (`deg` at full right) and elevators (`deg` at full nose
    // up; a boat's are a submarine's diving planes), hinged as gear parts are. A part in several turns by them all.
    LandingGear flaps, ailerons, elevators, rudders;
    // Its bomb bay doors, hinged as gear parts are (`deg` open): open while its bombs (a `drop` weapon) or a `bay` weapon
    // are selected, or bombs are falling (PlaneRules.h BayOpenAsked); both wait for them.
    LandingGear bayDoors;
    PlaneFlight flight;
    JetFlames flames;
    Propeller propeller;
    std::optional<Boat> boat;
    std::optional<ShipCabin> cabin;
    // A ground vehicle that floats as a boat in water deep enough (catalog `amphibious`, BoatRules.h Swims).
    std::optional<Boat> amphibious;
    std::optional<Hover> hover;
    std::optional<Rotorcraft> rotor;
    std::optional<Airship> airship;
    std::optional<Mech> mech;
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
    // How far the hop lifts the front axle, or all of a two-wheeler (metres, `hop_height`; HopRules.h); 0: it does not hop.
    // Absent: kTwoWheelerHop on a two-wheeler (`lean_node`), else this.
    float hopHeight = 0.3F;
    // Off for a vehicle with no interior to look out of: it is driven from the chase view only.
    bool firstPerson = true;
    // The driver is hidden while seated (default: when there is no first person, the seat being inside the hull).
    bool hideDriver = false;
    bool allowPowerArmor = false;
    // A node under the NIF root, at its origin, that everything drawn hangs under: a two-wheeler leans into its
    // turns by it, rider and all. The chassis body itself stays upright.
    std::string leanNode;
    // A monowheel's frame, under `lean_node`; none for the rest.
    std::optional<Swing> swing;
    // Only the Spaceship Terminal builds and takes it (`spaceship`).
    bool spaceship = false;
    // Whether a build terminal lists it (`buildable`).
    bool buildable = true;
    // The player may own only one (`one`).
    bool one = false;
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
    // What it does to the actors it runs over, over what its mass alone would (`ram_damage`: spikes).
    float ramDamage = 1.0F;
    Saws saws;
    // The paint jobs Customize offers, its own first; fewer than two: no choice.
    std::vector<Paint> paints;
    WheelCollide wheelCollide = WheelCollide::kSetting;
    std::optional<Interior> interior;
    // The catalog's `vats` parts, besides those every vehicle gets (PartRules.h PartsOf).
    std::vector<VatsPart> vats;
    std::optional<Ballistics> ballistics;
    // What its mods do (ModRules.h Fit): the share of damage it takes, how far its wheels hang below where the model has
    // them and how far it stands over the ground it was modelled on (game units; under 0 lower).
    float damageTaken = 1.0F, wheelDrop = 0, stance = 0;
    Resist resist;
    shield::Spec shield;
    // `armor_stops_blasts`: a blast's physical damage does not reach its health, whatever [Vehicles] bDamageResistances
    // says; the blast's energy, fire and radiation still do (an energy weapon's blast, a nuke's heat and rads).
    bool armorStopsBlasts = false;
    // Its base form and its catalog entry, for a mod to fit and to change (Mod::set).
    FormKey key;
    std::string source;
};

// Decide from the fitted vehicle, even if its gun is empty, out of arc or missing a loaded form.
inline bool RiderPistol(const Config& c) { return c.rider.gun && c.weapons.empty() && c.gunners.empty(); }

inline bool IsCreature(const Config& c) { return c.mech && c.mech->creature; }

// An aircraft carrier: a ferry with docks on its deck.
inline bool IsCarrier(const Config& c) { return c.boat && c.boat->ferry && !c.boat->ferry->docks.empty(); }

// A towed vehicle: its own base form (an activator with a chassis body), its own Havok vehicle (wheels and physics,
// no engine of its own), joined to the truck's chassis by a ball joint from `hitch` (truck frame) to `kingpin` (its
// frame), game units; `axle` (its frame) is the middle of its wheels, where it stands on its tyres. With `dog` (its
// frame, where a dog's origin goes) it is a dog cart: there only while a dog companion rides in it or follows (FateOf).
// `foldDeg`: the most it turns from straight behind (TrailerRules.h FoldRate), as the two bodies pass through each other; 0: any.
// `seats` and `carry`: in its frame too.
struct Trailer {
    // A companion's place: where their origin goes, for one who sits the floor under the seat.
    struct Seat {
        Vec3 at;
        bool stand = false;
    };
    // The room for one vehicle parked on it: where its front end goes, on the deck, and the most it measures across and along.
    struct Carry {
        struct Ramp {
            FerryRamp pivot;
            float length = 0, halfWidth = 0;
        };
        Vec3 front;
        float width = 0, length = 0;
        std::optional<Ramp> ramp;
    };
    FormKey form;
    Vec3 hitch, kingpin, axle;
    Config vehicle;
    std::optional<Vec3> dog;
    float foldDeg = 0;
    std::vector<Seat> seats;
    std::optional<Carry> carry;
    // It keeps its own wheels behind a vehicle with none but its stock ones; any other gets copies of those (Mods.cpp).
    bool ownWheels = false;
};

inline bool HasTrailerRamp(const Config& c) { return c.trailer && c.trailer->carry && c.trailer->carry->ramp; }
// Its driver works the lift by its key; a tow truck's hook works its own.
inline bool LiftsByHand(const Config& c) { return !c.lift.node.empty() && !c.hook.tow; }
inline bool HasRamps(const Config& c) { return HasTrailerRamp(c) || (c.boat && c.boat->ferry && !c.boat->ferry->ramps.empty()); }

struct VehicleData {
    std::map<FormKey, Config> vehicles;
    // A catalog's top-level `paints`: paint jobs for a vehicle another catalog ships (an add-on's skins).
    std::map<FormKey, std::vector<Paint>> extraPaints;
    // A catalog's top-level `reticles`: a picture under Data drawn in place of each named reticle style, for every gun.
    std::map<std::string, std::string> reticles;
    // A catalog's top-level `penetration`: what an AMMO's, PROJ's or WEAP's rounds do to armor.
    std::map<FormKey, ballistics::Round> rounds;
    std::size_t skipped = 0;
};

namespace detail {
using Json = nlohmann::json;

inline void Read(const Json& j, const char* key, float& out)
{
    if (const auto it = j.find(key); it != j.end() && it->is_number()) out = it->get<float>();
}
inline void Read(const Json& j, const char* key, std::optional<float>& out)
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
    Read(w, "arch_rise", out.archRise);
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
    if (out.radius <= 0 || out.mass <= 0 || out.suspensionLength <= 0 || out.suspensionStrength <= 0 || out.suspensionSag < 0 || out.archRise < 0) return std::nullopt;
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

// A round (`penetration`): its `type` and the numbers it needs. None when it is absent or could not go through anything.
inline std::optional<ballistics::Round> ParseRound(const Json& j)
{
    if (!j.is_object()) return std::nullopt;
    std::string type = "ap";
    Read(j, "type", type);
    const auto kind = ballistics::KindNamed(type);
    if (!kind) return std::nullopt;
    auto r = ballistics::Typical(*kind);
    Read(j, "caliber_mm", r.caliber);
    Read(j, "mass_kg", r.mass);
    Read(j, "velocity_ms", r.velocity);
    Read(j, "k", r.k);
    Read(j, "n", r.n);
    Read(j, "penetration_mm", r.penetration);
    Read(j, "ricochet_deg", r.ricochetDeg);
    const bool byFormula = ballistics::Kinetic(*kind) && r.caliber > 0 && r.mass > 0 && r.velocity > 0;
    if (!(r.n > 0) || !(r.k > 0) || !(r.penetration > 0 || byFormula)) return std::nullopt;
    return r;
}
inline std::optional<ballistics::Round> ParseRound(const Json& j, const char* key)
{
    const auto it = j.find(key);
    return it != j.end() ? ParseRound(*it) : std::nullopt;
}

inline Weapon ParseWeapon(FormKey form, const Json& j)
{
    Weapon out{std::move(form)};
    Read(j, "name", out.name);
    Read(j, "recharge_seconds", out.rechargeSeconds);
    Read(j, "shots_per_charge", out.shotsPerCharge);
    Read(j, "reload_seconds", out.reloadSeconds);
    out.fireSound = Key(j, "fire_sndr");
    out.ammo = Key(j, "ammo");
    out.projectile = Key(j, "projectile");
    out.shell = Key(j, "shell");
    out.stream = Key(j, "stream");
    Read(j, "drop", out.drop);
    Read(j, "bay", out.bay);
    Read(j, "lob", out.lob);
    Read(j, "hurled", out.hurled);
    Read(j, "shot_seconds", out.shotSeconds);
    Read(j, "crosshair", out.crosshair);
    out.penetration = ParseRound(j, "penetration");
    out.shotSeconds = std::max(0.0F, out.shotSeconds);
    // A shell with neither an EXPL nor a WEAP is dropped.
    if (const auto it = j.find("warheads"); it != j.end() && it->is_array())
        for (const auto& entry : *it) {
            if (!entry.is_object()) continue;
            Weapon::Warhead w{.explosion = Key(entry, "explosion"), .round = Key(entry, "round")};
            if (!w.explosion && !w.round) continue;
            Read(entry, "name", w.name);
            Read(entry, "hit_damage", w.hitDamage);
            Read(entry, "speed_scale", w.speedScale);
            Read(entry, "reticle", w.reticle);
            w.penetration = ParseRound(entry, "penetration");
            w.hitDamage = std::max(0.0F, w.hitDamage);
            if (w.speedScale <= 0) w.speedScale = 1.0F;
            out.warheads.push_back(std::move(w));
        }
    if (const auto it = j.find("guided"); it != j.end() && (it->is_object() || *it == true)) {
        float turn = 30.0F;
        if (it->is_object()) Read(*it, "turn_deg_per_s", turn);
        if (turn > 0) out.guidedTurnDegPerS = turn;
    }
    if (const auto it = j.find("sight"); it != j.end() && it->is_object()) {
        auto& s = out.sight.emplace();
        if (const auto zoom = it->find("zoom"); zoom != it->end() && zoom->is_array() && zoom->size() == 2 && (*zoom)[0].is_number() && (*zoom)[1].is_number())
            s.zoomMin = (*zoom)[0].get<float>(), s.zoomMax = (*zoom)[1].get<float>();
        Read(*it, "zoom_step", s.zoomStep);
        Read(*it, "zoom_start", s.zoomStart);
        Read(*it, "reticle", s.reticle);
        if (!(s.zoomMin >= 1.0F && s.zoomMax >= s.zoomMin)) s.zoomMin = Weapon::Sight{}.zoomMin, s.zoomMax = Weapon::Sight{}.zoomMax;
        if (s.zoomStep <= 0) s.zoomStep = Weapon::Sight{}.zoomStep;
        s.zoomStart = std::clamp(s.zoomStart, s.zoomMin, s.zoomMax);
    }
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
    // An entry is the muzzle node's name, or {node, recoil, travel, aims, spins}; one without a node is dropped.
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
                Read(entry, "hatch", muzzle.hatch);
                Read(entry, "aims", muzzle.aims);
                Read(entry, "spins", muzzle.spins);
                Read(entry, "slews", muzzle.slews);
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
        Read(entry, "player", gun.player);
        Read(entry, "hidden", gun.hidden);
        if (entry.contains("first_person_eye")) Read(entry, "first_person_eye", gun.firstPersonEye.emplace());
        Read(entry, "first_person_pitch", gun.firstPersonPitch);
        if (!gun.weapon.muzzles.empty() && !gun.yaw.empty() && !gun.tilt.empty() && entry.contains("left_grip") && entry.contains("right_grip"))
            out.gunners.push_back(std::move(gun));
    }
}

// A `flight` that cannot fly skips the vehicle.
inline std::optional<RotorFlight> ParseRotorFlight(const Json& flight)
{
    RotorFlight f;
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
    return f;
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

// Where a rider's feet go: `feet`, with a left and a right.
inline std::optional<std::array<Vec3, 2>> ParseFeet(const Json& of, const char* key = "feet")
{
    const auto& feet = Group(of, key);
    constexpr float kUnset = std::numeric_limits<float>::quiet_NaN();
    std::array<Vec3, 2> pegs{Vec3{kUnset, kUnset, kUnset}, Vec3{kUnset, kUnset, kUnset}};
    Read(feet, "left", pegs[0]);
    Read(feet, "right", pegs[1]);
    if (std::isnan(pegs[0].x) || std::isnan(pegs[1].x)) return std::nullopt;
    return pegs;
}

inline void ParseExtras(const Json& v, Config& out)
{
    Read(v, "boost", out.boost);
    if (const auto it = v.find("boost_tuning"); it != v.end() && it->is_object()) {
        auto& t = out.boostTuning;
        Read(*it, "vertical_force", t.verticalForce);
        Read(*it, "forward_force", t.forwardForce);
        // In m/s^2 in place of the forces, for one mod on vehicles of any mass.
        float up = 0, ahead = 0;
        Read(*it, "vertical_accel", up);
        Read(*it, "forward_accel", ahead);
        if (up > 0) t.verticalForce = up * out.physics.mass;
        if (ahead > 0) t.forwardForce = ahead * out.physics.mass;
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
    Read(v, "allow_power_armor", out.allowPowerArmor);
    Read(v, "pivot_deg_per_s", out.pivotDegPerS);
    Read(v, "skid_steer", out.skidSteer);
    Read(v, "first_person_eye", out.firstPersonEye);
    Read(v, "first_person_pitch", out.firstPersonPitch);
    Read(v, "lean_node", out.leanNode);
    if (!v.contains("hop_height") && !out.leanNode.empty()) out.hopHeight = kTwoWheelerHop;
    if (const auto& s = Group(v, "swing"); !s.empty()) {
        Swing swing;
        Read(s, "node", swing.node);
        Read(s, "gear", swing.gear);
        Read(s, "deg_per_g", swing.degPerG);
        Read(s, "gear_ratio", swing.gearRatio);
        if (!swing.node.empty() && !out.leanNode.empty()) out.swing = std::move(swing);
    }
    Read(v, "spaceship", out.spaceship);
    Read(v, "buildable", out.buildable);
    Read(v, "one", out.one);
    Read(v, "ram_damage", out.ramDamage);
    out.ramDamage = std::max(0.0F, out.ramDamage);
    const auto& saws = Group(v, "saws");
    if (const auto nodes = saws.find("nodes"); nodes != saws.end() && nodes->is_array())
        for (const auto& node : *nodes)
            if (node.is_string()) out.saws.nodes.push_back(node.get<std::string>());
    Read(saws, "rpm", out.saws.rpm);
    Read(saws, "radius", out.saws.radius);
    Read(saws, "damage", out.saws.damage);
    Read(v, "chase_distance", out.chaseDistance);
    if (const auto trunk = v.find("trunk"); trunk != v.end() && trunk->is_number() && trunk->get<double>() > 0.0)
        out.trunk = static_cast<float>(std::min(trunk->get<double>(), 1e6));
    out.armor = v.contains("creature") ? 0.0F : out.leanNode.empty() ? 1.0F : kTwoWheelerArmor;
    if (const auto armor = v.find("armor"); armor != v.end() && armor->is_number() && armor->get<double>() >= 0.0 && armor->get<double>() <= 1.0)
        out.armor = static_cast<float>(armor->get<double>());
    const auto& resist = Group(v, "resist");
    Read(resist, "ballistic", out.resist.ballistic);
    Read(resist, "energy", out.resist.energy);
    Read(resist, "explosive", out.resist.explosive);
    Read(resist, "fire", out.resist.fire);
    Read(resist, "radiation", out.resist.radiation);
    Read(resist, "always", out.resist.always);
    Read(v, "armor_stops_blasts", out.armorStopsBlasts);
    const auto& shield = Group(v, "shield");
    Read(shield, "strength", out.shield.strength);
    Read(shield, "delay", out.shield.delay);
    Read(shield, "recharge_seconds", out.shield.rechargeSeconds);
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
    if (std::vector<FormKey> list; keys("wreck", list), !list.empty()) {
        out.wreck = list.front();
        out.moreWrecks.assign(list.begin() + 1, list.end());
    }
    keys("hulks", out.hulks);
    for (const auto& [hulk, frame] : Group(v, "hulk_frames").items())
        if (const auto key = ParseKey(hulk); key && frame.is_array() && frame.size() == 3 && std::ranges::all_of(frame, [](const Json& n) { return n.is_number(); }))
            out.hulkFrames[*key] = {frame[0].get<float>(), frame[1].get<float>(), frame[2].get<float>()};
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
    for (const auto& [kind, count] : Group(v, "repair_kits").items())
        if (const std::size_t i = kind == "basic" ? 0 : kind == "improved" ? 1 : 2; i < 2 && count.is_number() && count.get<double>() >= 0.0)
            out.repairKits[i] = static_cast<std::uint32_t>(std::min(count.get<double>(), 100.0));
    if (const auto rate = v.find("fuel_rate"); rate != v.end() && rate->is_number() && rate->get<double>() > 0.0)
        out.fuelRate = static_cast<float>(std::min(rate->get<double>(), 100.0));
    Read(v, "fuel", out.fuel);
    Read(v, "armored", out.armored);
    Read(v, "enclosed", out.enclosed);
    Read(v, "heater", out.heater);
    if (const auto type = v.find("fuel_type"); type != v.end() && type->is_string()) {
        out.fuelItem = ParseKey(type->get<std::string>());
        out.fuelType = out.fuelItem ? fuel::Type::kItem : fuel::ParseType(type->get<std::string>());
    }
    // An unknown name keeps the HUD HudKindOf picks.
    if (const auto hud = v.find("hud"); hud != v.end() && hud->is_string()) out.hud = ParseHudKind(hud->get<std::string>());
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
        Read(*rider, "roof", out.rider.roof);
        Read(*rider, "floor", out.rider.floor);
        out.rider.footrest = ParseFeet(*rider, "footrest");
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
        Read(*rider, "gun", out.rider.gun);
        out.rider.gun &= !out.rider.steeringNode.empty();
        const auto& pedals = Group(*rider, "pedals");
        Rider::Pedals p;
        Read(pedals, "crank", p.crank);
        Read(pedals, "left", p.pedals[0]);
        Read(pedals, "right", p.pedals[1]);
        Read(pedals, "metres_per_turn", p.metresPerTurn);
        if (!p.crank.empty() && !p.pedals[0].empty() && !p.pedals[1].empty() && p.metresPerTurn > 0) out.rider.pedals = p;
        out.rider.feet = ParseFeet(*rider);
        Read(*rider, "footpeg_model", out.rider.footpegModel);
        Read(*rider, "sidecar", out.rider.sidecar);
        Read(*rider, "corner_leg_deg", out.rider.cornerLegDeg);
        out.rider.cornerLegDeg = std::max(0.0F, out.rider.cornerLegDeg);
        Read(*rider, "wheelie_deg", out.rider.wheelieDeg);
        out.rider.wheelieDeg = std::max(0.0F, out.rider.wheelieDeg);
        Read(*rider, "air_stand", out.rider.airStand);
        out.rider.airStand = std::max(0.0F, out.rider.airStand);
        Read(*rider, "whip_deg", out.rider.whipDeg);
        out.rider.whipDeg = std::max(0.0F, out.rider.whipDeg);
        Read(*rider, "crash_g", out.rider.crashG);
        out.rider.crashG = std::max(0.0F, out.rider.crashG);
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
    // A number is VCTT's mount angle (`pitch`, above); this pair is how far down and up the gun goes.
    if (const auto arc = turret.find("pitch_deg"); arc != turret.end() && arc->is_array() && arc->size() == 2 && (*arc)[0].is_number() &&
        (*arc)[1].is_number() && (*arc)[0].get<float>() <= 0 && (*arc)[1].get<float>() >= 0)
        out.turret.pitchMinDeg = (*arc)[0].get<float>(), out.turret.pitchMaxDeg = (*arc)[1].get<float>();
    Read(turret, "carries_driver", out.turret.carriesDriver);
    if (turret.contains("view_eye")) {
        Read(turret, "view_eye", out.turret.viewEye.emplace());
        Read(turret, "view_back", out.turret.viewBack);
        out.firstPerson = true;
    }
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
    Read(lamps, "node", out.fx.lamps.node);
    out.fx.boost = Key(fx, "boost");
    out.fx.verticalBoost = Key(fx, "vertical_boost");
    out.fx.exhaust = Key(fx, "exhaust");
    for (const auto& [key, nodes] : {std::pair{"thrusters", &out.fx.thrusters}, std::pair{"vertical_thrusters", &out.fx.verticalThrusters}})
        if (const auto it = fx.find(key); it != fx.end() && it->is_array())
            for (const auto& node : *it) if (node.is_string()) nodes->push_back(node.get<std::string>());
    if (const auto it = fx.find("exhausts"); it != fx.end() && it->is_array())
        for (const auto& pipe : *it) {
            ExhaustPipe p;
            if (pipe.is_string()) p.node = pipe.get<std::string>();
            else if (pipe.is_object()) {
                Read(pipe, "at", p.at);
                Read(pipe, "along", p.along);
            }
            if (p.node.empty() && Dot(p.along, p.along) == 0.0F) continue;
            out.fx.exhausts.push_back(std::move(p));
        }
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
    if (auto drum = ParsePropeller(Group(v, "drum")); drum.rpm > 0) {
        out.propeller = std::move(drum);
        out.propeller.steady = true;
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
    if (const auto it = lift.find("slides"); it != lift.end() && it->is_array()) {
        for (const auto& row : *it) {
            if (!row.is_object()) continue;
            LiftSlide slide;
            Read(row, "node", slide.node);
            Read(row, "by", slide.by);
            Read(row, "to", slide.to);
            if (!slide.node.empty() && slide.by.Length() > 0) out.lift.slides.push_back(std::move(slide));
        }
        // The first is read for where the lift is, which a stretching one does not tell.
        if (!out.lift.slides.empty() && out.lift.slides.front().to.Length() > 0) out.lift.slides.clear();
        if (!out.lift.slides.empty()) out.lift.node = out.lift.slides.front().node;
    }
    if ((out.lift.maxDeg == 0 && out.lift.slides.empty()) || out.lift.seconds <= 0) out.lift = {};
    const auto& hook = Group(v, "hook");
    Read(hook, "node", out.hook.node);
    Read(hook, "reach", out.hook.reach);
    Read(hook, "beam", out.hook.beam);
    const auto& load = Group(hook, "max_load");
    Read(load, "width", out.hook.maxWidth);
    Read(load, "height", out.hook.maxHeight);
    Read(load, "mech_height", out.hook.maxMechHeight);
    if (const auto it = load.find("classes"); it != load.end() && it->is_array())
        for (const auto& row : *it) out.hook.classes.push_back(row.is_string() ? ParseBuildClass(row.get<std::string>()) : BuildClass::kNone);
    if (const auto it = hook.find("tow"); it != hook.end() && it->is_object()) {
        auto& tow = out.hook.tow.emplace();
        Read(*it, "carry", tow.carry);
        Read(*it, "max_mass", tow.maxMass);
        tow.carry = std::clamp(tow.carry, 0.0F, 1.0F);
        if (out.lift.node.empty()) out.hook = {};
    }
    // A misspelt class drops the hook, as one drops a mod (ParseMod).
    if (out.hook.reach <= 0 || std::ranges::find(out.hook.classes, BuildClass::kNone) != out.hook.classes.end()) out.hook = {};
    const auto& vacuum = Group(v, "vacuum");
    Read(vacuum, "mouth", out.vacuum.mouth);
    Read(vacuum, "half_width", out.vacuum.halfWidth);
    Read(vacuum, "reach", out.vacuum.reach);
    if (out.vacuum.reach <= 0 || out.vacuum.halfWidth < 0 || out.trunk <= 0 || !out.weapons.empty() || !out.hook.node.empty()) out.vacuum = {};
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
        out.bayDoors = ParseGear(Group(*plane, "bay_doors"));
        Read(*plane, "solo_gunner", out.soloGunner);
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

// A catalog's [x, y, z, heading in degrees].
inline std::optional<Spot> ParseSpot(const Json& in, const char* key)
{
    const auto it = in.is_object() ? in.find(key) : in.end();
    if (it == in.end() || !it->is_array() || it->size() != 4 || !std::ranges::all_of(*it, [](const Json& n) { return n.is_number(); })) return std::nullopt;
    return Spot{{(*it)[0].get<float>(), (*it)[1].get<float>(), (*it)[2].get<float>()}, (*it)[3].get<float>() * std::numbers::pi_v<float> / 180.0F};
}

inline std::optional<ShipCabin> ParseShipCabin(const Json& home)
{
    const auto door = ParseSpot(home, "door"), deck = ParseSpot(home, "deck");
    const auto hatch = Key(home, "hatch"), marker = Key(home, "marker"), arrival = Key(home, "arrival");
    const auto exits = home.find("exits");
    if (!door || !deck || !hatch || !marker || !arrival || exits == home.end() || !exits->is_array() || exits->empty()) return std::nullopt;
    ShipCabin cabin{*door, *deck, *hatch, *marker, *arrival};
    for (const auto& exit : *exits) {
        const auto key = exit.is_string() ? ParseKey(exit.get<std::string>()) : std::nullopt;
        if (!key) return std::nullopt;
        cabin.exits.push_back(*key);
    }
    return cabin;
}

// A converted Starfield seat is its marker alone. The robot's marker lies on the cargo floor; the front ones hang under the
// footwell by about the same on every rover.
inline void FitStarfieldSeat(Seat& seat)
{
    if (seat.floor || !seat.keyword.starts_with("Vehicle") || !seat.keyword.ends_with("Seat")) return;
    constexpr float kFootwellOverMarker = 9.5F, kFeetAhead = 40.0F, kFeetApart = 10.0F, kDogBehindMarker = 26.0F;
    const Vec3 at = seat.offset * kHavokToGame;
    if (seat.keyword != "VehicleVascoSeat") {
        seat.floor = at.z + kFootwellOverMarker;
        return;
    }
    seat.cargoFloor = seat.openTop = true;
    seat.floor = at.z;
    const Basis faces = RotateZ(-seat.facingDeg * std::numbers::pi_v<float> / 180.0F);
    if (!seat.footrest) seat.footrest = {at + faces.Apply({-kFeetApart, kFeetAhead, 0}), at + faces.Apply({kFeetApart, kFeetAhead, 0})};
    if (!seat.dog) seat.dog = at + faces.Apply({0, kDogBehindMarker, 0});
}

inline std::optional<Config> ParseVehicle(const Json& v)
{
    if (!v.is_object()) return std::nullopt;
    Config out;
    Read(v, "editor_id", out.editorId);
    Read(v, "needs_plugin", out.needsPlugin);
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
        a.topDeck = ParseSpot(*airship, "top_deck");
        if (const auto cabin = airship->find("cabin"); cabin != airship->end()) {
            out.cabin = ParseShipCabin(*cabin);
            if (!out.cabin || airship->contains("home")) return std::nullopt;
        }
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
        if (const auto docks = airship->find("docks"); docks != airship->end() && docks->is_array())
            for (const auto& row : *docks) {
                const auto at = ParseSpot(row, "at");
                if (!at) return std::nullopt;
                Dock one{*at};
                Read(row, "exit", one.exit);
                Read(row, "roof", one.roof);
                Read(row, "deck", one.deck);
                Read(row, "launch", one.launch);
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
            const auto door = ParseSpot(*home, "door"), deck = ParseSpot(*home, "deck"), arrival = ParseSpot(*home, "arrival");
            if (!door || !deck || !arrival) return std::nullopt;
            a.home = Home{*door, *deck, *arrival, ParseSpot(*home, "fore_door"), ParseSpot(*home, "fore_deck"), ParseSpot(*home, "nose_door"), ParseSpot(*home, "nose_deck")};
            if (const auto fixtures = home->find("fixtures"); fixtures != home->end() && fixtures->is_array())
                for (const auto& row : *fixtures) {
                    std::string ref;
                    const auto at = ParseSpot(row, "at");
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
    const auto creature = v.find("creature");
    if (const auto mech = creature != v.end() ? creature : v.find("mech"); mech != v.end()) {
        if (!mech->is_object() || (creature != v.end() && v.contains("mech")) || v.contains("airship") || v.contains("wheels") || v.contains("boat") ||
            v.contains("hover") || v.contains("rotor") || v.contains("plane"))
            return std::nullopt;
        Mech m;
        constexpr float kDeg = std::numbers::pi_v<float> / 180.0F;
        float turnDeg = m.turnRate / kDeg, torsoDeg = m.torsoRate / kDeg;
        Read(*mech, "rig", m.rig);
        Read(*mech, "spine", m.spine);
        Read(*mech, "neck", m.neck);
        Read(*mech, "head", m.head);
        Read(*mech, "neck2", m.neck2);
        if (creature != v.end()) {
            auto& c = m.creature.emplace();
            Read(*mech, "saddle", c.saddle);
            Read(*mech, "left_hand", c.hands[0]);
            Read(*mech, "right_hand", c.hands[1]);
            if (const auto every = mech->find("idle_seconds"); every != mech->end() && every->is_array() && every->size() == 2 && (*every)[0].is_number() && (*every)[1].is_number())
                c.idleSeconds = {(*every)[0].get<float>(), (*every)[1].get<float>()};
            Read(*mech, "swim", c.swim);
            Read(*mech, "fall", c.fall);
            Read(*mech, "accel", c.accel);
            for (const auto& [name, into] : {std::pair{"idles", &c.idles}, std::pair{"spooks", &c.spooks}})
                for (const auto& idle : mech->value(name, Json::array())) {
                    auto& clips = into->emplace_back();
                    if (idle.is_array())
                        for (const auto& clip : idle)
                            if (clip.is_string()) clips.push_back(clip.get<std::string>());
                    if (clips.empty()) return std::nullopt;
                }
            if (c.saddle.empty() || c.hands[0].empty() || c.hands[1].empty() || !(c.idleSeconds[0] > 0) || c.idleSeconds[1] < c.idleSeconds[0]) return std::nullopt;
        }
        Read(*mech, "eye", m.eye);
        Read(*mech, "turn_deg_per_s", turnDeg);
        Read(*mech, "torso_deg_per_s", torsoDeg);
        Read(*mech, "run", m.run);
        Read(*mech, "reach", m.reach);
        Read(*mech, "wade", m.wade);
        Read(*mech, "trunk_min", m.trunkLo);
        Read(*mech, "trunk_max", m.trunkHi);
        for (const auto& [name, foot] : {std::pair{"tread", &m.tread}, std::pair{"stomp", &m.stomp}})
            if (const auto it = mech->find(name); it != mech->end() && it->is_object()) {
                Read(*it, "damage", foot->damage);
                Read(*it, "radius", foot->radius);
            }
        if (const auto voice = mech->find("voice"); voice != mech->end() && voice->is_object()) {
            Read(*voice, "folder", m.voiceFolder);
            m.voiceOutput = Key(*voice, "output");
            if (const auto lines = voice->find("lines"); lines != voice->end() && lines->is_array())
                for (const auto& line : *lines)
                    if (line.is_string()) m.voice.push_back(line.get<std::string>());
        }
        m.turnRate = turnDeg * kDeg, m.torsoRate = torsoDeg * kDeg;
        if (const auto shapes = mech->find("head_shapes"); shapes != mech->end() && shapes->is_array())
            for (const auto& name : *shapes)
                if (name.is_string()) m.headShapes.push_back(name.get<std::string>());
        if (const auto legs = mech->find("legs"); legs != mech->end() && legs->is_array())
            for (const auto& leg : *legs) {
                if (!leg.is_array() || leg.size() != 3 || !std::ranges::all_of(leg, [](const Json& n) { return n.is_string(); })) return std::nullopt;
                m.legs.push_back({leg[0].get<std::string>(), leg[1].get<std::string>(), leg[2].get<std::string>()});
            }
        if (m.rig.empty() || m.legs.size() != 2 || m.turnRate <= 0 || m.torsoRate <= 0 || m.run < 1.0F || m.reach <= 0 || m.wade <= 0) return std::nullopt;
        out.mech = std::move(m);
    }
    const auto physics = v.find("physics");
    const auto& physicsJson = physics != v.end() && physics->is_object() ? *physics : Group(v, "physics");
    out.physics = ParsePhysics(physicsJson);
    if (!PhysicsUsable(out.physics)) return std::nullopt;
    Json shared = Group(physicsJson, "wheel");
    shared.update(Group(physicsJson, "suspension"));
    shared.update(Group(physicsJson, "brake"));
    shared.erase("wheels_min_time_to_block");
    // Moved by the plugin as an airship is, a ferry has no Havok vehicle to need wheels.
    const bool ferry = Group(v, "boat").contains("ferry");
    if (ferry && (v.contains("wheels") || v.contains("rotor"))) return std::nullopt;
    if (!out.airship && !out.mech && !ferry) {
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
            if (const auto home = boat->find("home"); home != boat->end()) {
                out.cabin = ParseShipCabin(*home);
                if (!out.cabin) return std::nullopt;
            }
            Read(*boat, "spray", b.spray);
            Read(*boat, "trim_deg", b.trimDeg);
            if (const auto walks = boat->find("walks"); walks != boat->end() && walks->is_array())
                for (const auto& row : *walks) {
                    auto& path = b.walks.emplace_back();
                    if (row.is_array())
                        for (const auto& at : row) Read(nlohmann::json{{"at", at}}, "at", path.emplace_back());
                    if (path.size() < 2) return std::nullopt;
                    for (std::size_t i = 1; i < path.size(); ++i)
                        if ((path[i] - path[i - 1]).Length() < 1.0F) return std::nullopt;
                }
            if (const auto dive = boat->find("dive"); dive != boat->end()) {
                b.dive.emplace();
                if (!dive->is_object() || !dive->contains("exit")) return std::nullopt;
                Read(*dive, "climb", b.dive->climb);
                Read(*dive, "sink", b.dive->sink);
                Read(*dive, "exit", b.dive->exit);
                if (const auto rated = dive->find("rated_depth"); rated != dive->end() && rated->is_number() && rated->get<double>() > 0.0)
                    b.dive->ratedDepth = static_cast<float>(rated->get<double>());
                // A rocket ship's keys up and down are its flight's.
                if (b.dive->climb <= 0 || b.dive->sink <= 0 || v.contains("rotor")) return std::nullopt;
            }
            if (const auto it = boat->find("ferry"); it != boat->end()) {
                if (!it->is_object() || b.dive) return std::nullopt;
                Ferry f;
                Read(*it, "deck_min", f.deckMin);
                Read(*it, "deck_max", f.deckMax);
                Read(*it, "house_min", f.houseMin);
                Read(*it, "house_max", f.houseMax);
                Read(*it, "exit", f.exit);
                Read(*it, "flat_length", f.flatLength);
                Read(*it, "end_rise", f.endRise);
                const auto& ramps = Group(*it, "ramps");
                Read(ramps, "length", f.rampLength);
                Read(ramps, "half_width", f.rampHalfWidth);
                if (const auto hinges = ramps.find("hinges"); hinges != ramps.end() && hinges->is_array())
                    for (const auto& row : *hinges) {
                        FerryRamp ramp;
                        if (row.is_object()) {
                            Read(row, "node", ramp.node);
                            Read(row, "at", ramp.hinge);
                        }
                        if (!ramp.node.empty() && ramp.hinge.y != 0) f.ramps.push_back(std::move(ramp));
                    }
                if (const auto docks = it->find("docks"); docks != it->end() && docks->is_array())
                    for (const auto& row : *docks) {
                        const auto at = ParseSpot(row, "at");
                        if (!at) return std::nullopt;
                        Dock one{*at};
                        Read(row, "exit", one.exit);
                        one.deck = true;
                        f.docks.push_back(std::move(one));
                    }
                const bool ramped = f.ramps.size() == 2 && f.rampLength > 0 && f.rampHalfWidth > 0;
                if (!(ramped || (f.ramps.empty() && !f.docks.empty())) || f.flatLength <= 0 || f.deckMax.x <= f.deckMin.x ||
                    f.deckMax.y <= f.deckMin.y || f.deckMax.z <= 0 || b.turnDegPerS <= 0)
                    return std::nullopt;
                b.ferry = std::move(f);
            }
            Read(*boat, "smoke", b.smoke);
            out.rudders = ParseGear(Group(*boat, "rudders"));
            out.elevators = ParseGear(Group(*boat, "elevators"));
            // `propeller` is the push's point; the screws that are drawn turning are `propeller_spin`.
            if (auto spin = ParsePropeller(Group(*boat, "propeller_spin")); spin.rpm > 0) out.propeller = std::move(spin);
        }
        if (b.draft <= 0 || b.halfBeam <= 0 || b.halfLength <= 0 || b.thrust <= 0 || b.topSpeedKmh <= 0 || b.turnDegPerS < 0) return std::nullopt;
        out.boat = b;
    }
    if (const auto amphibious = v.find("amphibious"); amphibious != v.end()) {
        // Its wheels or tracks drive it ashore, so it is no boat, hover car or aircraft.
        if (!amphibious->is_object() || out.boat || out.wheels.empty() || v.contains("hover") || v.contains("plane") || v.contains("rotor"))
            return std::nullopt;
        Boat b;
        b.turnsAtRest = true;
        Read(*amphibious, "draft", b.draft);
        Read(*amphibious, "half_beam", b.halfBeam);
        Read(*amphibious, "half_length", b.halfLength);
        Read(*amphibious, "propeller", b.propeller);
        Read(*amphibious, "thrust", b.thrust);
        Read(*amphibious, "top_speed_kmh", b.topSpeedKmh);
        Read(*amphibious, "turn_deg_per_s", b.turnDegPerS);
        Read(*amphibious, "turns_at_rest", b.turnsAtRest);
        Read(*amphibious, "spray", b.spray);
        if (auto spin = ParsePropeller(Group(*amphibious, "propeller_spin")); spin.rpm > 0) out.propeller = std::move(spin);
        if (b.draft <= 0 || b.halfBeam <= 0 || b.halfLength <= 0 || b.thrust <= 0 || b.topSpeedKmh <= 0 || b.turnDegPerS < 0) return std::nullopt;
        out.amphibious = b;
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
            if (hover->contains("flight")) {
                h.flight = ParseRotorFlight(Group(*hover, "flight"));
                if (!h.flight) return std::nullopt;
            }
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
        const auto flight = ParseRotorFlight(Group(*rotor, "flight"));
        if (!flight) return std::nullopt;
        r.flight = *flight;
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
        Read(*dock, "roof", d.roof);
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
    if (out.boat && out.editorId == "B21_Veh_Rowboat")
        out.dock = Docking{.mark = {0, 0, out.boat->draft}, .davit = true};
    if (const auto seats = v.find("seats"); seats != v.end() && seats->is_array()) {
        for (const auto& s : *seats) {
            if (!s.is_object()) continue;
            Seat seat;
            Read(s, "marker", seat.marker);
            Read(s, "keyword", seat.keyword);
            Read(s, "offset", seat.offset);
            Read(s, "stand", seat.stand);
            Read(s, "allow_power_armor", seat.allowPowerArmor);
            seat.feet = ParseFeet(s);
            seat.footrest = ParseFeet(s, "footrest");
            Read(s, "floor", seat.floor);
            bool back = false;
            Read(s, "faces_back", back);
            float turn = 0;
            Read(s, "rotation_z", turn);
            seat.facingDeg = back ? 180.0F : turn * 180.0F / std::numbers::pi_v<float>;
            Read(s, "facing_deg", seat.facingDeg);
            Read(s, "dog_facing_deg", seat.dogFacingDeg);
            if (s.contains("dog")) Read(s, "dog", seat.dog.emplace());
            const auto arc = [&](const char* name, std::optional<SeatGun>& out) {
                if (const auto gun = s.find(name); gun != s.end() && gun->is_array() && (gun->size() == 2 || gun->size() == 3) && std::ranges::all_of(*gun, [](const Json& n) { return n.is_number(); })) {
                    out = {(*gun)[0].get<float>(), (*gun)[1].get<float>()};
                    if (gun->size() == 3) out->downDeg = (*gun)[2].get<float>();
                }
            };
            arc("gun", seat.gun);
            arc("rifle", seat.rifle);
            Read(s, "rise", seat.rise);
            const auto& tiller = Group(s, "tiller");
            Seat::Tiller t;
            Read(tiller, "node", t.node);
            Read(tiller, "grip", t.grip);
            Read(tiller, "grip_radius", t.gripRadius);
            Read(tiller, "deg", t.deg);
            if (!t.node.empty()) seat.tiller = std::move(t);
            FitStarfieldSeat(seat);
            out.seats.push_back(std::move(seat));
        }
    }
    // The Moon Jumper's cargo floor is in a closed cabin too low to stand in.
    if (out.editorId == "MoonJumper") {
        out.back = true;
        for (auto& seat : out.seats) seat.openTop = false;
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
    // A malformed part is left out; the vehicle still loads.
    if (const auto vats = v.find("vats"); vats != v.end() && vats->is_array())
        for (const auto& row : *vats) {
            static const std::map<std::string, VatsPart::Kind> kinds{
                {"body", VatsPart::Kind::kBody}, {"wheel", VatsPart::Kind::kWheel}, {"wing", VatsPart::Kind::kWing}, {"rotor", VatsPart::Kind::kRotor}};
            VatsPart part;
            std::string kind;
            if (row.is_object()) {
                Read(row, "node", part.node);
                Read(row, "kind", kind);
                Read(row, "chance", part.chance);
                Read(row, "health", part.health);
                part.explosion = Key(row, "explosion");
                if (const auto with = row.find("with"); with != row.end() && with->is_array())
                    for (const auto& node : *with)
                        if (node.is_string()) part.with.push_back(node.get<std::string>());
            }
            if (const auto k = kinds.find(kind); !part.node.empty() && k != kinds.end()) {
                part.kind = k->second;
                out.vats.push_back(std::move(part));
            }
        }
    if (const auto it = v.find("ballistics"); it != v.end() && it->is_object()) {
        auto& armor = out.ballistics.emplace();
        Read(*it, "model", armor.model);
        for (const auto& [mesh, row] : Group(*it, "plates").items()) {
            Ballistics::Plate plate{mesh};
            if (row.is_object()) {
                Read(row, "mm", plate.mm);
                Read(row, "strength", plate.strength);
                Read(row, "node", plate.node);
            }
            if (plate.mm > 0 && plate.strength > 0) armor.plates.push_back(std::move(plate));
            else armor.malformed.push_back(mesh);
        }
    }
    ParseWeapons(v, out);
    ParseGunners(v, out);
    ParseExtras(v, out);
    if (out.rider.floor)
        for (auto& seat : out.seats)
            if (!seat.floor && !seat.stand && !seat.feet) seat.floor = out.rider.floor;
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
            Read(*t, "fold_deg", trailer.foldDeg);
            if (const auto seats = t->find("passengers"); seats != t->end() && seats->is_array())
                for (const auto& s : *seats) {
                    if (!s.is_object() || !s.contains("at")) continue;
                    auto& seat = trailer.seats.emplace_back();
                    Read(s, "at", seat.at);
                    Read(s, "stand", seat.stand);
                }
            if (const auto& carry = Group(*t, "carry"); carry.contains("front")) {
                Read(carry, "front", trailer.carry.emplace().front);
                Read(carry, "width", trailer.carry->width);
                Read(carry, "length", trailer.carry->length);
                if (const auto& ramp = Group(carry, "ramp"); ramp.contains("hinge")) {
                    Trailer::Carry::Ramp r;
                    Read(ramp, "node", r.pivot.node);
                    Read(ramp, "hinge", r.pivot.hinge);
                    Read(ramp, "length", r.length);
                    Read(ramp, "half_width", r.halfWidth);
                    if (!r.pivot.node.empty() && r.pivot.hinge.y < 0 && r.length > 0 && r.halfWidth > 0 &&
                        trailer.carry->width > 0 && trailer.carry->length > 0)
                        trailer.carry->ramp = std::move(r);
                }
            }
            Read(*t, "own_wheels", trailer.ownWheels);
            for (auto& gun : trailer.vehicle.gunners) {
                gun.onTrailer = true;
                out.gunners.push_back(std::move(gun));
            }
            trailer.vehicle.gunners.clear();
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
            if (form && config) {
                config->key = *form;
                config->source = value.dump();
                out.vehicles[*form] = std::move(*config);
            } else ++out.skipped;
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
    if (const auto reticles = document.find("reticles"); reticles != document.end() && reticles->is_object())
        for (const auto& [style, picture] : reticles->items()) {
            if (picture.is_string() && !picture.get<std::string>().empty()) out.reticles[style] = picture.get<std::string>();
            else ++out.skipped;
        }
    if (const auto rounds = document.find("penetration"); rounds != document.end() && rounds->is_object())
        for (const auto& [key, value] : rounds->items()) {
            const auto form = ParseKey(key);
            const auto round = detail::ParseRound(value);
            if (form && round) out.rounds[*form] = *round;
            else ++out.skipped;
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
    all.reticles.merge(one.reticles);
    all.rounds.merge(one.rounds);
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
// hardpoint, so a tyre on a kerb would clip into the bodywork. A ray-cast ground wheel gets a bump stop `archRise` over
// the modelled pose (`ArchStop`, a reading below the hardpoint; 0 = none): past it the spring stiffens to
// kArchStopStiffness times its rate over kArchStopRamp, so the corner lifts instead, and the wheel is never drawn higher.
// Cars rest 0-3 cm under their stop: stiffened all at once, it kicked the 2.1.0 Cherry Bomb off the ground on broken
// asphalt (the damper stays the catalog's), where a ramp leaves cracks the catalog's spring and kerbs the full stop.
inline constexpr float kArchStopStiffness = 8.0F, kArchStopRamp = 0.04F;
inline float ArchStop(const Wheel& w) { return std::max(0.0F, w.suspensionLength - w.suspensionSag - w.archRise); }

// The reading Havok's spring gets for a ray's `reading`: from the arch stop to the hardpoint it moves as fast as the ray
// at the stop and kArchStopStiffness times as fast from kArchStopRamp past it, then past the hardpoint
// (BumpStopReading's range) as the ray's.
inline float ArchStopReading(float reading, float stop)
{
    if (reading >= stop) return reading;
    const float past = stop - std::max(reading, 0.0F), ramped = std::min(past, kArchStopRamp);
    const float stiffened = past + (kArchStopStiffness - 1.0F) * (ramped * ramped / (2.0F * kArchStopRamp) + past - ramped);
    return stop - stiffened + std::min(reading, 0.0F);
}

// How far a wheel rides above the pose the model shows, from Havok's reported suspension length: down its whole
// droop (-sag) with nothing under it, up to the hardpoint (length - sag) at most, or its arch stop (`stop`, a ray
// cast's) when it has one. The drawn wheel and the suspension links (UpdateLinks) both ride on it. A ray that hits
// within a radius of the hardpoint reads down to -r; the wheel is still drawn at the hardpoint.
// `raise`: how much longer than the catalog's a ray cast's suspension is (the ride height setting).
inline float WheelLift(const Wheel& w, float reported, bool rayCast, float stop = 0.0F, float raise = 0.0F)
{
    const float below = rayCast ? std::clamp(reported, stop, w.suspensionLength + raise)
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
    kGunSeat,  // the keyboard's; a gamepad holds kTogglePov (kGunSeatHoldSeconds)
    kEngine,
    kShell,  // the keyboard's: a gun's next shell (Weapon::warheads)
    kSightIn,  // the keyboard's: a gun sight's zoom (Weapon::sight), as the wheel while it is up
    kSightOut,
    kTurretLock,  // the keyboard's: holds the guns where they point ([Vehicles] bTurretLock)
};

// Button codes as RE::ButtonEvent::GetBSButtonCode() reports them (keyboard = Windows virtual keys, mouse
// buttons 0-2, gamepad = 0x10000 | XInput mask; LT/RT are FO4's 0x10009/0x1000A).
namespace codes {
inline constexpr std::uint32_t kW = 0x57, kA = 0x41, kS = 0x53, kD = 0x44, kE = 0x45, kQ = 0x51, kF = 0x46, kR = 0x52, kH = 0x48, kV = 0x56, kC = 0x43, kZ = 0x5A, kU = 0x55, kL = 0x4C, kP = 0x50, kG = 0x47;
inline constexpr std::uint32_t kT = 0x54, kEquals = 0xBB, kMinus = 0xBD, kX = 0x58;
inline constexpr std::uint32_t kLShift = 0xA0, kLControl = 0xA2, kSpace = 0x20;
// A reserved virtual key no keyboard sends: the default of a control that starts unbound (the engine switch).
inline constexpr std::uint32_t kUnbound = 0xFF;
inline constexpr std::uint32_t kMouseLeft = 0, kMouseRight = 1, kMouseMiddle = 2;
// BSPCMouseDevice::Poll sends a wheel turn as these buttons.
inline constexpr std::uint32_t kWheelUp = 0x800, kWheelDown = 0x900;
inline constexpr std::uint32_t kDpadUp = 0x10001, kDpadDown = 0x10002, kDpadLeft = 0x10004, kDpadRight = 0x10008;
inline constexpr std::uint32_t kLTrigger = 0x10009, kRTrigger = 0x1000A, kBack = 0x10020, kLStick = 0x10040, kRStick = 0x10080;
inline constexpr std::uint32_t kLShoulder = 0x10100, kRShoulder = 0x10200, kAButton = 0x11000, kBButton = 0x12000, kXButton = 0x14000, kYButton = 0x18000;
}

// E / A enter through the vanilla furniture activation and, held, get out (A as power armor's exit is held Activate).
// Headlights (R / X), horn (H / right-stick click), the lift (Z / MapLiftButton) and unstuck (U / D-pad down) are this
// port's own binds: Starfield's table has none for them. L lands an aircraft, docks it and parks in a workshop bay; on
// the gamepad a tap of A does (ExitTapped). B has nothing: it opens the Pip-Boy, whose handler is MenuControls' and
// sees the button whatever the vehicle does with it.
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
        case kG: return Control::kGunSeat;
        case kT: return Control::kShell;
        case kEquals: return Control::kSightIn;
        case kMinus: return Control::kSightOut;
        case kX: return Control::kTurretLock;
        case kUnbound: return Control::kEngine;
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
// - Planes: RT the throttle (pull back or hold Y to take off), LT the brake and air brake, fire RB, aim with the
//   right-stick click (an aircraft has no horn). Y and LB keep the nose.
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
// A submarine's: the ground's, with X (no submarine has headlights) to dive beside Y to surface, as LB aims.
inline constexpr std::array<PadBind, 6> kDiveTriggerBinds{{
    {codes::kRTrigger, Control::kThrottle, "RT"},
    {codes::kLTrigger, Control::kBrake, "LT"},
    {codes::kRShoulder, Control::kFire, "RB"},
    {codes::kLShoulder, Control::kAimDownSights, "LB"},
    {codes::kYButton, Control::kVerticalBoost, "Y"},
    {codes::kXButton, Control::kDescend, "X"},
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
    if (c.boat && c.boat->dive) return kDiveTriggerBinds;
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

// Over every other gamepad mapping: the D-pad's left and right, held, work the lift of a vehicle that has one.
inline Control MapLiftButton(Device device, std::uint32_t code, Control mapped, const Config& c)
{
    const bool sideways = device == Device::kGamepad && (code == codes::kDpadLeft || code == codes::kDpadRight);
    return sideways && (LiftsByHand(c) || HasRamps(c)) ? Control::kLift : mapped;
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
// FO4 keeps its own HUD up. Nor in Tales from Appalachia's photo mode, which has its panel where the dials are.
inline constexpr std::array<std::string_view, 2> kHudAlsoHiddenBy{"Console", "B21_TFAPhotoMode"};

// The user events that walk the player, which also fly the engine's free camera.
constexpr bool MovementKey(std::string_view event)
{
    return event == "Forward" || event == "Back" || event == "StrafeLeft" || event == "StrafeRight";
}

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

// The ways a vehicle with `boost` pushes: a force of 0 leaves that way out, and its key free.
inline bool BoostsAhead(const Config& c) { return c.boost && c.boostTuning.forwardForce > 0; }
inline bool BoostsUp(const Config& c) { return c.boost && c.boostTuning.verticalForce > 0; }

// The fastest the vehicle goes under its own power (km/h): what the speedometer's scale has to reach.
inline float TopSpeedKmh(const Config& c)
{
    float top = c.plane ? c.flight.topSpeed * 3.6F
              : c.rotor ? c.rotor->flight.boost * 3.6F
              : c.boat  ? c.boat->topSpeedKmh
              : c.hover ? c.hover->topSpeedKmh
                        : c.physics.topSpeedKmh;
    if (BoostsAhead(c)) top = std::max(top, c.boostTuning.forwardMaxSpeed * 3.6F);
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

// A hover car in flight mode: the config it is driven by while it flies, which keeps its `hover` for its water and lamps.
inline bool FlyingCar(const Config& c) { return c.rotor && c.hover; }
inline Config FlightOf(Config c)
{
    c.rotor = Rotorcraft{.flight = *c.hover->flight};
    c.boost = false;
    c.hud.reset();
    return c;
}

inline HudKind HudKindOf(const Config& c)
{
    if (c.hud) return *c.hud;
    if (c.mech) return c.mech->creature ? HudKind::kCreature : HudKind::kWalker;
    if (c.plane || c.rotor || c.airship) return HudKind::kFlight;
    return c.boat ? HudKind::kMarine : HudKind::kDial;
}

// Nuclear Winter's anti-freeze (FuelRules.h) goes in liquid-cooled engines: wheeled cars, trucks and work machines on
// Coolant or Oil. Not bikes (a lean node) or anything pedalled, boats (lake-cooled), aircraft, hover cars, walkers or
// fusion-core vehicles.
inline bool NeedsAntifreeze(const Config& c)
{
    return c.fuel && (c.fuelType == fuel::Type::kCoolant || c.fuelType == fuel::Type::kOil) && c.wheels.size() >= 4 && c.leanNode.empty() &&
           !c.pedalFallback && !c.boat && !c.hover && !c.mech && !c.plane && !c.rotor && !c.airship;
}

// A dead engine leaves the pedal only its brake; a rocket ship's sails need no engine.
inline bool PedalNeedsPower(const Config& c) { return !RocketShip(c); }

// Space / RB (Control::kVerticalBoost) hold the handbrake on a wheeled ground vehicle; a plane's nose and the REV-8's
// vertical boost keep the key, and a boat or a hover car has no wheels to lock.
inline bool HasHandbrakeKey(const Config& c) { return !c.plane && !c.rotor && !c.boat && !c.hover && !BoostsUp(c) && !c.wheels.empty(); }

// A vehicle with the handbrake key holds it on a gamepad with RB, a button of its own (Y takes the right thumb off the
// camera), unless RB is its boost ahead: then Y holds it. Y keeps the aircraft's climb and the REV-8's vertical boost.
inline bool HandbrakeOnRB(const Config& c) { return HasHandbrakeKey(c) && !c.boost; }
inline Control MapHandbrakeButton(Device device, std::uint32_t code, Control mapped)
{
    if (device != Device::kGamepad) return mapped;
    if (code == codes::kRShoulder) return Control::kVerticalBoost;
    return code == codes::kYButton ? Control::kNone : mapped;
}

// A submarine dives on Ctrl / LB, as an aircraft sinks; Space / Y (Control::kVerticalBoost) surfaces it.
inline Control MapDiveButton(Device device, std::uint32_t code, Control mapped)
{
    if (device == Device::kKeyboard && code == codes::kLControl) return Control::kDescend;
    return device == Device::kGamepad && code == codes::kLShoulder ? Control::kDescend : mapped;
}

// The front-wheel hop (HopRules.h, C / left-stick click) is a wheeled ground vehicle's: not a tracked one's, nor one with the REV-8's
// boost, whose vertical boost is its jump.
inline bool Hops(const Config& c) { return HasHandbrakeKey(c) && c.tracks.empty() && c.hopHeight > 0; }
// The triggers layout has no other button than the hop's for the boost, which takes it.
inline bool HopsOn(const Config& c, bool gamepad, PadLayout layout) { return Hops(c) && !(c.boost && gamepad && layout == PadLayout::kTriggers); }

// [Vehicles] devRiderStunts gates the rider stunts: the garage's wheelie upgrade, the air stand, whips and the crash
// that throws the rider off (Rider::airStand, whipDeg, crashG).
inline constexpr bool kRiderStuntsDefault = false;
inline bool riderStunts = kRiderStuntsDefault;
// A two-wheeler given `rider.wheelie_deg` (the garage's wheelie mod) holds the hop key to wheelie instead of hopping.
inline bool Wheelies(const Config& c) { return riderStunts && c.rider.wheelieDeg > 0.0F && !c.leanNode.empty() && Hops(c); }

// The ride height setting ([Vehicles] fRideHeight, centimetres) raises these: a longer suspension, with the springs and the
// wheels' rise as they were, so the body stands that much higher over its wheels. Not a two-wheeler, whose chain and forks
// are drawn on its frame, a tricycle pedalled on its wheel, a tracked vehicle, or one hitched to a trailer.
inline constexpr float kMaxRideHeightCm = 30.0F;
// Metres a second it goes up or down.
inline constexpr float kRideRaiseSpeed = 0.15F;
inline bool Raisable(const Config& c)
{
    return HasHandbrakeKey(c) && c.tracks.empty() && c.chains.empty() && c.leanNode.empty() && !c.swing && !c.trailer && !c.rider.pedals;
}

// The vehicles the triggers layout puts on analog pedals (RT, LT): all but those that hover (rotorcraft, airships).
inline bool TriggerPedals(const Config& c) { return !c.rotor && !c.airship; }

// The guns the player may take from the driver's seat and go back (DoorGun::player). A mech's seat is its head, and stays so.
inline bool HasPlayerGun(const Config& c) { return !c.mech && std::ranges::any_of(c.gunners, &DoorGun::player); }
// The gamepad's POV key held this long switches to the gun and back: no class leaves a button free in either layout.
inline constexpr float kGunSeatHoldSeconds = 0.5F;

// Whether the headlights key lights anything (Liberty Prime only with his spotlights fitted).
inline bool HasHeadlights(const Config& c) { return c.railLights || c.fx.headlight || (c.airship && !c.airship->spotlights.empty()); }

// The keys that work at the wheel and at a gun alike, but for getting out.
inline void AddSharedHints(std::vector<KeyHint>& hints, const Config& c, bool gamepad, PadLayout layout)
{
    const auto key = [gamepad](const char* keyboard, const char* pad) { return gamepad ? pad : keyboard; };
    if (c.survey) hints.push_back({key("F", PadKeyFor(layout, TriggerBinds(c), Control::kSurvey, "LB")), "Survey"});
    if (HasHeadlights(c)) hints.push_back({key("R", "X"), "Headlights"});
    if (c.sounds.contains("horn")) hints.push_back({key("H", "R stick click"), c.editorId == "B21_Veh_Horse" ? "Whinny / rear (standing)" : "Horn"});
    if (c.firstPerson) hints.push_back({key("V", "Back"), "First person / chase"});
    if (HasPlayerGun(c)) hints.push_back({key("G", "Hold Back"), "Driver's seat / gun"});
    if (!gamepad) hints.push_back({"V + wheel", "Camera distance"});
}

// The keys while the player is at a mounted gun (gunner::WorksAtGun).
inline std::vector<KeyHint> GunHints(const Config& c, bool gamepad, PadLayout layout = PadLayout::kStandard)
{
    const auto key = [gamepad](const char* keyboard, const char* pad) { return gamepad ? pad : keyboard; };
    const auto pad = [&](Control control, const char* standard) { return PadKeyFor(layout, TriggerBinds(c), control, standard); };
    std::vector<KeyHint> hints{
        {key("Mouse", "R stick"), "Aim"},
        {key("Right click", pad(Control::kAimDownSights, "LT")), "Zoom"},
        {key("Left click", pad(Control::kFire, "RT")), "Fire"},
    };
    AddSharedHints(hints, c, gamepad, layout);
    hints.push_back({key("Hold E", "Hold A"), "Get out"});
    return hints;
}

// A gun the turret lock holds: one aimed along the sight line (not lobbed, dropped or fired broadside).
inline bool LocksAim(const Config& c)
{
    return !c.mech && std::ranges::any_of(c.weapons, [](const Weapon& w) { return !w.lob && !w.drop && !w.broadside; });
}

// The keys this vehicle answers to (MapButton, plane::MapPlaneButton for a plane), keyboard and mouse or gamepad.
// `holdToLook`: the view is fixed unless the aim is held (CameraMode::kFixedCam in first person).
// `rideGun`: riders may fire their own pistol ([Vehicles] bMountedShooting). `hookSelected`: the weapon switch is on the hook.
// `turretLock`: [Vehicles] bTurretLock.
inline std::vector<KeyHint> DriveHints(const Config& c, bool gamepad, PadLayout layout = PadLayout::kStandard, bool holdToLook = false, bool rideGun = false,
    bool hookSelected = false, bool turretLock = false)
{
    const bool hookUp = !c.hook.node.empty() && (c.weapons.empty() || hookSelected);
    const bool horse = c.editorId == "B21_Veh_Horse";
    const bool pedals = layout == PadLayout::kTriggers && TriggerPedals(c);
    const auto key = [gamepad](const char* keyboard, const char* pad) { return gamepad ? pad : keyboard; };
    const auto binds = TriggerBinds(c);
    const auto pad = [layout, binds](Control control, const char* standard) { return PadKeyFor(layout, binds, control, standard); };
    std::vector<KeyHint> hints;
    if (c.rail) {
        hints = {{key("W", pedals ? "RT" : "L stick up"), "Accelerate"},
            {key("S", pedals ? "LT" : "L stick down"), "Brake, then reverse"},
            {key("Space", pedals ? "Y" : "RB"), "Handbrake"}};
        AddSharedHints(hints, c, gamepad, layout);
        hints.push_back({key("Hold E", "Hold A"), "Get out"});
        return hints;
    }
    if (c.plane)
        hints = {
            {key("W", pedals ? "RT" : "L stick up"), "Throttle"},
            {key("S", pedals ? "LT" : "L stick down"), "Brake / air brake"},
            {key("A / D", "L stick"), gamepad && pedals ? "Steer / bank, pull for nose up" : "Steer / bank"},
            {key("Z / C", "D-pad left / right"), "Rudder"},
            {key("Space", "Y"), "Nose up"},
            {key("Ctrl", "LB"), "Nose down"},
        };
    else if (c.rotor || c.airship)
        hints = {
            {key("W", "L stick up"), c.boat ? "Sail / fly ahead" : "Fly ahead"},
            {key("S", "L stick down"), c.boat ? "Astern / brake" : "Brake / back off"},
            {key("A / D", "L stick"), "Turn"},
            {key("Space", pad(Control::kVerticalBoost, "Y")), c.boat ? "Fire the rockets / climb" : "Climb"},
            {key("Ctrl", pad(Control::kDescend, "LB")), "Descend"},
            {key("L", "A"), c.boat ? "Land on water" : "Land"},
        };
    else if (c.mech)
        hints = {
            {key("W", pedals ? "RT" : "L stick up"), "Walk"},
            {key("S", pedals ? "LT" : "L stick down"), "Step back"},
            {key("A / D", "L stick"), "Turn"},
            {key("Shift", pad(Control::kBoost, "RB")), horse ? "Run, then gallop (hold)" : c.mech->creature ? "Trot, then run (hold)" : "Walk fast"},
            {key("Mouse", "R stick"), c.mech->creature ? "Look" : "Look / turn the torso"},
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
    if (c.hover && c.hover->flight && !c.rotor) hints.push_back({key("L", "A"), "Flight mode"});
    if (c.dock && c.dock->davit) hints.push_back({key("L", "A"), "Launch / dock at the stern"});
    if (c.boat && c.boat->dive) {
        hints.push_back({key("Ctrl", pad(Control::kDescend, "LB")), "Dive"});
        hints.push_back({key("Space", pad(Control::kVerticalBoost, "Y")), "Surface"});
    }
    if (c.airship) {
        hints.push_back({key("U", "D-pad down"), "Emergency stop"});
        hints.push_back({key("P", "D-pad up"), "Plan route"});
    }
    if (c.rotor || (c.airship && c.airship->boost > c.airship->cruise)) hints.push_back({key("Shift", pad(Control::kBoost, "RB")), "Fly fast"});
    if (HasHandbrakeKey(c)) hints.push_back({key("Space", pad(Control::kVerticalBoost, HandbrakeOnRB(c) ? "RB" : "Y")), "Handbrake"});
    if (HopsOn(c, gamepad, layout)) hints.push_back({key("C", "L stick click"), Wheelies(c) ? "Wheelie (hold)" : c.leanNode.empty() ? "Front-wheel hop" : "Hop"});
    if (BoostsAhead(c)) hints.push_back({key("Shift", pad(Control::kBoost, "RB")), "Boost"});
    if (BoostsUp(c)) hints.push_back({key("Space", "Y"), c.mech ? "Jetpack (hold)" : "Vertical boost"});
    if (c.mech) {
        const auto has = [&](bool hurled) { return std::ranges::any_of(c.weapons, [&](const Weapon& w) { return w.hurled == hurled; }); };
        if (has(false)) hints.push_back({key("Left click", pad(Control::kFire, "RT")), "Laser (hold)"});
        if (has(true)) hints.push_back({key("Right click", pad(Control::kAimDownSights, "LT")), "Throw a nuke"});
        if (horse) {
            hints.push_back({key("Space", pad(Control::kVerticalBoost, "Y")), "Jump"});
            hints.push_back({key("Left click", pad(Control::kFire, "RT")), "Rear kick"});
            hints.push_back({key("Shift + Left click", layout == PadLayout::kTriggers ? "L stick click + RB" : "RB + RT"), "Buck"});
        } else if (c.mech->stomp.radius > 0) hints.push_back({key("Space", pad(Control::kVerticalBoost, "Y")), c.mech->creature ? "Headbutt" : BoostsUp(c) ? "Stomp (tap)" : "Stomp"});
        if (!c.mech->voice.empty()) hints.push_back({key("H", "R stick click"), "Speak"});
    } else if (!c.weapons.empty() || (rideGun && RiderPistol(c))) {
        hints.push_back({key("Mouse", "R stick"), "Aim"});
        hints.push_back({key("Right click", pad(Control::kAimDownSights, "LT")), "Zoom"});
        if (!hookUp) hints.push_back({key("Left click", pad(Control::kFire, "RT")), "Fire"});
        if (rideGun && RiderPistol(c)) hints.push_back({key("R", "X"), "Reload while aiming"});
        // The view picks a broadside (BroadsideRules.h); the switch steps through the rest, and the hook last.
        if (std::ranges::count_if(c.weapons, [](const Weapon& w) { return !w.broadside; }) + (c.hook.node.empty() ? 0 : 1) > 1)
            hints.push_back({key("Q", c.plane ? "D-pad up" : pad(Control::kChangeWeapon, "D-pad up / left / right")), "Switch weapon"});
        else if (!c.weapons.empty() && c.weapons.front().lob && c.weapons.front().warheads.size() > 1)
            hints.push_back({key("Q", pad(Control::kChangeWeapon, "D-pad up / left / right")), "Switch warhead"});
        // The keyboard's alone: every gamepad button is taken.
        if (!gamepad && std::ranges::any_of(c.weapons, [](const Weapon& w) { return !w.lob && w.warheads.size() > 1; })) hints.push_back({"T", "Switch shell"});
        if (!gamepad && std::ranges::any_of(c.weapons, [](const Weapon& w) { return w.sight.has_value(); })) hints.push_back({"= / -", "Sight zoom (aiming)"});
        if (!gamepad && turretLock && LocksAim(c)) hints.push_back({"X", "Lock turret"});
    }
    if (!c.saws.nodes.empty()) hints.push_back({key("Left click", pad(Control::kFire, "RT")), "Saw blades (hold)"});
    if (holdToLook) hints.push_back({key("Right click", pad(Control::kAimDownSights, "LT")), "Look around (hold)"});
    if (LiftsByHand(c)) hints.push_back({key("Z", "Hold D-pad left / right"), "Lift (hold to move)"});
    if (HasRamps(c)) hints.push_back({key("Z", "D-pad left / right"), "Ramps"});
    if (hookUp) hints.push_back({key("Left click", pad(Control::kFire, "RT")), c.hook.beam ? "Beam: grab / drop" : "Hook: grab / drop"});
    if (c.vacuum.reach > 0) hints.push_back({key("Left click", pad(Control::kFire, "RT")), "Vacuum on / off"});
    AddSharedHints(hints, c, gamepad, layout);
    // An airship has no unstuck: nothing holds it.
    if (!c.airship) hints.push_back({key("Hold U", "Hold D-pad down"), c.boat ? "Back to open water" : "Reset if stuck"});
    hints.push_back({key("Hold E", "Hold A"), IsCreature(c) ? "Dismount" : "Get out"});
    return hints;
}

// A gamepad key of DriveHints as the panel draws it: `before`, the buttons' glyphs
// (FUSIONUI_PAD_*), `after`. Keyboard keys have none and stay written out, as FO4's hint bars write them.
struct PadKey {
    std::string_view before;
    std::vector<std::uint32_t> buttons;
    std::string_view after;
    bool chord = false;
};

inline std::optional<PadKey> PadKeyOf(std::string_view key)
{
    if (key.starts_with("Hold ")) {
        auto held = PadKeyOf(key.substr(5));
        if (held) held->before = "Hold";
        return held;
    }
    if (const auto split = key.find(" + "); split != key.npos) {
        const auto left = PadKeyOf(key.substr(0, split)), right = PadKeyOf(key.substr(split + 3));
        if (!left || !right) return std::nullopt;
        return PadKey{{}, {left->buttons.front(), right->buttons.front()}, {}, true};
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

// A camera mod may draw first person over the engine's third person, its camera at the driver's head instead of where
// the chase view was put (True First Person does for a player who sat down in first person).
struct ChaseShot {
    Vec3 eye, camera;
};
inline bool HeldAtHead(const ChaseShot& put, Vec3 shown)
{
    // Nearer than this (a wall behind the driver) the two views are too close to tell apart.
    constexpr float kTellable = 200.0F;
    const float reach = (put.camera - put.eye).Length();
    return reach > kTellable && (shown - put.eye).Length() < 0.5F * reach;
}

// What to do about a view held that way. A player who got in with it wants first person, so the engine's takes over.
// Otherwise third person was asked for, and a press of the POV key makes the mod let go, as it does in a chair.
struct HeldView {
    enum class Step { kNone, kFirstPerson, kPressPov };
    // Frames for the mod to act on the last step, and steps taken before it is left alone until the next POV key.
    static constexpr int kFrames = 3, kTries = 3;
    bool askedThird = false;
    int frames = 0, tries = 0;
    void Ask(bool third)
    {
        askedThird = third;
        frames = tries = 0;
    }
    Step Next(bool held, bool hasFirstPerson)
    {
        frames = held ? frames + 1 : 0;
        if (frames < kFrames || tries >= kTries) return Step::kNone;
        frames = 0;
        ++tries;
        return hasFirstPerson && !askedThird ? Step::kFirstPerson : Step::kPressPov;
    }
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

// bSteadyChaseCamera: the height the chase camera pivots at, held through the suspension's and body's bumps. It eases
// to the driver's `eye` height over kSteadyChaseSeconds, so a long slope still brings it along, and never sits more
// than kSteadyChaseBelow under the eye (a hill coming up pushes it up at once, keeping its clearance over the vehicle
// and the ground) nor kSteadyChaseAbove over it (a drop pulls it down). Unset `held` starts at the eye.
inline constexpr float kSteadyChaseSeconds = 3.0F, kSteadyChaseBelow = 10.0F, kSteadyChaseAbove = 60.0F;
inline float SteadyChaseEye(std::optional<float>& held, float eye, float dt)
{
    const float eased = held ? ChaseEased(*held, eye, dt, kSteadyChaseSeconds) : eye;
    return *(held = std::clamp(eased, eye - kSteadyChaseBelow, eye + kSteadyChaseAbove));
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

// An airship's helm is near its bow, so kChaseLookDown left the view under the envelope just past its stern. Its view
// starts looking down past the hull's stern `tail` behind the eye and `clearance` over its `top`, so the whole ship
// is under the line of sight at any distance out past that corner.
inline constexpr float kAirshipChaseClearance = 1000.0F;
inline float ChaseLookDownOver(float tail, float top, float clearance)
{
    return std::max(kChaseLookDown, std::atan2(top + clearance, tail));
}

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

// Hold E / hold A: exits once held long enough, the rover is nearly stopped and one side is clear.
// The exit key counts as held only from a fresh press: the E or A that got the player in is still down as the drive
// begins, and held on it would get them out again.
inline bool ExitDown(bool wasDown, bool down, bool pressed) { return down && (pressed || wasDown); }
// The exit key let go before its hold was through: the gamepad's land key. `wasDown` (ExitDown) is false for the press
// that got the player in.
inline bool ExitTapped(bool wasDown, bool down, float heldSeconds) { return wasDown && !down && heldSeconds < kExitHoldSeconds; }

inline ExitVerdict Exit(float heldSeconds, float speedKmh, bool clear)
{
    if (heldSeconds < kExitHoldSeconds) return ExitVerdict::kHold;
    if (speedKmh > kExitMaxSpeedKmh) return ExitVerdict::kTooFast;
    return clear ? ExitVerdict::kExit : ExitVerdict::kBlocked;
}

// Only a two-wheeler (`lean_node`: the bicycle, the dirt bike, the motorcycles) is got on and off with the sit and
// get-up animations. Anything else seats the player at once (`Activate`) and puts them on the exit spot at once, as a
// flooded exit is: climbing out of a car's seat with the get-up looks wrong, and so does getting in through the hull
// with the sit. So it does through the side of a monowheel.
inline bool StepsOff(const Config& config) { return !config.leanNode.empty() && !config.swing; }

// An owned vehicle's icon on Fusion HUD's compass and FusionMap (Owned.cpp): a map-marker key of FusionFramework's
// icon pack. `fo4_` keys are FO4's traced symbols (the fo76 style swaps in its own); `b21_` ones are our own art.
inline const char* MarkerIcon(const Config& config)
{
    if (config.airship) return "fo4_Prydwen";
    if (config.boat && config.rotor) return "fo4_USSConstitution";
    if (config.boat && config.boat->dive && config.cabin) return "fo4_Submarine";
    if (IsCarrier(config)) return "b21_Carrier";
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
// free under the add (a crash at AE +33AC1E, 2 s after leaving an APC).
inline constexpr bool kAdaptiveHighSpeedLoadingDefault = false, kGradualSceneryRestorationDefault = false;

struct LoadingPressure {
    int queued = 0, critical = 0;
    bool behind = false;
    bool restoring = false;
};

struct FastLoading {
    bool active = false;
    float waiting = 0, recovered = 0;

    void BySpeed(float speedKmh)
    {
        *this = { .active = speedKmh > (active ? 25.0F : 40.0F) };
    }

    void Step(float speedKmh, LoadingPressure pressure, float delta)
    {
        // Restoring the nearest cell can itself queue critical references in this same frame.
        if (pressure.restoring) pressure.queued = pressure.critical = 0;
        const bool urgent = pressure.behind || pressure.critical > 0;
        const bool busy = urgent || pressure.queued > 0;
        if (active) {
            recovered = speedKmh <= 25 || !busy ? recovered + delta : 0;
            if (recovered >= (speedKmh <= 25 ? 0.6F : 1.5F)) *this = {};
            return;
        }
        // A brief queue at a crossing is normal. Give it up to a quarter second or an eighth of a cell of travel.
        waiting = busy && speedKmh > 40 ? waiting + delta : 0;
        active = (urgent && speedKmh > 25) || waiting >= 0.25F || waiting * speedKmh / 3.6F >= kExteriorCellUnits * kGameToHavok / 8;
    }
};

// A vehicle the game left out of the drawn scene (RejoinScene) is added to its cell again after this long with that cell
// attached: a cell that has just attached takes in its own.
inline constexpr float kUnseenSeconds = 0.5F;
inline bool RejoinsScene(float& unseen, bool inScene, bool cellAttached, float delta)
{
    unseen = inScene || !cellAttached ? 0.0F : unseen + delta;
    if (unseen < kUnseenSeconds) return false;
    unseen = 0.0F;
    return true;
}

struct MissingModel {
    unsigned scans = 0;
    bool requested = false;

    bool Retry(bool queued)
    {
        return ++scans >= 3 && !queued && !std::exchange(requested, true);
    }
};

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

// A cell attached under the flag needs grass once. Another burst of speed can interrupt its wait for restoration.
template <class Cell>
struct Scenery {
    struct Pending {
        Cell cell;
        bool grass;
    };
    std::vector<Pending> waiting;

    void Track(const std::vector<Cell>& attached, bool wasFast, bool fast)
    {
        std::erase_if(waiting, [&](const Pending& p) { return std::ranges::find(attached, p.cell) == attached.end(); });
        if (wasFast || fast)
            for (const auto& cell : attached)
                if (std::ranges::find(waiting, cell, &Pending::cell) == waiting.end()) waiting.push_back({cell, wasFast});
    }

    std::optional<Pending> TakeNearest(auto distance)
    {
        if (waiting.empty()) return {};
        const auto nearest = std::ranges::min_element(waiting, {}, [&](const Pending& p) { return distance(p.cell); });
        const auto next = *nearest;
        waiting.erase(nearest);
        return next;
    }

    void Restore(bool gradual, auto distance, auto queue)
    {
        if (gradual) {
            if (const auto next = TakeNearest(distance)) queue(*next);
        } else {
            for (const auto& next : waiting) queue(next);
            waiting.clear();
        }
    }
};

// Points beside the seat the stand-up may use, chassis space (game units): right, left, then behind.
inline std::array<Vec3, 3> ExitProbes(Vec3 seat, float sideDistance)
{
    return {seat + kRight * sideDistance, seat - kRight * sideDistance, seat - kForward * sideDistance};
}

inline constexpr float kExitSide = 150.0F;

// Where the next companion rides with `taken` seats beside the driver's full: that seat of `seats`, or kInBack, or nowhere.
// Frames need a standing spot or an explicitly roomy bench. Robots and super mutants only stand.
inline constexpr std::size_t kInBack = 0;
inline std::optional<std::size_t> RideOf(const Config& config, std::size_t taken, bool fits, const std::function<bool(std::size_t)>& full = {}, bool powerArmor = false)
{
    if (fits && taken + 1 < config.seats.size()) return taken + 1;
    if (!fits)
        for (std::size_t i = 1; i < config.seats.size(); ++i)
            if ((config.seats[i].stand || config.seats[i].openTop || (powerArmor && config.seats[i].allowPowerArmor && !config.seats[i].feet)) && !(full && full(i))) return i;
    return config.back ? std::optional(kInBack) : std::nullopt;
}

// The seat made for a dog (Seat::dog), which one takes before anyone else is seated; the driver's never is.
inline std::optional<std::size_t> DogSeat(const Config& config)
{
    for (std::size_t i = 1; i < config.seats.size(); ++i)
        if (config.seats[i].dog) return i;
    return std::nullopt;
}

// How far the underside of the passengers' sit is over their origin.
inline constexpr float kSitHeight = 28.0F;

// The way a rider of the seat faces, given the chassis'.
inline Basis SeatFacing(const Basis& chassis, float facingDeg) { return Compose(chassis, RotateZ(-facingDeg * std::numbers::pi_v<float> / 180.0F)); }

// The vehicle's footprint, chassis space (game units): its FURN's object bounds.
struct Box {
    Vec3 min, max;
    Vec3 Middle() const { return (min + max) * 0.5F; }
};

// A workshop bay's room for one vehicle (game units, Vehicles.cpp Spots): how wide and long, and under a roof how high
// over its origin, which stands on the floor. The carport's bay lies between its middle and its slanted posts (243), its
// floor 830 long, its roof 206 over the floor; the motor pool's between its middle and a side's barricades (487), from
// its back row to its open front (1486). A garage's between what stands round its walls, from its back wall's to its shut door, under
// its open one; a bike rack's between two hoops.
struct BayRoom {
    float width, length, height = std::numeric_limits<float>::infinity();
};
inline constexpr BayRoom kCarportRoom{240.0F, 830.0F, 202.0F}, kMotorPoolRoom{480.0F, 1480.0F}, kMechRoom{520.0F, 1480.0F};
inline constexpr BayRoom kSingleGarageRoom{300.0F, 890.0F, 236.0F}, kLargeGarageRoom{420.0F, 1140.0F, 306.0F}, kBikeRackRoom{92.0F, 240.0F};
// The brahmin pen's inside, between its fences (tools/make_workshop.py PEN).
inline constexpr BayRoom kPenRoom{600.0F, 480.0F};

// How far off the motor pool's middle a vehicle of `box` stands in its bay: the bay's own middle, or far enough that one as
// wide beside it leaves both clear.
inline float MotorPoolBay(const Box& box) { return std::max(244.0F, (box.max.x - box.min.x) * 0.5F + 1.0F); }

inline bool FitsBay(const Box& box, const BayRoom& room)
{
    return box.max.x - box.min.x <= room.width && box.max.y - box.min.y <= room.length && box.max.z <= room.height;
}

// The workshop items (B21_Vehicles.esp ACTIs).
inline constexpr std::uint32_t kMooringTower = 0xC00, kHelipad = 0xC01, kCarport = 0xC02, kPier = 0xC03, kMotorPool = 0xC04, kLongPier = 0xC09;
inline constexpr std::uint32_t kSingleCarport = 0xEE0, kLandingStrip = 0xEE1, kLargeGarage = 0xEE2, kSingleGarage = 0xEE3, kBikeRack = 0xEE4;
inline constexpr std::uint32_t kLargeHelipad = 0xEF0, kPen = 0xF82;
// A terminal built on its own builds what its bay does, beside itself.
inline constexpr std::uint32_t kCarTerminal = 0xC05, kHeavyTerminal = 0xC06, kAircraftTerminal = 0xC07, kBoatTerminal = 0xC08;
// B21_VehiclesStarfield.esp's; no bay builds what it does.
inline constexpr std::uint32_t kShipTerminal = 0x9F0;
inline std::uint32_t BayOf(std::uint32_t kind)
{
    switch (kind) {
    case kCarTerminal: return kCarport;
    case kHeavyTerminal: return kMotorPool;
    case kAircraftTerminal: return kHelipad;
    case kBoatTerminal: return kPier;
    case kShipTerminal: return 0;
    default: return kind;
    }
}

// Where a vehicle's bounds are centred in each bay of `kind`, in the item's frame.
inline std::vector<Vec3> BayPlaces(std::uint32_t kind)
{
    switch (kind) {
    case kCarport: return {{-121, 0, 20}, {121, 0, 20}};
    case kSingleCarport: return {{0, 0, 20}};
    case kSingleGarage: return {{0, 27, 20}};
    case kLargeGarage: return {{-320, 27, 20}, {320, 27, 20}};
    case kBikeRack: return {{-208, 0, 11}, {-104, 0, 11}, {0, 0, 11}, {104, 0, 11}, {208, 0, 11}};
    case kPen: return {{0, 0, 0}};
    default: return {};
    }
}

// The bays with a roof, which is never ground (OnCarportRoof).
inline bool Roofed(std::uint32_t kind) { return kind == kCarport || kind == kSingleCarport || kind == kSingleGarage || kind == kLargeGarage; }

// Whether a bay of `kind` takes the vehicle `box` bounds: the carports, the garages, the bike rack and the motor pool ground vehicles that fit
// their bays (FitsBay), the carport only those under its roof; the landing strip whatever flies, but the airship.
inline bool Builds(std::uint32_t kind, const Config& config, const Box& box)
{
    if (config.spaceship || kind == kShipTerminal) return config.spaceship && kind == kShipTerminal;
    // Only a brahmin pen takes a creature, and only that.
    if (BayOf(kind) == kPen || (config.mech && config.mech->creature)) return BayOf(kind) == kPen && config.mech && config.mech->creature && FitsBay(box, kPenRoom);
    // A mech is wider than a bay, but at its arms, over the barricades.
    if (config.mech) return BayOf(kind) == kMotorPool && FitsBay(box, kMechRoom);
    // The short pier's berth asks no depth, and a carrier would lie up on the shore there.
    if (kind == kPier && IsCarrier(config)) return false;
    const bool ground = !config.plane && !config.rotor && !config.boat && !config.airship && !config.wheels.empty();
    switch (BayOf(kind)) {
    case kHelipad:
    case kLargeHelipad: return config.rotor && !config.airship && !config.boat;
    case kLandingStrip: return (config.plane || config.rotor) && !config.airship && !config.boat;
    case kPier:
    case kLongPier: return config.boat.has_value();
    case kCarport:
    case kSingleCarport: return ground && FitsBay(box, kCarportRoom);
    // A trailer stands behind its truck, where a garage has its back wall.
    case kSingleGarage: return ground && !config.trailer && FitsBay(box, kSingleGarageRoom);
    case kLargeGarage: return ground && !config.trailer && FitsBay(box, kLargeGarageRoom);
    case kBikeRack: return ground && FitsBay(box, kBikeRackRoom);
    case kMotorPool: return ground && FitsBay(box, kMotorPoolRoom);
    default: return false;
    }
}

// Whether its terminal offers to build one. The motor pool parks what the carport builds, but does not list it.
inline bool Lists(std::uint32_t kind, const Config& config, const Box& box)
{
    return config.buildable && Builds(kind, config, box) && !(BayOf(kind) == kMotorPool && Builds(kCarport, config, box));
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

// Whether a vehicle at `bAt` takes a bay's place for one at `aAt`: their footprints closer than `gap` and their heights
// meeting, so the airship moored over a landing strip, or what is docked on it, leaves the strip's place free.
inline bool TakesPlace(const Box& a, Vec3 aAt, float aHeading, const Box& b, Vec3 bAt, float bHeading, float gap)
{
    return aAt.z + a.min.z < bAt.z + b.max.z && bAt.z + b.min.z < aAt.z + a.max.z && FootprintsOverlap(a, aAt, aHeading, b, bAt, bHeading, gap);
}

// Whether a vehicle is parked at a workshop item, each its Box turned and set as FootprintsOverlap's: its middle over the item, or, of a
// boat, its hull alongside (kAlongside: past the ferry's gap at the long pier, kFerryPierGap).
inline constexpr float kAlongside = 250.0F;
inline bool ParkedOn(const Box& item, Vec3 itemAt, float itemHeading, const Box& box, Vec3 at, float heading, bool boat)
{
    if (boat) return FootprintsOverlap(item, itemAt, itemHeading, box, at, heading, kAlongside);
    const Vec3 middle = RotateZ(itemHeading).Apply(at + RotateZ(-heading).Apply(box.Middle()) - itemAt);
    return middle.x >= item.min.x && middle.x <= item.max.x && middle.y >= item.min.y && middle.y <= item.max.y;
}

// Whether a place for a vehicle is on a carport's or garage's roof: over its bounds, its origin higher than anything in a carport's
// bay reaches. The roof is level and clear, so every search for ground would take it.
inline bool OnCarportRoof(const Box& box, Vec3 at, float heading, const Box& carport, Vec3 carportAt, float carportHeading)
{
    return at.z - carportAt.z > kCarportRoom.height && FootprintsOverlap(box, at, heading, carport, carportAt, carportHeading, 0.0F);
}

// The perks a terminal's build of a vehicle needs, all of them: its class's, Gun Nut 4 with mounted weapons (Gun Nut 2
// for an advanced aircraft's or a bomber's own guns, 4 for door gunners), Nuclear Physicist 1 when it runs on fusion
// cores. Each rank is a perk of its own (Vehicles.cpp).
enum class BuildPerk : std::uint8_t { kBlacksmith1, kBlacksmith2, kBlacksmith3, kScience2, kScience3, kScience4, kGunNut2, kGunNut4, kNuclearPhysicist1, kArmorer1, kArmorer2, kArmorer3, kNuclearPhysicist3, kRoboticsExpert3, kGunNut1, kGunNut3 };

// The base Intelligence a terminal asks for; 0 none.
inline int BuildIntelligence(const Config& c) { return c.mech && !c.mech->creature ? 10 : 0; }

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
    // A submarine and a mech ask its top rank.
    if (c.fuel && c.fuelType == fuel::Type::kCore)
        out.push_back(c.mech || (c.boat && c.boat->dive) ? BuildPerk::kNuclearPhysicist3 : BuildPerk::kNuclearPhysicist1);
    if (c.mech && !c.mech->creature) out.push_back(BuildPerk::kRoboticsExpert3);
    return out;
}

// The Fuel stat's icon (fuel::IconKey); none for a vehicle that burns nothing.
inline std::string FuelIcon(const Config& c)
{
    const char* icon = fuel::IconKey(c.fuelType);
    return c.fuel && icon ? icon : "";
}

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

// All-wheel drive picked on a vehicle that is not all-wheel drive of its own burns this much more fuel (the user, 2026-12-14).
inline constexpr float kAllWheelFuel = 1.1F;

inline float DriveFuel(const Config& c, DriveLayout picked)
{
    return picked == DriveLayout::kAll && DriveChoosable(c) && OwnLayout(c) != DriveLayout::kAll ? kAllWheelFuel : 1.0F;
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
                               : c.fuelType == fuel::Type::kFood    ? i18n::Text("Food")
                                                                    : i18n::Text("Fusion core");
    const auto whole = [](float v) { return static_cast<int>(std::lround(v)); };
    const auto guns = static_cast<int>(c.weapons.size() + c.gunners.size());
    const float fuelUse = c.fuel ? c.fuelRate : 0.0F;
    std::vector<Stat> out;
    out.push_back({i18n::Text("Health"), std::to_string(c.health), static_cast<float>(c.health)});
    out.push_back({i18n::Text("Top speed"), i18n::Format("{} km/h", whole(kmh)), kmh});
    const bool mount = IsCreature(c);
    if (!mount) out.push_back({.label = i18n::Text("Fuel"), .value = fuelName, .icon = FuelIcon(c)});
    // Per half hour at full load: a car's is 1.
    out.push_back({mount ? i18n::Text("Food use") : i18n::Text("Fuel use"), c.fuel ? i18n::Format("{:.1f}", fuelUse) : i18n::Text("None"), fuelUse, false, 1});
    out.push_back({mount ? i18n::Text("Saddlebags") : i18n::Text("Trunk"), c.trunk > 0 ? std::to_string(whole(c.trunk)) : i18n::Text("None"), c.trunk});
    if (!mount || !c.seats.empty()) out.push_back({i18n::Text("Seats"), std::to_string(c.seats.size()), static_cast<float>(c.seats.size())});
    if (!mount || guns) out.push_back({i18n::Text("Guns"), std::to_string(guns), static_cast<float>(guns)});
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

// A ground vehicle that crosses into the next worldspace on the move: it keeps its place and `axes`, raised out of the ground
// if need be, where the ground there is within kOnwardStep of its wheels (`stance`: its origin's height over them) and
// `clear(place)` finds nothing in its box. `ground` as ChooseUnstuck's, the result is the origin's move.
inline constexpr float kOnwardStep = 100.0F;
template <class Ground, class Clear>
std::optional<UnstuckPlace> ChooseOnward(const Box& box, const Basis& axes, float stance, Ground&& ground, Clear&& clear)
{
    const auto hits = FootprintGround(box, ground, {});
    if (!hits) return std::nullopt;
    const float rise = FitGround(*hits).At(0, 0) + stance;
    const UnstuckPlace place{{0, 0, std::max(rise, 0.0F)}, axes};
    return std::abs(rise) <= kOnwardStep && clear(place) ? std::optional(place) : std::nullopt;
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

// Where a Spaceship Terminal may set a ship of `box` down, nearest first. A ship is wider than ResetOffsets reaches, so only the
// terminal itself has to be clear of it, and the search goes out as far as the ground is loaded.
inline constexpr float kShipStep = 300.0F, kShipReach = 9000.0F, kShipGap = 200.0F;
inline std::vector<Vec3> ShipOffsets(const Box& box)
{
    auto offsets = RingOffsets(kShipStep, kShipReach);
    std::erase_if(offsets, [&](Vec3 p) {
        return p.x + box.min.x < kShipGap && p.x + box.max.x > -kShipGap && p.y + box.min.y < kShipGap && p.y + box.max.y > -kShipGap;
    });
    return offsets;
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

// The ground under the footprint picked from no higher than the vehicle's own top, so a roof it fits under is not taken
// for it; none where part of it has none, or all of it is further than a resting vehicle's under the bottom (a vehicle
// sunk whole: FootprintGround's higher picks find what it sank into).
template <class Ground>
std::optional<std::vector<Vec3>> GroundUnderRoof(const Box& box, Ground& ground, float over)
{
    std::vector<Vec3> hits;
    for (const auto s : FootprintSamples(box)) {
        const auto height = ground(s.x, s.y, box.max.z);
        if (!height) return std::nullopt;
        hits.push_back({s.x, s.y, *height});
    }
    if (std::ranges::max(hits, {}, &Vec3::z).z + over < box.min.z - kRestBelow) return std::nullopt;
    return hits;
}

template <class Ground>
std::optional<UnstuckPlace> ChooseRest(const Box& box, Ground&& ground, float over = 0.0F, Vec3 up = kUp)
{
    auto hits = GroundUnderRoof(box, ground, over);
    if (!hits) hits = FootprintGround(box, ground, {});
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
// `dry(spot)` says whether a spot is also clear of any other water (a higher pond's); absent, every spot is.
template <class Ground>
std::optional<Vec3> ChooseDryLand(const Box& box, Ground&& ground, float water, float reach = kDryLandReach, const std::function<bool(Vec3)>& dry = {})
{
    for (const auto offset : DryLandOffsets(reach)) {
        const auto hits = FootprintGround(box, ground, offset, water);
        if (!hits) continue;
        const auto fit = FitGround(*hits);
        if (std::hypot(fit.slopeX, fit.slopeY) > kDryLandMaxSlope || fit.worst > kUnstuckBump) continue;
        const Vec3 spot{offset.x, offset.y, std::ranges::max(*hits, {}, &Vec3::z).z};
        if (!dry || dry(spot)) return spot;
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

// Where a restored wreck's vehicle goes (Repair.cpp RestoreWreck): the hulk's place and heading moved by its frame, so
// the vehicle stands on the wreck's footprint facing its way. Pitch and roll are left to Ground (a hulk tipped on its
// side restores upright).
struct HulkPose {
    Vec3 origin;
    float heading;
};

inline HulkPose PoseOverHulk(Vec3 hulk, float hulkHeading, const HulkFrame& frame, float hulkScale = 1.0F)
{
    const float heading = std::fmod(hulkHeading + frame.yawDeg * kDegToRad + 4.0F * kPi, 2.0F * kPi);
    return {hulk + RotateZ(-hulkHeading).Apply(Vec3{frame.x, frame.y, 0} * hulkScale), heading};
}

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
    if (barrels >= 2) label += (label.empty() ? "" : " - ") + i18n::Format("barrel {}/{}", shots % barrels + 1, barrels);
    return label;
}

// Starfield power weapon: each shot spends 1 / shotsPerCharge; the meter refills over rechargeSeconds once
// the trigger has rested for kRechargeDelay. Every weapon has its own, stepped whether selected or not. `endless` (god
// mode): it stays full, so a magazine (`ammo`) never empties and nothing is reloaded from the inventory.
// A gun whose barrels take turns, one shot each (a tank's twin cannons): every barrel reloads on its own timer, the
// `recharge_seconds` its own, and the magazine holds a round a barrel.
inline bool PerBarrel(const Weapon& w) { return w.shotsPerCharge <= 1.0F && w.muzzles.size() > 1 && !w.lob && !w.drop && !w.broadside; }

struct PowerMeter {
    static constexpr float kRechargeDelay = 0.25F;
    static constexpr float kMagazineDelay = 2.0F;
    float charge = 1.0F;
    float sinceShot = 1.0F;
    float reloadTime = 0;
    // Seconds before the next shot: the `interval` the last one gave.
    float cooldown = 0;
    // PerBarrel: each barrel's load, 0..1 (1 loaded); `charge` is then the share of them loaded. Empty: one meter.
    std::vector<float> barrels;

    // A per-barrel gun's barrels from `charge` (a magazine restored, the first use): the first ones loaded.
    void SyncBarrels(const Weapon& w)
    {
        if (!PerBarrel(w)) return barrels.clear();
        if (barrels.size() == w.muzzles.size()) return;
        const auto n = w.muzzles.size();
        const auto full = static_cast<std::size_t>(std::clamp(std::floor(charge * static_cast<float>(n) + 1e-3F), 0.0F, static_cast<float>(n)));
        barrels.assign(n, 0.0F);
        std::fill_n(barrels.begin(), full, 1.0F);
    }
    // `barrel`: the muzzle it fires from (a per-barrel gun's).
    bool TryFire(const Weapon& w, float interval, bool endless = false, std::size_t barrel = 0)
    {
        SyncBarrels(w);
        if (!barrels.empty()) {
            auto& load = barrels[barrel % barrels.size()];
            if (endless) load = 1.0F;
            if (cooldown > 0 || load < 1.0F) return false;
            if (!endless) load = 0;
            Fired(interval);
            return true;
        }
        const float cost = 1.0F / w.shotsPerCharge;
        if (endless) charge = 1.0F;
        if (cooldown > 0 || charge + 1e-4F < cost) return false;
        if (!endless) charge = std::max(0.0F, charge - cost);
        Fired(interval);
        return true;
    }
    // `rounds`: how many more may load (limited ammo's reserve); a per-barrel gun's barrel waits just short of loaded.
    void Step(float dt, const Weapon& w, int rounds = std::numeric_limits<int>::max())
    {
        SyncBarrels(w);
        sinceShot += dt;
        cooldown = std::max(0.0F, cooldown - dt);
        if (barrels.empty()) {
            if (w.reloadSeconds > 0) {
                // Start empty immediately. A partial belt can still fire while the gunner prepares the next one.
                const bool empty = charge + 1e-4F < 1.0F / w.shotsPerCharge;
                if (rounds <= 0 || charge >= 1.0F) reloadTime = 0;
                else if ((reloadTime += empty ? dt : std::clamp(sinceShot - kMagazineDelay, 0.0F, dt)) >= w.reloadSeconds) {
                    charge = 1.0F;
                    reloadTime = 0;
                }
            } else if (sinceShot >= kRechargeDelay) charge = std::min(1.0F, charge + dt / w.rechargeSeconds);
            return;
        }
        for (auto& load : barrels) {
            if (load >= 1.0F) continue;
            load = std::min(1.0F, load + dt / w.rechargeSeconds);
            if (load >= 1.0F && rounds-- <= 0) load = kWaiting;
        }
        charge = Share();
    }
    // Seconds until `barrel` (a per-barrel gun's next) can fire, else until the next round is in; none while it can.
    std::optional<float> ReloadLeft(const Weapon& w, std::size_t barrel) const
    {
        if (!barrels.empty()) {
            const float load = barrels[barrel % barrels.size()];
            return load >= 1.0F ? std::nullopt : std::optional((1.0F - load) * w.rechargeSeconds);
        }
        const float cost = 1.0F / w.shotsPerCharge;
        if (w.reloadSeconds > 0 && reloadTime > 0) return w.reloadSeconds - reloadTime;
        if (charge + 1e-4F >= cost) return std::nullopt;
        if (w.reloadSeconds > 0) return w.reloadSeconds;
        return (cost - charge) * w.rechargeSeconds + std::max(0.0F, kRechargeDelay - sinceShot);
    }
    // What the HUD's meter shows: the charge, and a per-barrel gun's next barrel's load as the round coming in.
    float Shown(std::size_t barrel) const
    {
        if (barrels.empty()) return charge;
        const float next = barrels[barrel % barrels.size()];
        return charge + (next < 1.0F ? next : 0.0F) / static_cast<float>(barrels.size());
    }

private:
    static constexpr float kWaiting = 0.999F;
    float Share() const
    {
        return static_cast<float>(std::ranges::count_if(barrels, [](float load) { return load >= 1.0F; })) / static_cast<float>(barrels.size());
    }
    void Fired(float interval)
    {
        sinceShot = 0;
        reloadTime = 0;
        cooldown = interval;
        if (!barrels.empty()) charge = Share();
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

// A chassis that keeps shaking (a player report: some vehicles shake and bounce after a while of driving until reset;
// cause unknown): a rate (heave m/s, pitch or roll rad/s) that changes sign, at more than `least` each way, at least
// kShakeFlips times in kShakeSeconds. True once a window when it does, and then not again for kShakeQuietSeconds.
inline constexpr float kShakeSeconds = 2.0F, kShakeQuietSeconds = 15.0F;
inline constexpr int kShakeFlips = 10;
struct ShakeWatch {
    float window = 0, quiet = 0, last = 0;
    int flips = 0;
    bool Step(float rate, float least, float delta)
    {
        quiet = std::max(0.0F, quiet - delta);
        if (std::abs(rate) > least) {
            if (rate * last < 0.0F) ++flips;
            last = rate;
        }
        if ((window += delta) < kShakeSeconds) return false;
        const bool shaking = flips >= kShakeFlips && quiet <= 0.0F;
        window = 0;
        flips = 0;
        if (shaking) quiet = kShakeQuietSeconds;
        return shaking;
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

// `pitch` held within the mount's limits.
inline float TurretPitch(float pitch, const Turret& turret) { return std::clamp(pitch, turret.pitchMinDeg * kDegToRad, turret.pitchMaxDeg * kDegToRad); }

// Turns toward `target` at up to the turret's rates, yaw the short way round, pitch within the mount's limits.
inline GunAim StepAim(GunAim gun, Aim target, const Turret& turret, float dt)
{
    const float pitch = TurretPitch(target.pitch, turret);
    Slew(gun.at.yaw, gun.rate.yaw, target.yaw, turret.yawDegPerS * kDegToRad, dt, true);
    Slew(gun.at.pitch, gun.rate.pitch, pitch, turret.pitchDegPerS * kDegToRad, dt, false);
    return gun;
}

// A point on a turret turned `yaw` (StepAim's: right is positive, as PoseTurret turns it) about its `pivot`, chassis
// space: the seat of a driver it carries.
inline Vec3 OnTurret(Vec3 point, Vec3 pivot, float yaw) { return pivot + RotateZ(-yaw).Apply(point - pivot); }

// The turret view's eye (Turret::viewEye) on a turret at `aim`, chassis space: it turns about the yaw `pivot` and tilts
// about the gun's `tilt` point (both where they are at rest), then goes `back` along the gun's line.
inline Vec3 TurretEye(const Turret& turret, Vec3 pivot, Vec3 tilt, Aim aim)
{
    const Basis aimed = Compose(RotateZ(-aim.yaw), RotateX(aim.pitch));
    return OnTurret(tilt, pivot, aim.yaw) + aimed.Apply(turret.viewEye.value_or(tilt) - tilt) - aimed.c1 * turret.viewBack;
}

// The field of view (degrees) a sight zoomed `zoom` times gives a view of `fovDeg`.
inline float SightFov(float fovDeg, float zoom)
{
    return 2.0F * std::atan(std::tan(fovDeg * kDegToRad / 2.0F) / std::max(1.0F, zoom)) / kDegToRad;
}

// A sight key's step from `zoom`, within the sight's range.
inline float StepZoom(const Weapon::Sight& sight, float zoom, bool in)
{
    return std::clamp(zoom + (in ? sight.zoomStep : -sight.zoomStep), sight.zoomMin, sight.zoomMax);
}

// The reticle drawn in `weapon`'s sight with shell `shell` loaded: the shell's own, else the sight's (empty: a drawn one).
inline std::string_view SightReticle(const Weapon& weapon, std::size_t shell)
{
    if (shell < weapon.warheads.size() && !weapon.warheads[shell].reticle.empty()) return weapon.warheads[shell].reticle;
    return weapon.sight ? std::string_view(weapon.sight->reticle) : std::string_view{};
}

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

// Whether a blade with its hub at `hub` cuts an actor whose feet are at `feet` (world, game units).
// shortcut: one girth and height for every actor, as RamActors; tune if a small one is cut from too far.
inline bool SawCuts(Vec3 hub, float radius, Vec3 feet)
{
    constexpr float kGirth = 25.0F, kReachDown = 20.0F, kHeight = 130.0F;
    const float up = hub.z - feet.z;
    return std::hypot(hub.x - feet.x, hub.y - feet.y) <= radius + kGirth && up >= -kReachDown && up <= kHeight;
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

// The vehicle's health on the HUD, 0..1, over 1 once improved kits over-repaired it. `current` is the reference's ExtraObjectHealth (none, or the engine's -1, until
// it is first damaged).
inline float HealthFraction(std::optional<float> current, std::uint32_t max)
{
    if (!current || *current < 0.0F || max == 0) return 1.0F;
    return std::min(*current / static_cast<float>(max), repair::kOverRepaired);
}

// The health meter's value: "160/200" hit points of `max`, or "80%" with no `max` ([Vehicles] bHealthNumbers off).
inline std::string HealthText(float share, std::uint32_t max)
{
    share = std::max(share, 0.0F);
    if (max == 0) return std::format("{:.0f}%", share * 100.0F);
    return std::format("{}/{}", std::lround(share * static_cast<float>(max)), max);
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
// out. A pothole or kerb at speed can take 15 m/s for a moment (bikes more), so that much is free. A run longer than
// kCrashSeconds is a hard turn or a slide.
inline constexpr float kCrashAccel = 30.0F;       // m/s^2, about 3 g
inline constexpr float kCrashFreeSpeed = 15.0F;   // m/s, 54 km/h
inline constexpr float kBikeCrashFreeSpeed = 17.0F;
inline constexpr float kCrashDamagePerMps = 18.0F;
inline constexpr float kCrashMaxShare = 0.50F;
inline constexpr float kCrashSeconds = 0.3F;

inline float CrashDamage(float change, std::uint32_t health, bool bike = false)
{
    const float excess = change - (bike ? kBikeCrashFreeSpeed : kCrashFreeSpeed);
    return std::min(std::max(0.0F, excess) * kCrashDamagePerMps, kCrashMaxShare * static_cast<float>(health));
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
    // Ends a crash still under way at `now` (the rider thrown off mid-crash: getting out unbuilds the vehicle), its size.
    float Cut(Vec3 now) { return Step(now, now, 0.0F); }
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

// Under way both water loops drop to half (-6 dB) by a fifth of the top speed; at rest it laps at full.
inline float UnderWayWaterGain(float share) { return 1.0F - 0.5F * std::min(share / 0.2F, 1.0F); }

// The share of a water loop left `distance` units off: the fade of its SNDRs' output model (SOMMono05000_verb).
inline float WaterHeard(float distance)
{
    constexpr std::array kLeft{1.0F, 0.5F, 0.2F, 0.05F, 0.0F, 0.0F};
    const float at = std::clamp((distance - 400.0F) / 1150.0F, 0.0F, 4.0F);
    const auto i = static_cast<std::size_t>(at);
    return std::lerp(kLeft[i], kLeft[i + 1], at - static_cast<float>(i));
}

// Closer than its chase view a boat's water is no louder than there: in first person a big boat's, heard from 3,000
// units behind otherwise, drowned everything. At least kWaterNear is left where the chase view is out of earshot.
inline constexpr float kWaterNear = 0.12F;
inline float NearWaterGain(float distance, float chase)
{
    return distance >= chase ? 1.0F : std::min(1.0F, std::max(WaterHeard(chase), kWaterNear) / std::max(WaterHeard(distance), 1e-3F));
}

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
// The same from a sliding part's translation.
inline float SlidePosition(Vec3 at, Vec3 by) { return std::clamp(Dot(at, by) / Dot(by, by), 0.0F, 1.0F); }
}
