#include "pch.h"

#include "Ammo.h"
#include "Armor.h"
#include "UiText.h"
#include "FerryRules.h"
#include "AirshipRules.h"
#include "AmmoRules.h"
#include "BoatRules.h"
#include "BroadsideRules.h"
#include "CameraSettings.h"
#include "CampRules.h"
#include "CoSaveReader.h"
#include "ColumnRules.h"
#include "Drink.h"
#include "DrinkRules.h"
#include "DeckRules.h"
#include "DockRules.h"
#include "Fire.h"
#include "Fuel.h"
#include "FuelRules.h"
#include "GangRules.h"
#include "GameIDs.h"
#include "Garage.h"
#include "GarageDoorRules.h"
#include "GarageRules.h"
#include "Gunfire.h"
#include "GunnerRules.h"
#include "HavokVehicle.h"
#include "HeadRules.h"
#include "HealthBar.h"
#include "HealthBarRules.h"
#include "HookRules.h"
#include "LiftRules.h"
#include "TowRules.h"
#include "HopRules.h"
#include "LinkRules.h"
#include "MountRules.h"
#include "MapLink.h"
#include "MechRules.h"
#include "FollowRules.h"
#include "MissileRules.h"
#include "ReticleRules.h"
#include "Mods.h"
#include "NiBasis.h"
#include "NpcBoatRules.h"
#include "NpcDriveRules.h"
#include "GunnerPlazaRules.h"
#include "NpcFlightRules.h"
#include "TaxiRules.h"
#include "RE/E/ExtraTeleport.h"
#include "Owned.h"
#include "PassengerGunRules.h"
#include "Shelter.h"
#include "PlaneRules.h"
#include "Loot.h"
#include "Repair.h"
#include "RideGun.h"
#include "RideGunRules.h"
#include "RotorRules.h"
#include "RiderPose.h"
#include "RiderRules.h"
#include "RiderSolve.h"
#include "RollRules.h"
#include "Settings.h"
#include "GroundFxRules.h"
#include "SkidRules.h"
#include "TrailerRules.h"
#include "Trajectory.h"
#include "TyreMarks.h"
#include "VacuumRules.h"
#include "VatsBridge.h"
#include "VehicleCloth.h"
#include "VehicleRules.h"
#include "VehicleUi.h"
#include "Vehicles.h"
#include "WakeRules.h"
#include "WreckRules.h"

#include "fusionframework/ActorUpdate.h"
#include "fusionframework/ActorValues.h"
#include "fusionframework/Api.h"
#include "fusionframework/Config.h"
#include "fusionframework/contracts/B21Teams.h"
#include "fusionframework/icons/Collect.h"
#include "fusionframework/contracts/B21Vehicles.h"
#include "fusionframework/contracts/FusionWorld.h"
#include "fusionframework/FileSize.h"
#include "fusionframework/FormLookup.h"
#include "fusionframework/Hooks.h"
#include "fusionframework/Paths.h"
#include "fusionframework/PlayerUpdate.h"
#include "fusionframework/WorldLimits.h"
#include "fusionui/fo4/MenuRefs.h"

#include <RE/B/BSFadeNode.h>
#include <RE/B/BSModelDB.h>
#include <RE/B/BSPrecomputedVisibility.h>
#include <RE/L/LOADED_CELL_DATA.h>
#include <RE/N/NiCloningProcess.h>
#include <RE/N/NiUpdateData.h>

#include <atomic>
#include <filesystem>
#include <format>
#include <memory>
#include <mutex>
#include <optional>
#include <random>
#include <span>
#include <cstring>
#include <unordered_map>
#include <unordered_set>

// Driving runs on the main thread: PlayerCharacter::Update (fusionframework::player) for the per-frame work and
// PlayerControls::PerformInputProcessing (vfunc 0) for the seated controls. The Havok vehicle exists only while
// the player sits in the rover: built on the first seated frame, removed (and the chassis keyframed = parked) on
// exit, save, cell/world change or load.
namespace vehicles {
namespace {
using Preset = RE::hknpMotionPropertiesId::Preset;
using gunfire::Loops;
using gunfire::PlaySoundAt;
using gunfire::StartSound;

// Filled at kGameDataReady, read-only afterwards: converted vehicle FURN base -> its config and resolved forms.
std::unordered_map<const RE::TESForm*, Config> configs;
// The bases whose wreck is a burnt model of its own (catalog `wreck`); the others' wrecks are charred (ScanWrecks).
std::unordered_set<const RE::TESForm*> hulked;
// Filled at kGameDataReady, read-only afterwards: a base whose catalog lists several wrecks -> all but the first, each a
// form with the same destruction data as the base but its own model.
struct WreckVariant { RE::TESForm* form; RE::BGSDestructibleObjectForm* destructible; };
std::unordered_map<const RE::TESForm*, std::vector<WreckVariant>> wreckVariants;
// Filled at kGameDataReady, read-only afterwards: a catalog `interior`'s exit door reference -> its vehicle's base.
std::unordered_map<std::uint32_t, const RE::TESForm*> interiorExits;
// The vehicle the player last went inside (Go inside), kept in the co-save: its exits lead back to it.
std::uint32_t lastInside = 0;
// The stop exit (`interior.stops`) that was enabled when the player went inside: leaving by another one is a trip.
std::uint32_t insideExit = 0;
// Filled at kGameDataReady, read-only afterwards: vanilla wreck base (catalog `hulks`) -> the vehicle it restores into.
std::unordered_map<const RE::TESForm*, RE::TESFurniture*> hulkVehicles;
// The same bases' frames against their vehicles' models (catalog `hulk_frames`); a base without one keeps the vehicle's.
std::unordered_map<const RE::TESForm*, HulkFrame> hulkFrames;
// Placed wrecks (catalog `kept_wrecks`) that stay wrecks, by FormID: a temporary one is not loaded at kGameDataReady.
std::unordered_set<RE::TESFormID> keptWrecks;

struct SoundForms {
    RE::BGSSoundDescriptorForm* start = nullptr;
    RE::BGSSoundDescriptorForm* stop = nullptr;
};

// A catalog weapon whose WEAP loaded.
struct Gun {
    Weapon config;
    RE::TESObjectWEAP* form = nullptr;
    RE::BGSSoundDescriptorForm* fireSound = nullptr;
    // The catalog's `ammo`, loaded; none = unlimited.
    RE::TESAmmo* ammo = nullptr;
    // The catalog's `projectile`, loaded; none = its ammo's.
    RE::BGSProjectile* projectile = nullptr;
    RE::BGSArtObject* stream = nullptr;
    // The catalog's `warheads`' explosions and rounds, loaded; null = none or not loaded.
    std::vector<RE::BGSExplosion*> warheads;
    std::vector<RE::TESObjectWEAP*> rounds;
    // ammo::Slot in the catalog's weapons, which also counts entries whose WEAP did not load.
    std::uint32_t slot = 0;
    // The catalog's `shell`, loaded: with tank shells on, its rounds and its PROJ in place of `ammo` and `projectile`.
    RE::TESAmmo* shell = nullptr;
};

std::string GunName(const Gun& gun)
{
    if (!gun.config.name.empty()) return i18n::Text(gun.config.name);
    const char* name = gun.form->GetFullName();
    return name ? name : "";
}

// With the warhead its missiles carry.
std::string GunLabel(const Gun& gun, std::size_t warhead)
{
    std::string name(GunName(gun));
    return warhead < gun.config.warheads.size() ? name + ": " + i18n::Text(gun.config.warheads[warhead].name) : name;
}

// Where a gun's rounds come from: none when its catalog names no ammo or limited ammo is off (it refills for free).
RE::TESAmmo* AmmoOf(const Gun& gun) { return ammo::Shells() && gun.shell ? gun.shell : gun.ammo; }

RE::TESAmmo* RoundsOf(const Gun& gun) { return ammo::Limited(ammo::Enabled(), gun.config) ? AmmoOf(gun) : nullptr; }

// What a shot of `gun` is: its catalog's projectile, else its ammo's (none: it cannot fire).
RE::BGSProjectile* ProjectileOf(const Gun& gun)
{
    auto& data = gun.form->weaponData;
    if (ammo::Shells() && gun.shell && gun.shell->data.projectile) return gun.shell->data.projectile;
    return gun.projectile ? gun.projectile : RE::TESObjectWEAP::GetProjectile(gun.form, data.ammo, &data);
}

struct Assets {
    std::vector<Gun> guns;
    // One per Config::gunners; one whose WEAP is not loaded has no form.
    std::vector<Gun> doorGuns;
    std::unordered_map<std::string, SoundForms> sounds;
    RE::TESBoundObject* headlight = nullptr;
    RE::TESForm* boost = nullptr;
    RE::TESForm* verticalBoost = nullptr;
    RE::BGSArtObject* exhaust = nullptr;
    std::vector<std::pair<std::string, RE::TESForm*>> dust;
    // What a skidding wheel throws on soft ground when no `dust` row matches it (kSkidDirt).
    RE::TESForm* skidDirt = nullptr;
    std::unordered_map<std::string, RE::TESTopic*> barks;
    // A mech's bones and clips, bound to its catalog entry.
    std::shared_ptr<const mech::Rig> rig;
};
bool passengers = true;
// [Vehicles] bDogCart.
bool dogCart = true;
// [Vehicles] bBikeAnimations.
bool bikeAnimations = true;
// [Vehicles] bAutoGarageDoors.
bool autoGarageDoors = true;
bool traderOnMap = true;
bool Animated(const Config& config) { return bikeAnimations && StepsOff(config); }
bool healthOn = true;
// Read wherever the engine deals damage.
std::atomic<float> durability{1.0F};
std::atomic<bool> invulnerableAirship{false};
// [Vehicles] bTurretLock.
bool turretLockOn = false;
// [Vehicles] bHealthNumbers.
bool healthNumbersOn = true;
std::atomic<bool> resistances{false};
bool rollAssist = true;
skid::Options handling;
bool adaptiveHighSpeedLoading = kAdaptiveHighSpeedLoadingDefault;
bool gradualSceneryRestoration = kGradualSceneryRestorationDefault;
std::string hornAlert = "loud";
// [Vehicles] fRamDamage: scales what running actors over takes from them (0: knocked down only).
float ramDamage = 1.0F;
// [Vehicles] fRiderLooseness: scales every catalog's rider.looseness.
float looseness = 1.0F;
// [Vehicles] bHeadSway: the first-person head sways (HeadRules.h).
bool headSwayOn = true;
// [Vehicles] sCamera (VehicleRules.h CameraMode) and bSmoothCamera (HeadRules.h SteadyView).
CameraMode cameraMode = CameraMode::kFreeLook;
bool smoothCameraOn = true;
// [Vehicles] bSteadyChaseCamera (VehicleRules.h SteadyChaseEye).
bool steadyChaseOn = true;
// [Vehicles] bShowReticle.
bool reticleOn = true;
// [Vehicles] sReticleStyle: none = each weapon's own.
std::optional<reticle::Style> reticleStyle;
// The catalogs' `reticles`: a picture (full path) for each style that has one; empty: drawn.
std::array<std::filesystem::path, reticle::kStyleNames.size()> stylePictures;
// [Vehicles] sControlsPanel.
ui::View::ControlsShown controlsPanel = ui::View::ControlsShown::kAlways;
// [Vehicles] bClassicHud: every vehicle shows the speedometer dial.
bool classicHud = false;
// [Vehicles] bGroundDust, bTankSparks and fGroundEffects (GroundFxRules.h).
bool groundDustOn = true, tankSparksOn = true;
bool searchlightSweep = true;
float groundEffects = 1.0F;
// [Vehicles] sGamepadLayout (VehicleRules.h PadLayout).
PadLayout padLayout = PadLayout::kTriggers;
bindings::Profiles controlProfiles;
// How fast (1/s) the first-person look swings back to the seat's way once fire is let go.
constexpr float kViewReturnRate = 12.0F;
std::unordered_map<std::uint32_t, std::string> materialNames;

// Wheel order is FL, FR, RL, RR (VCCD's), so the tyre loops follow it.
constexpr std::array<const char*, 4> kTireSounds{"tire_front_left", "tire_front_right", "tire_rear_left", "tire_rear_right"};
// By the config they are the forms of: a catalog's, or one with mods fitted (mods::With). Main thread.
std::unordered_map<const Config*, Assets> assets;

constexpr const char* kTurretNode = "B21Veh_TurretAim";
// A cupola under a hull gun's `aims` node that names no `slews` of its own (Muzzle::slews).
constexpr const char* kCupolaNode = "B21Veh_CmdrCupola";
constexpr const char* kDrivePrompt = "Drive";
// A flooded vehicle's (ResetFlooded).
constexpr const char* kResetPrompt = "Reset";
// A wreck's: its trunk, or with none its menu (garage).
constexpr const char* kSearchPrompt = "Search";
constexpr const char* kInspectPrompt = "Inspect";
// Starfield's turret rig: the base piece is skinned to C_Spine (it turns), the head to C_Head under it (it tilts).
constexpr const char* kTurretYawBone = "C_Spine";
constexpr const char* kTurretPitchBone = "C_Head";

using InputFn = void (*)(RE::PlayerControls*, const RE::InputEvent*);
using CameraInputFn = void (*)(RE::BSInputEventReceiver*, const RE::InputEvent*);
using LookInputFn = void (*)(RE::ThirdPersonState*, const RE::NiPoint2&);
bool updateRegistered{};
InputFn originalInput{};
CameraInputFn originalCameraInput{};
LookInputFn originalLookInput{};

struct WheelNode {
    RE::NiPointer<RE::NiAVObject> node;
    RE::NiTransform rest;
    // The node's rest axes in the chassis frame: the converted wheel nodes are not chassis-aligned (the REV-8's
    // have Y up and Z along the travel, and the left ones' X points left).
    Basis axes;
    // It hangs under the steering node, which already turns it.
    bool carried = false;
    // It hangs under a one-wheel axle link of its own, which lifts and steers it.
    bool onLink = false;
    float spinAngle = 0.0F;
};

struct Built {
    std::unique_ptr<havok::VehicleObjects> objects;
    // Holding the bhkWorld keeps its hknpBSWorld alive, so removeAction never runs on a freed world.
    RE::NiPointer<RE::bhkWorld> world;
    RE::hknpBSWorld* np = nullptr;
    RE::NiPointer<RE::bhkNPCollisionObject> collision;
    std::uint32_t body = 0x7FFF'FFFF;
    // The engine no longer draws it at its body (RejoinBody).
    bool adrift = false;
    // Seconds detached or hidden with its cell attached (RejoinScene).
    float unseen = 0.0F;
    // Body translation (Havok) and reference location at build: positions follow the body's displacement, so a
    // shifted Havok origin cancels out.
    Vec3 bodyOrigin;
    Vec3 refOrigin;
    std::vector<WheelNode> wheels;
    // Suspension links: their rest pose, their origin, attach point and wheels' centres in the chassis frame (game
    // units) with the reach between the first two, the direction of that reach in the node's own axes, the rod's slide
    // per unit of extension and the spring's axis in their own spaces.
    struct LinkNode {
        RE::NiPointer<RE::NiAVObject> node, rod, spring, target;
        RE::NiTransform rest, rodRest, springRest;
        Basis axes;
        Vec3 origin, attach, centres[2], along, rodAlong, springAxis;
        float reach = 0, springLength = 0;
        const Link* link;
    };
    std::vector<LinkNode> links;
    // A tracked vehicle's sprockets and wheels, each with its distance right of the centre line (chassis, game units).
    struct TrackNode {
        RE::NiPointer<RE::NiAVObject> node;
        RE::NiTransform rest;
        const TrackPart* part;
        float x;
    };
    std::vector<TrackNode> tracks;
    // Its links, with their rest transforms and the length of their loop at rest.
    struct ChainLinks {
        std::vector<RE::NiPointer<RE::NiAVObject>> links;
        std::vector<RE::NiTransform> rest;
        const Chain* chain;
        float restLength = 0;
    };
    std::vector<ChainLinks> chains;
    // A loader's arms, the carriage kept level under them, and the cylinders (node at the pivot, rod under it) with
    // their pivot, attach point and rod direction in the chassis frame (game units). The hinge is the arms' origin.
    struct Cylinder {
        RE::NiPointer<RE::NiAVObject> node, rod;
        Vec3 pivot, attach, along;
        bool stretch = false;
    };
    RE::NiPointer<RE::NiAVObject> liftArms, liftLevel;
    Vec3 liftHinge;
    std::vector<Cylinder> cylinders;
    struct Slide {
        RE::NiPointer<RE::NiAVObject> node;
        const LiftSlide* part;
    };
    std::vector<Slide> slides;
    // A crane's hook point (Config::hook).
    RE::NiPointer<RE::NiAVObject> hook;
    RE::NiPointer<RE::NiAVObject> cables;
    RE::NiTransform hookRest;
    // The light of a beam, under the NIF root (UpdateBeam).
    RE::NiPointer<RE::NiNode> beam;
    // An aircraft's gear parts at rest (down).
    struct GearNode {
        RE::NiPointer<RE::NiAVObject> node;
        RE::NiTransform rest;
        const GearPart* part;
    };
    std::vector<GearNode> landingGear, flaps, ailerons, elevators, rudders, bayDoors;
    // Its jet flames, a node at each nozzle under the NIF root; a rocket ship's are nodes of its own model.
    std::vector<RE::NiPointer<RE::NiNode>> flames;
    std::vector<RE::NiPointer<RE::NiAVObject>> rocketFlames;
    RE::NiPointer<RE::NiAVObject> smoke;
    float smokeSize = 1;
    std::vector<std::pair<RE::NiPointer<RE::NiAVObject>, RE::NiTransform>> propellers;
    // A drum stays as it stopped; the next drive turns it on from there.
    bool propellersStay = false;
    // A rotorcraft's rotors (with their catalog entry) and nacelles, at rest.
    struct RotorNode {
        RE::NiPointer<RE::NiAVObject> node;
        RE::NiTransform rest;
        const Rotor* rotor;
    };
    std::vector<RotorNode> rotors;
    std::vector<std::pair<RE::NiPointer<RE::NiAVObject>, RE::NiTransform>> nacelles;
    // The wheels' box in the chassis frame (game units from the NIF root): what the rover runs actors over with.
    Vec3 pathLo, pathHi;
    // The node that turns with the steering: its rest transform and its place in the chassis frame (game units).
    RE::NiPointer<RE::NiAVObject> steering;
    RE::NiTransform steeringRest;
    Vec3 steeringCentre;
    // A bicycle's crank and pedals at rest, the crank's place and each pedal's from it (chassis frame, game units).
    RE::NiPointer<RE::NiAVObject> crank, pedals[2];
    RE::NiTransform crankRest, pedalRests[2];
    Vec3 crankCentre, pedalOffsets[2];
    // A rowboat's port and starboard oars at rest and their oarlocks (chassis frame, game units).
    RE::NiPointer<RE::NiAVObject> oars[2];
    RE::NiTransform oarRests[2];
    Vec3 oarlocks[2];
    // A canoe's paddle and where it lies parked.
    RE::NiPointer<RE::NiAVObject> paddle;
    RE::NiTransform paddleRest;
    // A boat's rudder with its tiller (Seat::tiller), and its pivot (chassis frame, game units).
    RE::NiPointer<RE::NiAVObject> tiller;
    RE::NiTransform tillerRest;
    Vec3 tillerPivot;
    // The node a two-wheeler leans by.
    RE::NiPointer<RE::NiAVObject> lean;
    RE::NiTransform leanRest;
    // The rearmost wheel's hub (chassis frame, game units, x 0): what a wheelie pivots the lean node about.
    Vec3 rearHub;
    // A monowheel's frame and drive gear, and its hub (chassis frame, game units).
    RE::NiPointer<RE::NiAVObject> swing, swingGear;
    RE::NiTransform swingRest, swingGearRest;
    Vec3 hub;
    // Havok's gear as the last frame saw it: a change is a shift.
    std::int8_t gear = 0;
    // The strips its skids leave (SkidRules.h Lanes).
    std::vector<skid::Lane> lanes;
};

struct TurretRig {
    // The turret model at its VCTT mount. A model without the rig's bones turns whole (yaw and pitch are the mount).
    RE::NiPointer<RE::NiNode> mount;
    RE::NiPointer<RE::NiAVObject> yaw, pitch, muzzle;
    // Where the yaw node turns, chassis space.
    Vec3 pivot;
};

// hkpBallAndSocketConstraintData, filled by its constructor (ids::BallAndSocketConstruct); the hitch's pivots in each
// body's frame at +48 (the truck's) and +64 (the trailer's).
struct alignas(16) BallJoint {
    std::array<std::byte, 112> data{};
};

// hknpConstraintCinfo.
struct ConstraintCinfo {
    void* data;
    std::uint32_t bodyA, bodyB;
    std::uint8_t flags = 0;
};
static_assert(sizeof(ConstraintCinfo) == 24);

// An airship's motion (AirshipRules.h), its props at rest and their turn, its engine loops, exterior cell and log
// clock: at the helm (Drive) or on a planned route (Voyage).
struct Flight {
    airship::State air;
    // The 3D the props and jets were found in (compared, never used): a reloaded one has nodes of its own.
    const RE::NiAVObject* root = nullptr;
    std::vector<std::pair<RE::NiPointer<RE::NiAVObject>, RE::NiTransform>> props;
    float propAngle = 0;
    std::vector<std::pair<RE::NiPointer<RE::NiAVObject>, RE::NiTransform>> jets;
    float jetDeg = 0;
    std::unordered_map<std::string, RE::BSSoundHandle> loops;
    bool loopsRidden = false;
    std::array<int, 2> grid{};
    float logTimer = 0;
};

// A mech (form id; 0 none) whose own bomb or stomp goes off near it: neither it nor its rider takes damage meanwhile (an
// explosion's damage does not say whose it is by the time it reaches a vehicle). Written each frame by WalkMech.
std::atomic<std::uint32_t> sparedMech{0};

// A mech being driven (WalkMech): its legs and torso, and its 3D's bones.
struct Walking {
    struct Node {
        RE::NiPointer<RE::NiAVObject> node;
        // The rig's bone its parent node is, or -1 for the root's own space.
        int parent = -1;
    };
    mech::Walker walker;
    mech::Jetpack jet;
    mech::Leap leap;
    // It came down from too high (Driving throws the rider).
    bool tumbled = false;
    RE::NiPointer<RE::NiAVObject> root;
    std::vector<Node> nodes;
    std::vector<RE::NiPointer<RE::NiAVObject>> head;
    std::array<int, 2> grid{};
    // The head's own turn past the torso's and its nod, as last posed, and the eyes (model space).
    float yaw = 0, pitch = 0;
    Vec3 eye;
    bool first = false;
    float speedKmh = 0, logTimer = 0;
    // What stopped it going on this frame (mech::Ahead), for a pilot of its own (Follow.inl).
    mech::Stop stop = mech::Stop::kNone;
    // The keys' presses, taken by the next frame, and the bomb in its hand.
    bool stompAsked = false, hurlAsked = false, lowerAsked = false, jumpAsked = false, rearAsked = false, release = false;
    RE::NiPointer<RE::NiNode> bomb;
    // Its bombs in the air, and the seconds its own blasts still spare it and its rider (SpareOwn).
    std::vector<RE::ObjectRefHandle> thrown;
    float spare = 0;
    float callWait = 0;  // mech::Calls
    RE::BSSoundHandle voice;
    std::optional<std::size_t> lastLine;
    // A creature's: its bones at rest (the idle's first frame), the bone `rider.steering` names, each hand on it this frame
    // and its grip's axis (the root's frame), and the seat last frame (world), for what the rider feels.
    std::vector<mech::ModelPose> rest;
    int reinsBone = -1;
    std::array<Vec3, 2> reins, reinGrips;
    std::optional<Vec3> seatWas;
};

// Creatures standing about unridden near the player (StepCreatures), by reference.
struct Loafing {
    Walking w;
    mech::Loafer loafer;
    std::optional<float> health;
    bool afloat = false;
};
std::unordered_map<RE::TESFormID, Loafing> loafing;

// A ferry's wheel: it has no Built, whose steering PoseRider otherwise holds.
struct Helm {
    RE::NiPointer<RE::NiAVObject> steering;
    RE::NiTransform steeringRest;
    Vec3 steeringCentre;
};

struct Drive {
    RE::ObjectRefHandle handle;
    const Config* config = nullptr;
    const Assets* assets = nullptr;
    std::optional<Built> built;
    std::optional<Helm> helm;
    // A truck's trailer (Config::trailer), its own Havok vehicle while hitched: the joint (owned here, as Havok keeps
    // a pointer into it) and its id, its exterior cell and its collision group before.
    RE::ObjectRefHandle trailerHandle;
    std::optional<Built> trailer;
    std::unique_ptr<BallJoint> joint;
    std::uint32_t jointId = 0x7FFF'FFFF;
    std::array<int, 2> trailerGrid{};
    std::uint32_t savedTrailerGroup = 0xFFFF'FFFF;
    bool trailerUnbuildable = false;
    // This drive has checked the truck has its trailer (EnsureTrailer), and logged that the trailer is not loaded yet.
    bool trailerChecked = false, trailerWaitLogged = false;
    // Set when the vehicle can never be built (mesh contract broken); logged once.
    bool unbuildable = false;
    // Player seat in chassis space (game units) and heading relative to the rover.
    Vec3 seat;
    float headingOffset = 0;
    std::optional<float> lastChassisHeading;
    // Where Place last put the player, in the chassis root's frame (the draw checks it), and whether Seat placed them
    // this frame, ahead of the engine's player update.
    Vec3 seatOnRoot;
    bool placed = false;
    std::uint32_t savedGroup = 0xFFFF'FFFF, savedPlayerGroup = 0xFFFF'FFFF;
    DriveKeys keys;
    // The last input came from a gamepad: the controls panel names its buttons.
    bool gamepad = false;
    bool exitDown = false;
    float exitHeld = 0;
    bool exitWarned = false;
    bool boost = false, verticalBoost = false;
    // Game z where it last stood on a wheel (a hover car: rode its cushion, `cushioned`, last frame's Hover): the boost
    // ceiling is measured from it.
    float takeoffZ = 0;
    bool cushioned = false;
    std::array<int, 2> grid{};
    bool armoredDriver = false;
    // Exit in progress: input is the game's again and auto-move stands the player up (NextStandStep).
    bool standing = false;
    float standTime = 0;
    // Out without the get-up animation (flooded, wrecked), and where the player was put on the way out.
    bool standAtOnce = false;
    std::optional<Vec3> exitSpot;
    // Picked at the helm: the pilot steps onto the deck and the ship flies there.
    std::optional<maplink::Destination> routeTo;
    // A mech with no one aboard (Follow.inl): where its pilot aims, in place of the view; the keys carry the rest.
    struct Orders {
        std::optional<Vec3> aim;
    };
    std::optional<Orders> orders;

    std::optional<TurretRig> turret;
    GunAim aim;
    // How far a turret that carries the driver has turned them (turret.carries_driver), radians, right positive.
    float cabYaw = 0;
    // The barrel's line kAimRange out (world): where the reticle is drawn.
    std::optional<Vec3> aimPoint;
    // The bloom (reticle::StepBloom), and where its cone reaches square to the line at the aim point; none: the rest size.
    float bloom = 0;
    std::optional<Vec3> reticleEdge;
    // The gun's line last frame, for how fast the guns turn.
    std::optional<Vec3> lastShot;
    // Its guided missiles in the air (Weapon::guidedTurnDegPerS), steered while it is driven; left behind, they fly on straight.
    std::vector<std::pair<RE::ObjectRefHandle, float>> guided;
    // One per gun (Assets::guns), so firing one leaves the others' charge alone.
    std::vector<PowerMeter> power;
    std::size_t weaponIndex = 0;
    // The weapon switch is on the hook, its last entry (HookUp); weaponIndex stays the gun it left.
    bool hookSelected = false;
    // The selected weapon's (Weapon::warheads).
    std::size_t warhead = 0;
    // The selected gun's sight's zoom (Weapon::sight); 0 = its start, set again on each change of gun.
    float sightZoom = 0;
    // The first-person arms are hidden in the turret view (HideArms).
    bool armsHidden = false;
    // The turret lock (Control::kTurretLock) holds the turret's aim and the hull guns' line, set on their first frame locked.
    bool turretLocked = false;
    std::optional<Aim> lockedHullAim;
    // Which of a gun's muzzles fires next.
    std::size_t nextMuzzle = 0;
    // Where the hull guns that turn point (Muzzle::aims), and how far round their barrels have spun (Muzzle::spins).
    GunAim hullAim;
    float barrelSpin = 0;
    // A recoiling barrel's rest position (its parent's frame) and seconds since it fired, by node name.
    struct Recoil {
        RE::NiPoint3 rest;
        float sinceShot = kRecoilKick + kRecoilReturn;
    };
    std::unordered_map<std::string, Recoil> recoils;
    // Muzzle flashes showing, and the seconds each has left.
    std::vector<std::pair<RE::NiPointer<RE::NiNode>, float>> flashes;
    // The firing gun's (Gun::stream).
    std::vector<RE::ModelReferenceEffect*> streams;
    bool fireDown = false;
    // A broadside (BroadsideRules.h): the side the view bears on and its elevation (radians), the path of that side's
    // ball to where it lands (the arc shown; empty when no side bears), fire asked for it (taken by the next frame), and
    // the ripple under way.
    std::optional<Side> bearing;
    float elevation = 0;
    std::vector<Vec3> arc;
    bool broadsideAsked = false;
    // A lobbed weapon's tubes by muzzle (MissileRules.h): their hatches, the lids' rest turn, and the one opening to fire.
    struct Tube {
        missile::Hatch hatch;
        std::optional<Basis> rest;
    };
    std::vector<Tube> tubes;
    std::optional<std::size_t> launching;
    std::optional<RE::BSSoundHandle> launchSound;
    struct Ripple {
        Side side;
        float since = 0;
        std::size_t fired = 0;
        float elevation = 0;
    };
    std::optional<Ripple> ripple;
    // A looping fire sound while it plays, and the weapon's time between shots.
    std::optional<RE::BSSoundHandle> fireLoop;
    float shotInterval = 0.1F;
    bool aiming = false;
    // The rider's own pistol (rider.gun): where it aims while it is up, from the vehicle's origin in world axes
    // (RiderGun), and the seconds it stays up.
    std::optional<Vec3> gunAim;
    float gunHold = 0;
    bool reloadPistol = false;
    bool slowMotion = false;
    settings::CameraAdjustments camera;
    std::optional<float> savedWorldFov;
    std::optional<float> savedZoom;
    // ThirdPersonState's target and current shoulder offsets before PlaceChase took them over.
    std::optional<std::array<RE::NiPoint3, 2>> savedShoulder;
    // bApplyCameraNodeAnimations:Camera before PlaceChase turned it off.
    std::optional<bool> savedNodeAnimations;
    // ThirdPersonState's free rotation before a rail drive held it on (RailFrame).
    std::optional<bool> savedFreeRotation;
    std::optional<std::array<float, 4>> savedSprings;
    // The first-person field of view, while the driver's arms are drawn with the world's.
    std::optional<float> savedArmsFov;
    bool chase = false;
    // The chase camera held in after something blocked its line, and the frame's time step for it (StateUpdate runs
    // in the camera's update, which is handed none).
    ChaseBlock chaseBlock;
    float frameDelta = 0;
    // bSteadyChaseCamera: the eye height the chase camera pivots at (SteadyChaseEye).
    std::optional<float> steadyEye;
    // The trees and bushes the chase camera lets through (RefreshTrees), gathered round `treesFrom` out to
    // `treesRadius` (unset: none yet).
    std::vector<Tree> trees;
    Vec3 treesFrom;
    float treesRadius = -1;
    PovKey pov;
    // Where StateUpdate last put the chase camera, until ShowAskedView has compared it with what is drawn.
    std::optional<ChaseShot> chaseShot;
    HeldView heldView;
    // A camera mod let go of its first-person view at our press: it is given back before first person.
    bool povPressed = false;
    // The vehicle has no first person and took the player out of it: they get it back on leaving.
    bool forcedThird = false;
    // The driver's third-person body is hidden inside a vehicle with no interior.
    bool driverHidden = false;
    // The driver marker's heading relative to the vehicle.
    float seatHeading = 0;

    BoostMeter boostMeter;
    bool boosting = false, verticalBoosting = false;
    // The hop key was pressed (taken by the next driven frame), and how long until it may hop again.
    bool hopAsked = false;
    float hopCooldown = 0;
    // The hop key held down: a wheelie, where it wheelies (Wheelies).
    bool hopHeld = false;
    // How much higher than its catalog it rides now (metres, RideHeight); kept over a rebuild.
    float rideRaise = 0;
    bool hudMode = false;

    // Collisions: actors struck recently (form id -> seconds before they can be struck again), the last frame's
    // velocity (Havok m/s) and whether the last frame was falling.
    std::unordered_map<std::uint32_t, float> struck;
    // The saws' speed, 0 to 1 of their rpm, and the time to their next cut.
    float sawSpeed = 0, sawCut = 0;
    Vec3 lastVelocity;
    bool haveVelocity = false;
    CrashMeter crash;
    // The unstuck key, the seconds before it works again and the poses it can go back to.
    HoldKey unstuck;
    float unstuckCooldown = 0;
    float crossingSettle = 0;
    // Seconds a submarine has been held aground (boat::Aground); under 0 since its driver was told.
    float aground = 0;
    // Its driver was told that the ground has brought it up (boat::Lifted).
    bool lifted = false;
    // How deep it may go here (boat::DeepestOf), for the log.
    float diveRoom = 0;
    // The chase view's eye is under water; seconds left of the view going round behind (boat::kBehindSeconds).
    bool eyeUnder = false;
    float goBehind = 0;
    Trail trail;
    // The roll-over assist's count of wheels off the ground (RollAssist).
    roll::LiftWatch wheelsOff;
    // How long half or more of its tyres have been inside the ground after the steps, and the warning's (Sinking).
    SinkWatch sinking;
    // Heave, pitch and roll rates that keep reversing (LogShake).
    std::array<ShakeWatch, 3> shakes;
    // The hull's bottom was under water last frame, and the seconds before it can splash again.
    bool wet = false;
    // Seconds to the next creak of a wooden hull afloat (UpdateAudio).
    float creakWait = 0;
    // A submarine's depth (Sail), none out of the water or until the first frame on it.
    std::optional<boat::Depth> dive;
    // A rocket ship floating, and whether what it would come down onto is water (FlyRotor, last frame).
    bool afloat = false, overWater = false;
    // An amphibious vehicle floating (Swim, BoatRules.h Swims): sailed as a boat, its wheels off.
    bool swimming = false;
    float splashCooldown = 0;
    // A boat's seconds before its next bow spray (wake::SprayInterval).
    float sprayCooldown = 0;
    // Where each WakePoints point was last frame (world), none while there is no wake.
    std::vector<Vec3> wakeLast;

    std::unordered_map<std::string, RE::BSSoundHandle> loops;
    // The 3D they play at (compared, never used).
    const RE::NiAVObject* loopsAt = nullptr;
    // Across a border they and `starting` play at the listener (HoldEngine) until UpdateAudio has the new 3D.
    bool loopsHeld = false;
    // The engine_start sound playing and its seconds (EngineStarting); `started` once its loops_after has passed (at once
    // without one) until the engine dies: the engine loops play while it is.
    std::optional<std::pair<RE::BSSoundHandle, float>> starting;
    bool started = false;
    fire::Distress distress;
    // The rpm the engine loops are pitched by (Havok's, gliding at kRevsPerSecond) and the idle-drive cross (EngineCross).
    float revs = 0, cross = 0;
    GearSound gearSound;
    std::vector<RE::ModelReferenceEffect*> boostEffects;
    bool boostShown = false, verticalShown = false;
    std::vector<RE::NiPointer<RE::ModelReferenceEffect>> exhaustEffects;
    float exhaustLoad = 0;
    std::array<float, havok::kMaxWheels> dustTimer{};
    // Placed dust and its seconds left.
    std::vector<std::pair<RE::ObjectRefHandle, float>> dust;
    // Each lane's ground material (read every skid::kDirtSeconds) and the seconds before it throws dirt, or dust
    // (GroundFx).
    struct LaneSkid {
        std::string_view material;
        std::uint32_t body = havok::kInvalidBodyId;
        float lookup = 0, dirt = 0, puff = 0, looseSeconds = 0;
    };
    std::vector<LaneSkid> laneSkids;
    // Seconds the squeal still plays (skid::kSquealSeconds).
    float squealLeft = 0;
    skid::Burnout burnout;
    skid::Drift drift;
    // The water surface over the vehicle this frame (InWater): no marks under it.
    std::optional<float> waterZ;
    // Water picked over the aircraft in flight has been logged this drive (InWater).
    bool skyWaterLogged = false;

    // A companion riding along: their seat (chassis space, game units), whether they are out of sight, and the idle that
    // sits them, if any, with the seconds before it may be played again.
    struct Passenger {
        RE::ObjectRefHandle actor;
        Vec3 seat;
        bool hidden = false;
        std::uint32_t savedGroup = 0xFFFF'FFFF;
        RE::TESIdleForm* idle = nullptr;
        float idleWait = 0;
        std::size_t ride = kInBack;
        // Rides on the trailer (Trailer::dog, or `place` of Trailer::seats): `seat` is in its frame.
        bool cart = false;
        std::size_t place = 0;
        // A person astride behind the driver (Seat::feet): posed, in pose slot `ride`.
        bool pillion = false;
        // Where a person on a plain seat puts their soles (Seat::footrest): posed too.
        std::optional<std::array<Vec3, 2>> footrest;
        std::optional<float> floor;
        // A person at the boat's tiller (Seat::tiller): posed too.
        bool steers = false;
        bool powerBench = false;
        bool Posed() const { return pillion || footrest || floor || steers || powerBench; }
        // Where CarryPassengers last set them (none yet = not set), and the seconds before another line about them.
        std::optional<Vec3> placed;
        float logWait = 0;
        float facingDeg = 0;
        // Their own gun (PassengerGun): who it is for, its aim (the seat's axes), the burst's clock, the seconds it stays
        // up and to the next look round, and whether it is up.
        RE::ObjectRefHandle target;
        GunAim aim;
        float burst = 0, gunHold = 0, lookIn = 0;
        bool gunUp = false;
        // How far up a two-handed gun is (pose::Pose::raised).
        float raised = 0;
        // Of an NPC's crew: their own pose slot (the player's riders have the seats'), whether they have a clear shot, and
        // the seconds to the next ArmRider.
        std::size_t npcSlot = 0;
        bool sees = false;
        float armWait = 0;
        // Of an NPC's crew, on their feet on a deck (Boat::walks).
        std::optional<deckwalk::Walker> deck;
        std::size_t PoseSlot() const { return npcSlot ? npcSlot : ride; }
    };
    std::vector<Passenger> passengers;
    // Before the companions near an aircraft off the ground are taken aboard again.
    float boardIn = 0;

    // A companion at a door gun (Config::gunners, by index), and their gun.
    struct Gunner {
        std::size_t index = 0;
        RE::ObjectRefHandle actor, target;
        std::uint32_t savedGroup = 0xFFFF'FFFF;
        RE::TESIdleForm* idle = nullptr;
        float idleWait = 0, lookIn = 0;
        // Where they stand (chassis space, game units).
        Vec3 spot;
        GunAim aim;
        PowerMeter power;
        float spin = 0;
        // A raider boat's fire in bursts (npcdrive::InBurst).
        float burst = 0;
        std::optional<RE::BSSoundHandle> fireLoop;
        std::vector<RE::ModelReferenceEffect*> streams;
        // Out of sight at an enclosed station or while the player has the gun.
        bool relieved = false;
        RE::NiPointer<RE::NiAVObject> stowedWeapon;
        std::size_t poseSlot = pose::kGunnerSlot + index;
    };
    std::vector<Gunner> gunners;
    // The gun the player is at instead of the wheel (DoorGun::player), the key's press, taken by the next driven frame, and
    // the gamepad's held one.
    std::optional<Gunner> mine;
    bool gunReturnThird = false;
    bool alignGunView = false;
    RE::ObjectRefHandle copilot;
    gunner::Course course;
    // A vertibird's planned route (StepRoute): the companion has the controls, and is landing at the destination; the
    // driver's seat the player gave the companion in the passenger seat.
    bool routed = false, routeLanding = false;
    std::optional<Vec3> driverSeat;
    npcflight::RoutePilot routePilot;
    bool gunAsked = false;
    HoldKey gunKey;
    // What the player's body plays once they have been at a gun: its stance, then the driver's sit. None before that.
    RE::TESIdleForm* idle = nullptr;
    float idleWait = 0;
    BarkGate barks;
    double clock = 0;
    float logTimer = 0;
    // The eased share of full lock, -1..1, its rate, and whether the stick steered last (StepSteer).
    float steer = 0, steerRate = 0;
    bool stickSteers = false;
    // The player's hands under the influence, and the steering they give this frame; none when sober (Steered).
    drink::Hands hands;
    std::optional<float> drunkSteer;
    SeatAcceleration seatAcceleration;
    // The acceleration felt in the seat (m/s^2, chassis axes), the riders' sway on it and a two-wheeler's own lean.
    Vec3 felt;
    Sway sway;
    float bodyLean = 0, bodyLeanRate = 0;
    // A wheelie's pitch (radians, nose up) and its rate (LeanBody).
    float wheelie = 0, wheelieRate = 0;
    // A whip's yaw of the drawn bike (radians) and its rate (LeanBody).
    float whip = 0, whipRate = 0;
    // A monowheel's frame (SwingTarget).
    float swing = 0, swingRate = 0;
    // What a creature's back carries its rider by, from its rest pose, and the part of its turn their body takes: a rider
    // sits a gallop's rocking out in the hips (RideCreature).
    mech::Carry saddle;
    Basis saddleLean;
    // Seconds a rotorcraft has flown this drive: the clock its hover rocks on (rotor::HoverRock).
    float rockClock = 0;
    // The boat's swell (boat::SwellAt).
    boat::Sea sea;
    // A two-wheeler's rider has the left foot on the ground (FootDown).
    bool footDown = false;
    // How far the foot has gone from the peg to the ground, 0..1 (kFootSeconds each way).
    float footShare = 0;
    // How far each foot has gone out for a corner (RiderRules.h CornerLegReach), 0..1, left then right.
    std::array<float, 2> cornerLeg{};
    // Rider stunts (RiderRules.h): seconds with no wheel down, the air stand's share (0..1), the landing's dip in the knees
    // (game units, down negative) and its rate, and the walk back's share (WalksBack, 0..1) and step phase (WalkStep).
    float airTime = 0, airStand = 0, landDip = 0, landDipRate = 0, walkShare = 0, walkPhase = 0;
    // bHeadSway: the first-person head on its own springs, and the view's turn for it (world axes; FirstUpdate).
    Sway headSway;
    Head head;
    Basis headTurn;
    // The chassis' tilt and height as the first-person eye takes them, and how far Place moved the player for it (world axes).
    SteadyView steady;
    Vec3 eyeMove;
    float stoppedFor = 0;
    // Seconds left of the survey pulse.
    float survey = 0;
    // How far the chassis has moved forward (game units) and turned (radians, left positive) since the vehicle was
    // built, which says how far each track has run (`TrackTravel`; doubles, as they only grow).
    double trackForward = 0, trackTurn = 0;
    // Turning on the spot, with the wheels' grip let go.
    bool pivoting = false;
    // The tail lamps lit (ShowBrakeLamps).
    bool brakeLit = false;
    LiftDrive lift;
    // A crane's load on its hook (HookRules.h): its reference and body, how far under the hook point it hangs, and
    // where that was last frame (Havok units); the fire key's press, taken by the next driven frame.
    struct Load {
        RE::ObjectRefHandle ref;
        std::uint32_t body = 0;
        float hang = 0;
        std::optional<Vec3> lastTarget;
    };
    std::optional<Load> load;
    bool hookAsked = false;
    bool lowering = false;
    // An airship's hook, which has no Havok vehicle to keep it, and how far under the helm what it holds hangs (Lift.inl UpdateShipHook).
    RE::NiPointer<RE::NiAVObject> shipHook;
    float hookDrop = 0;
    // How far the beam's light is let down (0..1), and the seconds it still shows for a press that took nothing.
    float beamOut = 0, beamFlash = 0;
    // A sweeper's vacuum (VacuumRules.h): on, the seconds to its next scan, whether it has said the trunk is full, and the
    // items it draws with their bodies.
    bool vacuuming = false, vacuumFull = false;
    float vacuumScan = 0;
    std::vector<std::pair<RE::ObjectRefHandle, std::uint32_t>> drawn;
    // Space / Ctrl held: an aircraft's nose up / down.
    bool climb = false, descend = false, rudderLeft = false, rudderRight = false;
    // An aircraft's engine (0..1), whether its gear is down and how far the gear has gone up (0 down, 1 up). Kept
    // across a rebuild (a save in flight unbuilds the vehicle).
    float throttle = 0;
    // The jet or exhaust flames' throttle (0..1) and the throttle asked for, which they follow at once (kFlameSeconds).
    float flame = 0, flameAsked = 0;
    // What the flames' texture controllers run on (RunFlameControllers), seconds.
    float flameClock = 0;
    bool gearDown = true;
    float gearUp = 0;
    // A rebuilt aircraft reads as grounded until Havok steps its suspension.
    float airStart = 0;
    float edgeTurn = 0;
    float bay = 0, sinceDrop = plane::kBayHoldSeconds;
    // A dock has just let the plane go: it flies from the next driven frame.
    bool launch = false;
    // Where a plane's flaps (0 up, 1 down), ailerons and rudders (-1 left, 1 right) and elevators (-1 nose down, 1 up) are
    // and are asked to be.
    float flaps = 0, flapsAsked = 0, ailerons = 0, rudder = 0, rudderAsked = 0, turnAsked = 0, elevators = 0, pitchAsked = 0;
    float propellerAngle = 0;
    // A boat's screws follow its throttle (-1 astern to 1), eased over plane::kSpoolSeconds.
    float propellerThrottle = 0;
    // A rotorcraft's rotor turn; Shift held (its fast flight: no REV-8 boost); the land key's landing under way.
    float rotorAngle = 0;
    // An airship's flight (its telegraph is `throttle`).
    Flight flight;
    bool boostHeld = false;
    bool landing = false;
    // A hover car's config in flight mode (FlightOf), kept to the drive's end: what was built in flight points into it.
    std::shared_ptr<const Config> flightConfig;
    bool takingOff = false;
    // Near an airship's free dock or a workshop bay's free spot: what the land key does there (DockHint).
    float dockTimer = 0;
    std::string dockPrompt;
    bool climbToDockTold = false;
    // Seconds it has been held, or near an airship (LogHeld).
    float held = 0;
    // An airship's emergency stop under way.
    bool stopping = false;
    std::optional<Walking> walking;
    // A bicycle's crank turn (RiderRules.h CrankTurn).
    float crankAngle = 0;
    // A rowboat's or a canoe's stroke (RiderRules.h Rowing).
    Rowing rowing;
    // A companion's hand on the tiller, -1..1 (Seat::tiller).
    float tiller = 0;
    // A stick's eased tilt, -1..1 (RiderRules.h StickTurn).
    float stickRight = 0, stickForward = 0;
    // The engine runs: its fusion core has charge (always, with fuel off) and the player has not switched it off
    // (engineOff, the Engine key). Without, the engine is dead.
    bool powered = true;
    bool engineOff = false;
    // The driver was told so since last asking it to move (StepEngineOff).
    bool engineOffTold = false;
    float refuelDelay = 1.0F;
    // Seconds the engine has had nothing to do: it stops by itself (fuel::AutoStopped). Still `powered`, as the next
    // control starts it: what turns, burns or is heard asks EngineRuns.
    float still = 0;
    // The HUD's time left: the charge it last saw, when, and the burn eased from it (fuel::EasedRate).
    std::optional<double> fuelSeen;
    std::chrono::steady_clock::time_point fuelSeenAt;
    float fuelRate = 0;
    // Out of fuel and pedalled instead (catalog `pedal_fallback`): the engine stays dead, the rider drives it.
    bool pedalling = false;
    FastLoading loading;
};
std::optional<Drive> drive;
std::optional<Drive> coasting;
// Set as a two-wheeler's mount seats the player (EndMount): the drive begins with the left foot down where the clip left it.
bool steppedOn = false;

// Whether `ref` is the vehicle the player drives: its sounds are theirs (gunfire::StartSound's `ridden`).
bool Driven(const RE::TESObjectREFR& ref)
{
    const auto driven = drive ? drive->handle.get() : nullptr;
    return driven.get() == &ref;
}

// The player's drive, not an NPC's.
bool Ridden(const Drive& d)
{
    return drive && &d == &*drive;
}

// A route an airship flies by itself (Fusion Map's Plan route; AirshipRules.h Pilot), kept in the co-save. Across a
// jump into another worldspace `riding` is the player's place in the ship's frame, held there until `landing` (the
// ship at cruise height over the destination) has the ship's 3D under them.
struct Voyage {
    std::uint32_t ship = 0;
    maplink::Destination to;
    airship::Leg leg = airship::Leg::kClimb;
    Flight flight;
    std::optional<Vec3> riding, landing;
    RE::NiPointer<RE::NiNode> model;
    float arriving = 0, settled = 0, mapTimer = 0;
    bool waitTold = false;
    // Seconds to the jump, while the ship is ready for it and the player aboard.
    std::optional<float> countdown;
    // The companions aboard as it jumped.
    std::vector<std::uint32_t> crew;
    // The signal grenade's smoke it was called by: it hovers over it instead of landing.
    std::uint32_t signal = 0;
    // The mooring tower it returns to (Return to dock): it moors there instead of landing.
    std::uint32_t berth = 0;
    // Seconds flown out of sight since it was last moved (FlyUnseen).
    float unseen = 0;
    bool taxi = false, boarding = false;
    std::uint32_t legWorld = 0, crossing = 0;
    std::optional<taxi::Waypoint> waypoint;
};
std::optional<Voyage> voyage;

bool IsTaxi(const RE::TESObjectREFR& ref) { return voyage && voyage->taxi && voyage->ship == ref.GetFormID(); }
// The signal grenade and ASHP record belong to the full-sized airship only.
std::uint32_t theAirship = 0;
constexpr std::uint32_t kPocketCarrier = 0xFB0;

RE::TESFurniture* PocketBase()
{
    static auto* const base = fusionframework::forms::LookupForm<RE::TESFurniture>(kPocketCarrier, "B21_Vehicles.esp");
    return base;
}

// An airship still under way after its pilot left the helm (Adrift): it keeps its way, or goes on landing or stopping.
// Not kept in saves: a loaded game finds it stopped.
struct Drifter {
    std::uint32_t ship = 0;
    Flight flight;
    bool landing = false, stopping = false;
};
std::optional<Drifter> drifter;

// An airship gliding onto its berth at a mooring tower (Berth), `from` and its `legs` in the berth's frame. Saved as a
// summons: a loaded game glides on from where it was.
struct Berthing {
    std::uint32_t ship = 0, tower = 0;
    Spot from;
    std::vector<airship::BerthLeg> legs;
    float gone = 0;
    std::array<int, 2> grid{};
};
std::optional<Berthing> berthing;
// The mooring tower each airship last moored at, which Return to dock flies it to (co-save BRTH v2).
std::unordered_map<std::uint32_t, std::uint32_t> homeTowers;
const Ferry* FerryConfig(const RE::TESObjectREFR& ref);
void HaltFerry(const RE::TESObjectREFR& ref);
void MoveParked(RE::TESObjectREFR& ref, const Config& config, Vec3 at, Vec3 angles);
std::optional<Vec3> DownSpot(RE::TESObjectREFR& ref, const Drive& d);
void Settle(std::uint32_t formID);
void SupplyRowboat(RE::TESObjectREFR& ship);
void RefreshTrees(Drive& d, Vec3 eye, float reach);
void PlaceAirship(std::array<int, 2>& lastGrid, RE::TESObjectREFR& ref, RE::NiAVObject& root, Vec3 origin, float heading);
bool StartBerth(RE::TESObjectREFR& ship, RE::TESObjectREFR* tower = nullptr);
void Berth(float delta);
bool IsMooringTower(const RE::TESObjectREFR& ref);
const RE::TESObjectREFR* TowerAhead(RE::TESObjectREFR& ship);
RE::TESObjectREFR* DockTower(const RE::TESObjectREFR& ship);
void ReturnToDock(RE::TESObjectREFR& ship);
void FlyUnseen(Voyage& v, RE::TESObjectREFR& ship, float cruise, float delta);
// Workshop bays (Parking in a bay, below).
struct BaySpot {
    RE::TESObjectREFR* bay = nullptr;
    Spot spot;
};
std::optional<BaySpot> NearBay(RE::TESObjectREFR& vehicle, const Config& config);
// Trailers that carry a vehicle (Carrier.inl).
RE::TESObjectREFR* CarrierFor(RE::TESObjectREFR& vehicle);
bool ParkOnTrailer(Drive& d, RE::TESObjectREFR& vehicle);
bool IsTrailered(const RE::TESObjectREFR& vehicle);
void TrackFlatbed(std::uint32_t truck);
bool MoveInventory(RE::TESObjectREFR& from, RE::TESObjectREFR& to);
bool ParkNear(Drive& d, RE::TESObjectREFR& vehicle);

// Seconds a player set on the deck by a loading screen has been held there (HoldOnDeck).
std::optional<float> homeHeld;
// The player was set down somewhere (a door, fast travel) and is not yet known to be on the deck or off it (HoldOnDeck).
bool deckDue = false;

void SetAiming(Drive& d, bool on);
void SetSlowMotion(Drive& d, bool on);
void SetHud(Drive& d, bool on);
void StopEffects(Drive& d, bool keepEngine = false);
void EndEffects(std::vector<RE::ModelReferenceEffect*>& effects);
void RunFlameControllers(RE::NiAVObject& flame, float time);
void ShutHatches(Drive& d);
void FlightSounds(Flight& f, const Config& config, RE::TESObjectREFR& ref, RE::NiAVObject* at, float telegraph, bool on);
void PlayOnce(const Drive& d, const char* name, RE::NiAVObject* at);
bool RailLit(std::uint32_t id);
void Bark(Drive& d, const std::string& event);
bool Rides(const Drive& d, const RE::ObjectRefHandle& handle);
bool OverLoadedGround(const RE::TESObjectCELL& cell, Vec3 at);
RE::ObjectRefHandle Place(RE::TESBoundObject* base, RE::TESObjectREFR& near, Vec3 at, RE::NiPoint3 angles, bool persistent = false);
bool NpcRides(const RE::ObjectRefHandle& handle);
bool NpcAlly(RE::Actor& driver, RE::Actor& actor, bool crew);
bool AllyInFire(RE::Actor& rider, bool crew, Vec3 from, Vec3 to);
void ArmRider(float& wait, RE::Actor& rider, float delta);
bool TeamDrives(RE::Actor& actor);
void BoardGunners(Drive& d, RE::PlayerCharacter& player);
void BoardPassengers(Drive& d, RE::PlayerCharacter& player, bool aloft);
void UnloadCompanions(Drive& d, RE::TESObjectREFR* ref, std::optional<Vec3> beside = std::nullopt);
void Restrict(bool on);
void Notify(const char* text);
void EndVoyage(const std::string& note);
void EndDrift();
void LeaveHelm(Drive& d);
void Seal(bool under, float view = 0);
RE::NiPointer<RE::NiNode> JetFlame(const JetFlames& flames, Vec3 at);
float GravityFactor(RE::hknpBSWorld& world, const havok::Motion& motion);

RE::hknpBodyId BodyId(std::uint32_t value)
{
    RE::hknpBodyId id;
    id.m_value = value;
    return id;
}

float Length(const havok::Vector4& v) { return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z); }

havok::Motion* MotionOf(RE::hknpBSWorld* world, const RE::hknpBody& body)
{
    auto* motions = reinterpret_cast<std::byte*>(world->m_motionManager.m_motions.data());
    return reinterpret_cast<havok::Motion*>(motions + std::size_t(body.m_motionId.m_value) * sizeof(havok::Motion));
}

// The engine hands hknpActions hknpStepInput's delta, a constant 1/60 s (measured under High FPS Physics Fix),
// but steps the world by bhkWorld's step time: its own 1/60 to 1/30 s, or the frame time under that fix (one step
// a frame). The vehicle turns its forces into velocity over the delta it is given, so at 600 fps the suspension,
// engine and tyres would be ten times too strong: applyAction gets the step the world is about to take.
using ApplyAction = std::int32_t (*)(void*, void*, float);
ApplyAction gameApplyAction = nullptr;

float StepTime()
{
    static REL::Relocation<float*> stepTime{ids::PhysicsStepTime};
    return *stepTime.get();
}

// The world advances only by whole steps. The scene graph also predicts the remaining fraction for display.
float FrameStepTime()
{
    static REL::Relocation<std::uint32_t*> steps{ids::PhysicsStepCount};
    return static_cast<float>(*steps.get()) * StepTime();
}

constexpr float kParkSettleSeconds = 0.15F;

bool HasMotion(const RE::hknpBSWorld& world, const RE::hknpBody& body)
{
    return body.m_motionId.m_value < static_cast<std::uint32_t>(world.m_motionManager.m_motions.size());
}

std::int32_t ApplyActionOverWorldStep(void* instance, void* world, float)
{
    const auto& o = *static_cast<const havok::VehicleObjects*>(instance);
    const float step = StepTime();
    if (o.parkedSeconds < kParkSettleSeconds) return gameApplyAction(instance, world, step);
    // A model unload can retire the chassis one physics step before Unbuild. Let Havok handle
    // its invalid body before the idle correction reads the motion.
    auto* np = static_cast<RE::hknpBSWorld*>(world);
    const auto id = o.instance.bodyId;
    if (id >= static_cast<std::uint32_t>(np->m_bodyManager.m_bodies.size())) return gameApplyAction(instance, world, step);
    const auto& body = np->m_bodyManager.m_bodies[id];
    if (body.m_id.m_value != id || !body.m_flags.any(RE::hknpCollisionFlagsEnum::kIsDynamic) || !HasMotion(*np, body))
        return gameApplyAction(instance, world, step);
    // Check for an impact before the suspension adds its impulse, which can itself exceed the idle limit.
    const auto& m = *MotionOf(np, body);
    const bool still = Length(m.angularVelocity) < 0.8F && Length(m.linearVelocity) * 3.6F < 2 * kParkedKmh;
    const auto result = gameApplyAction(instance, world, step);
    if (still && result == 0) {
        // Gravity follows the wheel action. Contact resolution can cancel part of it, so hold the settled height.
        const float support = -np->m_gravity.z * GravityFactor(*np, m) * step;
        const float correction = std::clamp(18.0F * (o.parkedZ - m.centerOfMassAndMassFactor.z), -0.25F, 0.25F);
        np->SetBodyVelocity(BodyId(o.instance.bodyId), RE::hkVector4f{0, 0, support + correction, 0}, RE::hkVector4f{});
    }
    return result;
}

// hknpVehicleInstance's vtable (the RTTI slot and its 16 virtuals) with applyAction, slot 6, replaced.
const void* InstanceVtable(const void* game)
{
    static void* table[17];
    std::copy_n(static_cast<void* const*>(game) - 1, 17, table);
    gameApplyAction = reinterpret_cast<ApplyAction>(std::exchange(table[7], &ApplyActionOverWorldStep));
    return &table[1];
}

// hknpVehicleDefaultSteering::calcSteering (slot 4 on OG and AE; only ever called through the vtable) gives every
// steering wheel the same angle, so each is given its steer ratio of it after (a counter-steering wheel turned back).
using CalcSteering = void (*)(void*, float, const void*, const void*, havok::SteeringOutput*);
CalcSteering gameCalcSteering = nullptr;

void CalcSteeringWithRatios(void* steering, float delta, const void* instance, const void* input, havok::SteeringOutput* out)
{
    gameCalcSteering(steering, delta, instance, input, out);
    havok::RatioSteer(*static_cast<const havok::Steering*>(static_cast<const havok::DefaultSteering*>(steering)), *out);
}

// hknpVehicleDefaultSteering's vtable (the RTTI slot and its 6 virtuals) with calcSteering, slot 4, wrapped.
const void* SteeringVtable(const void* game)
{
    static void* table[7];
    std::copy_n(static_cast<void* const*>(game) - 1, 7, table);
    gameCalcSteering = reinterpret_cast<CalcSteering>(std::exchange(table[5], &CalcSteeringWithRatios));
    return &table[1];
}

// wheelCollideCallback (slot 10: the linear cast's own centerWheelContactPoint, the ray cast's empty base one), run on
// every wheel after its cast's output; a kerb edge's normal is then tilted up to KerbNormal's limit. A cast that
// started inside a body keeps its hit, read at the bump stop (CastStartsInside, CastReading).
using WheelCollideCallback = void (*)(void*, const havok::VehicleInstance*, std::uint8_t, havok::WheelCollideOutput*);
// By hknpVehicleWheelCollide::WheelCollideType.
WheelCollideCallback gameWheelCollideCallbacks[3]{};

void WheelCollideCallbackOverKerbs(void* collide, const havok::VehicleInstance* instance, std::uint8_t wheel, havok::WheelCollideOutput* out)
{
    gameWheelCollideCallbacks[static_cast<havok::LinearCastWheelCollide*>(collide)->type](collide, instance, wheel, out);
    // A wheel shot off finds no ground: the chassis comes down on that corner.
    if (vats::LostWheels(reinterpret_cast<const havok::VehicleObjects*>(instance)->ref) >> wheel & 1) {
        out->contactBodyId = havok::kInvalidBodyId;
        out->contactFriction = 0;
        out->currentSuspensionLength = instance->suspension->wheelParams.data[wheel].length;
        out->suspensionClosingSpeed = 0;
        out->suspensionScalingFactor = 1;
        return;
    }
    if (out->contactBodyId == havok::kInvalidBodyId) return;
    const bool rayCast = static_cast<havok::LinearCastWheelCollide*>(collide)->type == havok::kRayCastWheelCollide;
    const float radius = instance->data->wheelParams.data[wheel].radius;
    const auto& info = instance->wheelsInfo.data[wheel];
    const auto& down = info.suspensionDirectionWs;
    const float raw = rayCast ? RaisedReading(out->currentSuspensionLength, instance->suspension->wheelParams.data[wheel].length, radius)
                              : out->currentSuspensionLength;
    if (rayCast) {
        const float below = raw + radius;
        out->contactPosition = {info.hardPointWs.x + down.x * below, info.hardPointWs.y + down.y * below, info.hardPointWs.z + down.z * below, out->contactPosition.w};
    }
    // The instance is the first member of the plugin's VehicleObjects.
    const auto& vehicle = *reinterpret_cast<const havok::VehicleObjects*>(instance);
    // A bike's offset rays share a tyre. Stiffening just one side on a kerb kicks it into roll.
    // Keep the fender limit for the drawn wheel and let the spring use its full travel.
    const float reading = rayCast && !vehicle.splitTyre[wheel] ? ArchStopReading(raw, vehicle.archStops[wheel]) : raw;
    out->currentSuspensionLength = CastReading(reading, radius, rayCast);
    const Vec3 up{-down.x, -down.y, -down.z};
    const Vec3 hit{out->contactNormal.x, out->contactNormal.y, out->contactNormal.z};
    const float along = Dot(hit, up);
    const auto bumpStop = [&] {
        // A face too steep for Havok has no closing speed to stop pushing at.
        if (!rayCast || reading >= 0.0F || along <= instance->data->normalClippingAngleCos) return;
        const auto& spring = instance->suspension->wheelSpringParams.data[wheel];
        out->currentSuspensionLength = BumpStopReading(reading, out->suspensionClosingSpeed,
            {instance->suspension->wheelParams.data[wheel].length, spring.strength, spring.dampingCompression, spring.dampingRelaxation}, out->suspensionScalingFactor,
            static_cast<std::size_t>(instance->wheelsInfo.size), StepTime());
    };
    if (along >= kKerbNormalMaxCos) return bumpStop();
    const auto pointVelocity = [&](std::uint32_t body) {
        auto* world = static_cast<RE::hknpBSWorld*>(instance->world);
        static REL::Relocation<void (*)(const havok::Motion*, const havok::Vector4&, havok::Vector4&)> get{ids::MotionGetPointVelocity};
        havok::Vector4 v;
        get(MotionOf(world, world->m_bodyManager.m_bodies[body]), out->contactPosition, v);
        return Vec3{v.x, v.y, v.z};
    };
    // Havok disables closing-speed damping on clipped faces.
    const Vec3 relative = along > instance->data->normalClippingAngleCos ? pointVelocity(instance->bodyId) - pointVelocity(out->contactBodyId) : Vec3{};
    out->SetSuspensionNormal(KerbNormal(hit, up), up, relative);
    bumpStop();
}

using CastSingleWheel = void (*)(void*, const havok::WheelInfo*, void*, void*);
CastSingleWheel gameRayCastWheel = nullptr;

void RayCastWheelRaised(void* collide, const havok::WheelInfo* wheel, void* world, void* collector)
{
    havok::WheelInfo raised = *wheel;
    const auto& down = wheel->suspensionDirectionWs;
    raised.hardPointWs = {wheel->hardPointWs.x - down.x * kRayReach, wheel->hardPointWs.y - down.y * kRayReach, wheel->hardPointWs.z - down.z * kRayReach, wheel->hardPointWs.w};
    gameRayCastWheel(collide, &raised, world, collector);
}

// A wheel collide's vtable (the RTTI slot and its `Slots` virtuals: the linear cast's 14, the ray cast's 15) with slot
// 10 wrapped, and the ray cast's castSingleWheel (slot 12).
template <std::size_t Slots>
const void* WheelCollideVtable(std::uintptr_t game, std::uint8_t type)
{
    static void* table[Slots + 1];
    std::copy_n(reinterpret_cast<void* const*>(game) - 1, Slots + 1, table);
    gameWheelCollideCallbacks[type] = reinterpret_cast<WheelCollideCallback>(std::exchange(table[11], &WheelCollideCallbackOverKerbs));
    if (type == havok::kRayCastWheelCollide) gameRayCastWheel = reinterpret_cast<CastSingleWheel>(std::exchange(table[13], &RayCastWheelRaised));
    return &table[1];
}

// One createWheelShape cylinder per catalog wheel size, kept for the game's run: stepping vehicles share them.
const void* WheelShape(havok::LinearCastWheelCollide& collide, float width, float radius)
{
    static std::map<std::pair<float, float>, const void*> shapes;
    auto& shape = shapes[{width, radius}];
    if (!shape) {
        using Create = const void* (*)(havok::LinearCastWheelCollide*, float, float);
        static REL::Relocation<Create> create{ids::LinearCastCreateWheelShape};
        shape = create(&collide, width, radius);
    }
    return shape;
}

const havok::Vtables& Vtables()
{
    static const havok::Vtables vt = [] {
        const auto at = [](const auto& id) { return reinterpret_cast<const void*>(id[0].address()); };
        return havok::Vtables{InstanceVtable(at(RE::VTABLE::hknpVehicleInstance)), at(RE::VTABLE::hknpVehicleData), at(RE::VTABLE::hknpVehicleDefaultAnalogDriverInput),
            at(RE::VTABLE::hknpVehicleDriverInputAnalogStatus), SteeringVtable(at(RE::VTABLE::hknpVehicleDefaultSteering)), at(RE::VTABLE::hknpVehicleDefaultEngine),
            at(RE::VTABLE::hknpVehicleDefaultTransmission), at(RE::VTABLE::hknpVehicleDefaultBrake), at(RE::VTABLE::hknpVehicleDefaultSuspension),
            at(RE::VTABLE::hknpVehicleDefaultAerodynamics), at(RE::VTABLE::hknpVehicleDefaultVelocityDamper),
            WheelCollideVtable<14>(RE::VTABLE::hknpVehicleLinearCastWheelCollide[0].address(), havok::kLinearCastWheelCollide),
            // CommonLib's id (937591) is the RTTI's vtable in both id spaces: OG 0x2E95958, AE 1.11.240 0x26C9248.
            WheelCollideVtable<15>(RE::VTABLE::hknpVehicleRayCastWheelCollide[0].address(), havok::kRayCastWheelCollide)};
    }();
    return vt;
}

bool AddAction(RE::hknpBSWorld* world, void* action)
{
    using Fn = std::int32_t* (*)(RE::hknpActionManager*, std::int32_t*, void*);
    static REL::Relocation<Fn> add{ids::ActionManagerAdd};
    std::int32_t result = 1;
    add(world->GetActionManager(), &result, action);
    return result == 0;
}

void RemoveAction(RE::hknpBSWorld* world, void* action)
{
    using Fn = std::int32_t* (*)(RE::hknpActionManager*, std::int32_t*, void*);
    static REL::Relocation<Fn> remove{ids::ActionManagerRemove};
    std::int32_t result = 1;
    remove(world->GetActionManager(), &result, action);
}

void SetBodyMass(RE::hknpBSWorld* world, std::uint32_t body, float mass)
{
    using Fn = void (*)(RE::hknpBSWorld*, std::uint32_t, float);
    static REL::Relocation<Fn> set{ids::WorldSetBodyMass};
    world->m_worldLock.lock_write();
    set(world, body, mass);
    world->m_worldLock.unlock_write();
}

// CameraCaster::GetCollisionGroup() (9 on OG and AE): the group the third-person camera's casts skip.
constexpr std::uint32_t kCameraGroup = 9;

// A seated rider's character controller and keyframed biped bones sit inside the chassis and throw the dynamic
// body about. Bodies of one collision group ignore each other (bhkCollisionFilter::IsCollisionEnabled), so
// chassis and riders share the camera's: power armor's SetReferenceCollisionGroupToCamera alone only keeps the
// camera off the frame. Returns the rider's old group.
RE::bhkCharacterController* ControllerOf(RE::Actor& actor)
{
    return actor.currentProcess && actor.currentProcess->middleHigh ? actor.currentProcess->middleHigh->charController.get() : nullptr;
}

std::uint32_t SetRiderGroup(RE::Actor& actor, std::uint32_t group)
{
    auto* controller = ControllerOf(actor);
    if (!controller || group == 0xFFFF'FFFF) return 0xFFFF'FFFF;
    const auto old = actor.GetCollisionFilter().filter >> 16;
    using Fn = void (*)(RE::bhkCharacterController*, std::uint32_t);
    static REL::Relocation<Fn> set{ids::CharacterControllerSetCollisionGroup};
    set(controller, group);
    // Getting out ends the seat's hold (HoldRider), or the rider would stand on the air where the seat was.
    controller->fakeSupport = false;
    for (const bool firstPerson : {false, true})
        if (auto* body = actor.Get3D(firstPerson)) RE::bhkWorld::SetCollisionGroup(body, group, true, true);
    return old;
}

// A companion who rode over a border has a new controller, in a group of its own again.
void KeepRiderGroup(RE::Actor& actor, std::uint32_t& saved)
{
    if (ControllerOf(actor) && actor.GetCollisionFilter().filter >> 16 != kCameraGroup) saved = SetRiderGroup(actor, kCameraGroup);
}

// A rider's controller ignores the chassis (one group), so past a ledge its unsupported cast finds nothing: it goes
// in the air and gathers gravity (fInAirFallingCharGravityMult) and fall time, and the physics step
// (bhkCharProxyController::BeforeWholePhysicsUpdate, after the riders are placed) moves it by that velocity, which
// SetPosition keeps: the driver sank under a vehicle going off a cliff. Held where it was put the way the engine
// holds a stuck character (fake support there, bhkCharacterStateInAir::Update), with no velocity of its own: the
// placement already carries the chassis' step. No fall state, so no fall damage on landing either.
void HoldRider(RE::Actor& actor)
{
    auto* controller = ControllerOf(actor);
    if (!controller) return;
    RE::hkVector4f at;
    controller->GetPositionImpl(at, true);
    controller->fakeSupport = true;
    controller->fakeSupportStart = at;
    controller->fallTime = 0;
    controller->fallStartHeight = at.z * kHavokToGame;
    controller->outVelocity = RE::hkVector4f::ZERO;
    controller->SetLinearVelocityImpl(RE::hkVector4f::ZERO);
    // Nexus 1192549: the predicted position GetPredictedPositionImpl caches is cleared only by an on-foot move
    // (bhkCharacterController::Move), not SetPosition, so a seated rider keeps the one from where they got on, and the
    // first frame back on foot the foot IK feedback (PlayerCharacter::UpdateScenegraph) puts them there.
    controller->ClearPreviousStepCachedDataImpl();
    // A requested state ends fake support (bhkCharacterStateOnGround::Update), so only one off the ground asks.
    using State = RE::hknpCharacterState::hknpCharacterStateType;
    if (controller->context.m_currentState != State::kOnGround) controller->wantState = State::kOnGround;
}

// Past 2048 units from the camera out of its sight, and past 4096 in it, the engine moves an NPC over the navmesh, at the
// mesh's height: every frame it put a far rider down on the road under their seat. One who is held stays with their
// controller, as near the camera. Runs on job threads.
using NavmeshMoveFn = std::int32_t (*)(RE::Actor&, const RE::NiPoint3&, const RE::NiPoint3&, RE::SIT_SLEEP_STATE);
NavmeshMoveFn originalNavmeshMove = nullptr;
std::int32_t NavmeshMove(RE::Actor& actor, const RE::NiPoint3& at, const RE::NiPoint3& move, RE::SIT_SLEEP_STATE sits)
{
    constexpr std::int32_t kNotMoved = 1;
    const auto* controller = ControllerOf(actor);
    if (controller && controller->fakeSupport && RE::ACTOR_LIFE_STATE(actor.lifeState) == RE::ACTOR_LIFE_STATE::kRestrained) return kNotMoved;
    return originalNavmeshMove(actor, at, move, sits);
}

void UpdateParentCell(RE::TESObjectREFR* ref)
{
    using Fn = void (*)(RE::TESObjectREFR*);
    static REL::Relocation<Fn> update{ids::UpdateParentCell};
    update(ref);
}

// The cell's node whose models the engine moves with their bodies.
RE::NiNode* MovingNode(const RE::TESObjectCELL& cell)
{
    auto* scene = cell.loadedData ? cell.loadedData->cell3D.get() : nullptr;
    return scene && scene->children.capacity() > 4 && scene->children[4] ? scene->children[4]->IsNode() : nullptr;
}

// The reference goes with its body into each cell. The engine's own cell change hangs the 3D under the new cell's moving
// node; UpdateParentCell, where it comes first, hangs it with the still models, and the drawn vehicle stays at the border.
void FollowCells(RE::TESObjectREFR& ref, std::array<int, 2>& grid, Vec3 origin)
{
    if (const auto* cell = ref.GetParentCell(); !cell || !cell->IsExterior()) return;
    if (const auto next = ExteriorCell(origin); next != std::exchange(grid, next)) UpdateParentCell(&ref);
    // The engine updates a model with a behavior graph from a list of its own. Under the moving node a second job would
    // update it at the same time.
    constexpr std::uint16_t kAnimated = 0x20;
    if (!ref.loadedData || ref.loadedData->flags & kAnimated) return;
    static REL::Relocation<void (*)(RE::TESObjectREFR*, RE::NiNode*, bool)> queue{ids::CellQueueAttachChild};
    const auto* cell = ref.GetParentCell();
    // One kept in the sky cell the engine hangs in the grid cell it is over, each time it moves.
    if (!cell || !cell->IsAttached() || !cell->worldSpace || cell->worldSpace->skyCell == cell) return;
    // Hanging there already, this only takes back the attach to the still models that a cell change has just queued.
    if (auto* moving = MovingNode(*cell)) queue(&ref, moving, true);
}

RE::bhkNPCollisionObject* Chassis(RE::NiAVObject* root)
{
    return root ? netimmerse_cast<RE::bhkNPCollisionObject*>(root->collisionObject.get()) : nullptr;
}

const RE::hknpBody& BodyOf(const Built& b) { return b.np->m_bodyManager.m_bodies[b.body]; }

struct BodyFrame {
    Basis rotation;
    Vec3 translation;
};
BodyFrame FrameOf(const RE::hknpBody& body)
{
    const auto* f = reinterpret_cast<const float*>(&body.m_transform);
    return {{{f[0], f[1], f[2]}, {f[4], f[5], f[6]}, {f[8], f[9], f[10]}}, {f[12], f[13], f[14]}};
}

bool LiveChassis(const Built& b)
{
    const auto* body = b.collision->GetBody();
    return body && body->m_id.m_value == b.body && HasMotion(*b.np, *body);
}

void Freeze(RE::bhkNPCollisionObject* collision, RE::hknpBSWorld* world, std::uint32_t body)
{
    // A 3D the engine replaced (a destruction stage) is noticed a frame late: its old body id may be freed or reused.
    const auto* live = collision->GetBody();
    if (!live || live->m_id.m_value != body || (world && !HasMotion(*world, *live))) return;
    if (world && body != 0x7FFF'FFFF) world->SetBodyVelocity(BodyId(body), RE::hkVector4f{}, RE::hkVector4f{});
    collision->SetMotionType(Preset::kKeyframed);
}

// A body just loaded or given another motion can have garbage for a velocity (a spin of 1e35), which the next physics step
// turns into a vehicle that is nowhere.
void Hold(RE::hknpBSWorld* world, RE::bhkNPCollisionObject& collision)
{
    if (const auto* body = collision.GetBody(); world && body && HasMotion(*world, *body)) world->SetBodyVelocity(body->m_id, RE::hkVector4f{}, RE::hkVector4f{});
}

// Puts a built chassis' NIF root at `origin` (game units) turned to `rotation`, stopped dead.
void SetBodyPose(Built& b, const Basis& rotation, Vec3 origin)
{
    // hknpBody::m_transform is an hkTransformf: the rotation's three columns, then the translation (hkVector4f each).
    alignas(16) std::array<float, 16> transform;
    std::memcpy(transform.data(), &BodyOf(b).m_transform, sizeof(transform));
    const Vec3 translation = b.bodyOrigin + (origin - b.refOrigin) * kGameToHavok;
    const std::array<Vec3, 4> columns{rotation.c0, rotation.c1, rotation.c2, translation};
    for (std::size_t i = 0; i < columns.size(); ++i) {
        transform[i * 4] = columns[i].x;
        transform[i * 4 + 1] = columns[i].y;
        transform[i * 4 + 2] = columns[i].z;
    }
    b.np->SetBodyVelocity(BodyId(b.body), RE::hkVector4f{}, RE::hkVector4f{});
    b.collision->SetTransform(*reinterpret_cast<RE::hkTransformf*>(transform.data()));
}

// The next build reads its wheel origins from the legs with the gear down.
void RestoreGear(std::span<const Built::GearNode> gear)
{
    for (const auto& g : gear) {
        g.node->local = g.rest;
        g.node->SetAppCulled(g.part->closes);
        RE::NiUpdateData update;
        g.node->Update(update);
    }
}

// Removes a Havok vehicle and parks its chassis, its nodes back at rest.
void UnbuildVehicle(Built& b)
{
    b.np->m_worldLock.lock_write();
    RemoveAction(b.np, &b.objects->instance);
    b.np->m_worldLock.unlock_write();
    Freeze(b.collision.get(), b.np, b.body);
    if (b.lean) b.lean->local = b.leanRest;
    if (b.swing) b.swing->local = b.swingRest;
    if (b.swingGear) b.swingGear->local = b.swingGearRest;
    for (auto& w : b.wheels) {
        w.node->local = w.rest;
        RE::NiUpdateData update;
        w.node->Update(update);
    }
    if (b.steering) {
        b.steering->local = b.steeringRest;
        RE::NiUpdateData update;
        b.steering->Update(update);
    }
    for (auto& l : b.links) {
        l.node->local = l.rest;
        if (l.rod) l.rod->local = l.rodRest;
        if (l.spring) l.spring->local = l.springRest;
        RE::NiUpdateData update;
        l.node->Update(update);
    }
    // The track pieces go back to rest so the next build reads them there; a lift stays where it was left.
    for (auto& t : b.tracks) {
        t.node->local = t.rest;
        RE::NiUpdateData update;
        t.node->Update(update);
    }
    for (auto& c : b.chains)
        for (std::size_t k = 0; k < c.links.size(); ++k) {
            c.links[k]->local = c.rest[k];
            RE::NiUpdateData update;
            c.links[k]->Update(update);
        }
    RestoreGear(b.landingGear);
    for (auto* surfaces : {&b.flaps, &b.ailerons, &b.elevators, &b.rudders, &b.bayDoors})
        for (auto& s : *surfaces) {
            s.node->local = s.rest;
            RE::NiUpdateData update;
            s.node->Update(update);
        }
    for (auto& flame : b.flames)
        if (auto* parent = flame->parent) parent->DetachChild(flame.get());
    if (auto* parent = b.beam ? b.beam->parent : nullptr) parent->DetachChild(b.beam.get());
    if (b.cables) {
        b.cables->local.rotate = ToNi(Basis{});
        b.hook->local = b.hookRest;
        UpdateNode(b.cables.get());
        UpdateNode(b.hook.get());
    }
    for (auto& flame : b.rocketFlames) {
        flame->local.scale = 1.0F;
        flame->SetAppCulled(true);
        RE::NiUpdateData update;
        flame->Update(update);
    }
    if (b.smoke) {
        b.smoke->SetAppCulled(true);
        b.smoke->local.scale = b.smokeSize;
    }
    for (auto& [node, rest] : b.propellers) {
        if (b.propellersStay) break;
        node->local = rest;
        RE::NiUpdateData update;
        node->Update(update);
    }
    for (auto& r : b.rotors) {
        r.node->local = r.rest;
        RE::NiUpdateData update;
        r.node->Update(update);
    }
    for (auto& [node, rest] : b.nacelles) {
        node->local = rest;
        RE::NiUpdateData update;
        node->Update(update);
    }
    if (b.crank) {
        for (std::size_t side = 0; side < 2; ++side) b.pedals[side]->local = b.pedalRests[side];
        b.crank->local = b.crankRest;
        RE::NiUpdateData update;
        b.crank->Update(update);
    }
    for (std::size_t side = 0; side < 2; ++side) {
        if (!b.oars[side]) continue;
        b.oars[side]->local = b.oarRests[side];
        RE::NiUpdateData update;
        b.oars[side]->Update(update);
    }
    if (b.paddle) {
        b.paddle->local = b.paddleRest;
        RE::NiUpdateData update;
        b.paddle->Update(update);
    }
    if (b.tiller) {
        b.tiller->local = b.tillerRest;
        RE::NiUpdateData update;
        b.tiller->Update(update);
    }
}

void Unhitch(Drive& d);
void ReleaseVehicle();
void Remove(RE::ObjectRefHandle handle);
void RejoinBody(Built& b, const Config& config, RE::NiAVObject& root, const Basis& chassis, Vec3 origin);

// Removes the Havok vehicle and parks the chassis; the drive itself (seat, keys) stays.
void StopExhaust(Drive& d)
{
    for (auto& effect : d.exhaustEffects) effect->finished = true;
    d.exhaustEffects.clear();
    d.exhaustLoad = 0;
}

void Unbuild(Drive& d, std::size_t slot = 0)
{
    // The hitch goes first: a joint left on a removed body would hold its id (the engine frees constraints first too).
    Unhitch(d);
    // A load on the hook keeps its last velocity and falls, a vehicle comes down by itself.
    d.load.reset();
    if (drive && &d == &*drive) ReleaseVehicle();
    d.burnout = {};
    d.drift = {};
    d.laneSkids.clear();
    d.hookAsked = false;
    d.lowering = false;
    d.drawn.clear();
    // Getting out, a wreck or a rebuild ends a broadside's ripple and takes its arc down; so does a save (Park), which
    // would keep the arc's reference.
    d.ripple.reset();
    d.broadsideAsked = false;
    d.launching.reset();
    trajectory::Hide();
    StopExhaust(d);
    // A ferry's helmsman is posed with nothing built.
    if (std::exchange(d.helm, std::nullopt)) pose::Clear(slot);
    if (!d.built) return;
    UnbuildVehicle(*d.built);
    // Driven, the reference records the heading only; parked (and saved) it keeps the frozen chassis' pitch and roll,
    // or a load builds it level and one end sinks into a slope.
    if (const auto ref = d.handle.get(); ref && ref->Get3D() && ref->Get3D() == d.built->collision->sceneObject) {
        const Basis axes = FromNi(ref->Get3D()->world.rotate);
        ref->SetAngleOnReference(ToNi(RefAngles(axes)));
        // Its wheels went back to the model's pose: it is let down onto them.
        if (d.rideRaise > 0.0F) {
            ref->SetLocationOnReference(ToNi(ToVec(ref->data.location) - axes.c2 * (d.rideRaise * kHavokToGame)));
            ref->Update3DPosition(true);
        }
    }
    // The parked chassis was stopped dead, which is no crash.
    d.haveVelocity = false;
    d.seatAcceleration = {};
    d.crash = {};
    d.bodyLean = d.bodyLeanRate = d.wheelie = d.wheelieRate = d.whip = d.whipRate = d.swing = d.swingRate = 0;
    d.trackForward = d.trackTurn = 0;
    d.pivoting = false;
    pose::Clear(slot);
    d.built.reset();
}

std::vector<Built::GearNode> HingedNodes(RE::NiAVObject& root, const Config& config, const LandingGear& from, const char* what)
{
    std::vector<Built::GearNode> nodes;
    for (const auto& part : from.parts) {
        if (auto* node = root.GetObjectByName(RE::BSFixedString(part.node)))
            nodes.push_back({RE::NiPointer<RE::NiAVObject>(node), node->local, &part});
        else
            spdlog::warn("vehicles: {} has no {} node {}; it does not move", config.editorId, what, part.node);
    }
    return nodes;
}

// The Havok vehicle on a loaded reference's chassis, or none (`unbuildable` set when its mesh can never drive).
std::optional<Built> BuildVehicle(const Config& config, RE::TESObjectREFR& ref, bool& unbuildable)
{
    auto* root = ref.Get3D();
    auto* collision = Chassis(root);
    auto* cell = ref.GetParentCell();
    auto* world = cell ? cell->GetbhkWorld() : nullptr;
    // A newly loaded vehicle may still be waiting for wheel and track nodes supplied by a fitted part.
    if (!root || !world || !world->m_worldNP || mods::Pending(ref)) return std::nullopt;
    if (!collision) {
        unbuildable = true;
        spdlog::error("vehicles: {} has no bhkNPCollisionObject on its NIF root; it cannot drive", config.editorId);
        return std::nullopt;
    }
    auto* np = world->m_worldNP.get();
    if (const auto* parked = collision->GetBody(); parked && parked->m_shape) {
        if (!HasMotion(*np, *parked)) return std::nullopt;
        const std::array compounds{reinterpret_cast<const void*>(RE::VTABLE::hknpDynamicCompoundShape[0].address()),
            reinterpret_cast<const void*>(RE::VTABLE::hknpStaticCompoundShape[0].address())};
        np->m_worldLock.lock_write();
        havok::MeetRealTriangles(*reinterpret_cast<havok::Shape*>(const_cast<RE::hknpShape*>(parked->m_shape)), compounds);
        np->m_worldLock.unlock_write();
    }
    // Without it the engine moves only the root's world pose while driven, and parked it goes back to its old local one.
    // The engine sets it itself only once the vehicle crosses into another cell.
    collision->flags.flags |= std::to_underlying(RE::bhkNPCollisionObjectBase::Flag::kSetLocalPos);
    collision->SetMotionType(Preset::kDynamic);
    const auto* bodyPtr = collision->GetBody();
    if (!bodyPtr || !HasMotion(*np, *bodyPtr)) return std::nullopt;
    Hold(np, *collision);
    const RE::hknpBody& body = *bodyPtr;
    auto* motion = MotionOf(np, body);
    // SetMotionType only wakes a body whose NIF motion has mass. The converted chassis is keyframed with none, so
    // it gets the catalog mass through the call SetMotionType itself would make.
    if (body.m_motionId.m_value != 0 && havok::FromHalf(motion->inverseInertia[3]) <= 0.0F) SetBodyMass(np, body.m_id.m_value, config.physics.mass);
    if (body.m_motionId.m_value == 0 || havok::FromHalf(motion->inverseInertia[3]) <= 0.0F) {
        unbuildable = true;
        spdlog::error("vehicles: {}'s chassis body has no dynamic motion (its bhkPhysicsSystem motion needs mass > 0)", config.editorId);
        return std::nullopt;
    }
    const auto frame = FrameOf(body);
    const auto rootWorld = ToVec(root->world.translate);

    Built b;
    b.world.reset(world);
    b.np = np;
    b.collision.reset(collision);
    b.body = body.m_id.m_value;
    b.bodyOrigin = frame.translation;
    b.refOrigin = ToVec(ref.data.location);
    std::vector<Vec3> centres;
    for (const auto& wheel : config.wheels) {
        auto* node = root->GetObjectByName(RE::BSFixedString(wheel.node));
        if (!node) {
            Freeze(collision, np, b.body);
            unbuildable = true;
            spdlog::error("vehicles: {} has no wheel node {}", config.editorId, wheel.node);
            return std::nullopt;
        }
        centres.push_back(frame.rotation.ApplyInverse((ToVec(node->world.translate) - rootWorld) * kGameToHavok) + Vec3{wheel.trackOffset, wheel.aheadOffset, 0});
        const Vec3 centre = centres.back() * kHavokToGame, reach = Vec3{wheel.width * 0.5F, wheel.radius, 0} * kHavokToGame;
        b.pathLo = {std::min(b.pathLo.x, centre.x - reach.x), std::min(b.pathLo.y, centre.y - reach.y), 0};
        b.pathHi = {std::max(b.pathHi.x, centre.x + reach.x), std::max(b.pathHi.y, centre.y + reach.y), 0};
        if (const Vec3 hub = frame.rotation.ApplyInverse(ToVec(node->world.translate) - rootWorld); b.wheels.empty() || hub.y < b.rearHub.y)
            b.rearHub = {0.0F, hub.y, hub.z};
        const Basis nodeWorld = FromNi(node->world.rotate);
        b.wheels.push_back({RE::NiPointer<RE::NiAVObject>(node), node->local,
            {frame.rotation.ApplyInverse(nodeWorld.c0), frame.rotation.ApplyInverse(nodeWorld.c1), frame.rotation.ApplyInverse(nodeWorld.c2)}});
    }
    if (const auto& name = config.rider.steeringNode; !name.empty()) {
        if (auto* node = root->GetObjectByName(RE::BSFixedString(name))) {
            b.steering.reset(node);
            b.steeringRest = node->local;
            b.steeringCentre = frame.rotation.ApplyInverse(ToVec(node->world.translate) - rootWorld);
        } else
            spdlog::warn("vehicles: {} has no steering node {}; the driver's hands keep their animation", config.editorId, name);
    }
    if (const auto& pedals = config.rider.pedals) {
        auto* crank = root->GetObjectByName(RE::BSFixedString(pedals->crank));
        RE::NiAVObject* pedal[2]{root->GetObjectByName(RE::BSFixedString(pedals->pedals[0])), root->GetObjectByName(RE::BSFixedString(pedals->pedals[1]))};
        if (crank && pedal[0] && pedal[1]) {
            b.crank.reset(crank);
            b.crankRest = crank->local;
            b.crankCentre = frame.rotation.ApplyInverse(ToVec(crank->world.translate) - rootWorld);
            for (std::size_t side = 0; side < 2; ++side) {
                b.pedals[side].reset(pedal[side]);
                b.pedalRests[side] = pedal[side]->local;
                b.pedalOffsets[side] = frame.rotation.ApplyInverse(ToVec(pedal[side]->world.translate) - ToVec(crank->world.translate));
            }
        } else
            spdlog::warn("vehicles: {} lacks its crank or pedal nodes; the rider's legs keep their animation", config.editorId);
    }
    if (const auto& oars = config.rider.oars) {
        RE::NiAVObject* oar[2]{root->GetObjectByName(RE::BSFixedString(oars->nodes[0])), root->GetObjectByName(RE::BSFixedString(oars->nodes[1]))};
        if (oar[0] && oar[1]) {
            for (std::size_t side = 0; side < 2; ++side) {
                b.oars[side].reset(oar[side]);
                b.oarRests[side] = oar[side]->local;
                b.oarlocks[side] = frame.rotation.ApplyInverse(ToVec(oar[side]->world.translate) - rootWorld);
            }
        } else
            spdlog::warn("vehicles: {} lacks its oar nodes; the rider's arms keep their animation", config.editorId);
    }
    if (const auto& paddle = config.rider.paddle) {
        if (auto* node = root->GetObjectByName(RE::BSFixedString(paddle->node))) {
            b.paddle.reset(node);
            b.paddleRest = node->local;
        } else
            spdlog::warn("vehicles: {} lacks its paddle node {}; the rider's arms keep their animation", config.editorId, paddle->node);
    }
    for (const auto& seat : config.seats) {
        if (!seat.tiller) continue;
        if (auto* node = root->GetObjectByName(RE::BSFixedString(seat.tiller->node))) {
            b.tiller.reset(node);
            b.tillerRest = node->local;
            b.tillerPivot = frame.rotation.ApplyInverse(ToVec(node->world.translate) - rootWorld);
        } else
            spdlog::warn("vehicles: {} lacks its tiller node {}; nobody steers with it", config.editorId, seat.tiller->node);
        break;
    }
    for (auto& wheel : b.wheels)
        for (auto* up = wheel.node->parent; up && b.steering; up = up->parent) wheel.carried |= up == b.steering.get();
    if (const auto& name = config.leanNode; !name.empty()) {
        if (auto* node = root->GetObjectByName(RE::BSFixedString(name))) {
            b.lean.reset(node);
            b.leanRest = node->local;
        } else
            spdlog::warn("vehicles: {} has no lean node {}; it stays upright in turns", config.editorId, name);
    }
    if (!config.rider.footpegModel.empty()) {
        auto* mount = b.lean ? b.lean->IsNode() : root->IsNode();
        if (mount && !mount->GetObjectByName(RE::BSFixedString("B21Veh_Footpegs"))) {
            if (auto pegs = mods::LoadPart(config.rider.footpegModel, config, "frame")) {
                pegs->name = "B21Veh_Footpegs";
                mount->AttachChild(pegs.get(), true);
            }
        }
    }
    // A node's origin in the chassis frame (game units).
    const auto chassisAt = [&](RE::NiAVObject* node) { return frame.rotation.ApplyInverse(ToVec(node->world.translate) - rootWorld); };
    if (config.swing) {
        if (auto* node = root->GetObjectByName(RE::BSFixedString(config.swing->node))) {
            b.swing.reset(node);
            b.swingRest = node->local;
            b.hub = chassisAt(node);
        } else
            spdlog::warn("vehicles: {} has no swing node {}; its frame stays fixed", config.editorId, config.swing->node);
        if (auto* gear = config.swing->gear.empty() ? nullptr : root->GetObjectByName(RE::BSFixedString(config.swing->gear))) {
            b.swingGear.reset(gear);
            b.swingGearRest = gear->local;
        }
    }
    for (const auto& part : config.tracks) {
        if (auto* node = root->GetObjectByName(RE::BSFixedString(part.node))) {
            b.tracks.push_back({RE::NiPointer<RE::NiAVObject>(node), node->local, &part, chassisAt(node).x});
        } else
            spdlog::warn("vehicles: {} has no track node {}; it stays still", config.editorId, part.node);
    }
    for (const auto& chain : config.chains) {
        Built::ChainLinks c{{}, {}, &chain, MakeLoop(chain.pulleys).length};
        for (int k = 0; k < chain.count; ++k) {
            auto* node = root->GetObjectByName(RE::BSFixedString(std::format("{}{:02d}", chain.node, k)));
            if (!node) break;
            c.links.emplace_back(node);
            c.rest.push_back(node->local);
        }
        if (c.links.size() != static_cast<std::size_t>(chain.count)) {
            spdlog::warn("vehicles: {} has {} of {} {} links; that track stays still", config.editorId, c.links.size(), chain.count, chain.node);
            continue;
        }
        b.chains.push_back(std::move(c));
    }
    if (const auto& lift = config.lift; !lift.node.empty()) {
        // Where a lift part is with its parent at rest: a cab that carries the lift (a turret) may be turned.
        const auto restAt = [&](RE::NiAVObject* node) { return chassisAt(node->parent) + ToVec(node->local.translate); };
        if (auto* arms = root->GetObjectByName(RE::BSFixedString(lift.node))) {
            b.liftArms.reset(arms);
            b.liftHinge = restAt(arms);
            if (!lift.levelNode.empty()) b.liftLevel.reset(root->GetObjectByName(RE::BSFixedString(lift.levelNode)));
            for (const auto& c : lift.cylinders) {
                auto* node = root->GetObjectByName(RE::BSFixedString(c.node));
                if (!node) {
                    spdlog::warn("vehicles: {} has no lift cylinder {}", config.editorId, c.node);
                    continue;
                }
                const Vec3 pivot = restAt(node);
                b.cylinders.push_back({RE::NiPointer<RE::NiAVObject>(node),
                    RE::NiPointer<RE::NiAVObject>(c.rod.empty() ? nullptr : root->GetObjectByName(RE::BSFixedString(c.rod))), pivot, c.attach,
                    Unit(c.attach - pivot), c.stretch});
            }
            for (const auto& s : lift.slides) {
                auto* node = root->GetObjectByName(RE::BSFixedString(s.node));
                if (!node) {
                    spdlog::warn("vehicles: {} has no lift part {}", config.editorId, s.node);
                    continue;
                }
                b.slides.push_back({RE::NiPointer<RE::NiAVObject>(node), &s});
                // A bound follows its node's scale, not a stretch, so the part would be culled while its far end shows.
                if (s.to.Length() > 0)
                    RE::BSVisit::TraverseScenegraphGeometries(node, [&](RE::BSGeometry* geometry) {
                        geometry->modelBound.fRadius = std::max(geometry->modelBound.fRadius, (s.to + s.by).Length());
                        return RE::BSVisitControl::kContinue;
                    });
            }
        } else
            spdlog::warn("vehicles: {} has no lift node {}; its lift does not move", config.editorId, lift.node);
    }
    if (!config.hook.node.empty()) {
        b.hook.reset(root->GetObjectByName(RE::BSFixedString(config.hook.node)));
        if (!b.hook) spdlog::warn("vehicles: {} has no hook node {}; its hook takes nothing", config.editorId, config.hook.node);
        if (b.hook && b.hook->parent && b.hook->local.translate.z < 0.0F) {
            b.cables.reset(b.hook->parent->GetObjectByName(RE::BSFixedString("B21Veh_Cables")));
            b.hookRest = b.hook->local;
        }
        if (b.hook && config.hook.beam && root->IsNode()) {
            // Its shape alone, as a flame's: the model's own root starts faded out.
            b.beam = JetFlame({.model = "B21_Vehicles\\Beam.nif", .node = "Beam:0"}, {});
            if (b.beam) root->IsNode()->AttachChild(b.beam.get(), true);
            else spdlog::warn("vehicles: no Beam.nif; {}'s beam is not seen", config.editorId);
        }
    }
    const auto axesOf = [&](RE::NiAVObject* node) {
        const Basis w = FromNi(node->world.rotate);
        return Basis{frame.rotation.ApplyInverse(w.c0), frame.rotation.ApplyInverse(w.c1), frame.rotation.ApplyInverse(w.c2)};
    };
    for (const auto& link : config.links) {
        auto* node = root->GetObjectByName(RE::BSFixedString(link.node));
        if (!node) {
            spdlog::warn("vehicles: {} has no link node {}; it stays still", config.editorId, link.node);
            continue;
        }
        // The rod and spring work in the strut's own space, so they must hang right under it.
        const auto under = [&](const std::string& name) {
            auto* part = name.empty() ? nullptr : root->GetObjectByName(RE::BSFixedString(name));
            if (!name.empty() && (!part || part->parent != node)) spdlog::warn("vehicles: {} has no {} under {}; it stays still", config.editorId, name, link.node);
            return RE::NiPointer<RE::NiAVObject>(part && part->parent == node ? part : nullptr);
        };
        Built::LinkNode l{RE::NiPointer<RE::NiAVObject>(node), under(link.rod), under(link.spring), {}, node->local};
        l.axes = axesOf(node);
        l.origin = chassisAt(node);
        l.link = &link;
        for (std::size_t k = 0; k < link.wheels.size(); ++k) l.centres[k] = chassisAt(b.wheels[link.wheels[k]].node.get());
        l.attach = link.attach.value_or(l.centres[0]);
        if (!link.target.empty()) {
            l.target.reset(root->GetObjectByName(RE::BSFixedString(link.target)));
            // A target under the link would turn with it (Starfield refuses those modifiers too).
            for (auto* up = l.target.get(); up; up = up->parent)
                if (up == node) l.target.reset();
            if (!l.target) {
                spdlog::warn("vehicles: {} has no target {} outside {}; it stays still", config.editorId, link.target, link.node);
                continue;
            }
            l.attach = chassisAt(l.target.get());
        }
        const Vec3 along = Unit(l.attach - l.origin);
        l.along = l.axes.ApplyInverse(along);
        l.reach = (l.attach - l.origin).Length();
        if (link.kind != LinkKind::Axle && l.reach < 1.0F) {
            spdlog::warn("vehicles: {}'s link {} has its origin on its attach point; it stays still", config.editorId, link.node);
            continue;
        }
        if (l.rod) {
            l.rodRest = l.rod->local;
            l.rodAlong = l.along * (1.0F / node->world.scale);
        }
        if (l.spring) {
            l.springRest = l.spring->local;
            l.springAxis = axesOf(l.spring.get()).ApplyInverse(along);
            l.springLength = link.springLength > 0 ? link.springLength : Dot(l.attach - chassisAt(l.spring.get()), along);
            if (l.springLength < 1.0F) {
                spdlog::warn("vehicles: {}'s spring {} does not reach toward its attach point; it stays still", config.editorId, link.spring);
                l.spring.reset();
            }
        }
        b.links.push_back(std::move(l));
    }
    for (const auto& l : b.links)
        if (l.link->kind == LinkKind::Axle && l.link->wheels.size() == 1) {
            auto& wheel = b.wheels[l.link->wheels[0]];
            for (auto* up = wheel.node->parent; up; up = up->parent) wheel.onLink |= up == l.node.get();
        }
    b.landingGear = HingedNodes(*root, config, config.landingGear, "gear");
    b.flaps = HingedNodes(*root, config, config.flaps, "flap");
    b.ailerons = HingedNodes(*root, config, config.ailerons, "aileron");
    b.elevators = HingedNodes(*root, config, config.elevators, "elevator");
    b.rudders = HingedNodes(*root, config, config.rudders, "rudder");
    b.bayDoors = HingedNodes(*root, config, config.bayDoors, "bay door");
    for (const auto& at : config.flames.nozzles) {
        auto flame = JetFlame(config.flames, at);
        if (!flame || !root->IsNode()) {
            spdlog::warn("vehicles: {}: no {} in {}; it flies with no flames", config.editorId, config.flames.node, config.flames.model);
            break;
        }
        root->IsNode()->AttachChild(flame.get(), true);
        b.flames.push_back(std::move(flame));
    }
    if (config.rotor)
        for (const auto& name : config.rotor->flames.nodes) {
            if (auto* node = root->GetObjectByName(RE::BSFixedString(name))) b.rocketFlames.emplace_back(node);
            else spdlog::warn("vehicles: {} has no flame node {}", config.editorId, name);
        }
    if (config.boat && !config.boat->smoke.empty()) {
        b.smoke.reset(root->GetObjectByName(RE::BSFixedString(config.boat->smoke)));
        if (b.smoke) b.smokeSize = b.smoke->local.scale;
        if (!b.smoke) spdlog::warn("vehicles: {} has no smoke node {}", config.editorId, config.boat->smoke);
    }
    b.propellersStay = config.propeller.steady;
    for (const auto& name : config.propeller.nodes) {
        if (auto* node = root->GetObjectByName(RE::BSFixedString(name)))
            b.propellers.emplace_back(RE::NiPointer<RE::NiAVObject>(node), node->local);
        else
            spdlog::warn("vehicles: {} has no propeller node {}; it does not spin", config.editorId, name);
    }
    if (config.rotor) {
        for (const auto& rotor : config.rotor->rotors) {
            if (auto* node = root->GetObjectByName(RE::BSFixedString(rotor.node)))
                b.rotors.push_back({RE::NiPointer<RE::NiAVObject>(node), node->local, &rotor});
            else
                spdlog::warn("vehicles: {} has no rotor node {}; it does not spin", config.editorId, rotor.node);
        }
        for (const auto& name : config.rotor->nacelles) {
            if (auto* node = root->GetObjectByName(RE::BSFixedString(name)))
                b.nacelles.emplace_back(RE::NiPointer<RE::NiAVObject>(node), node->local);
            else
                spdlog::warn("vehicles: {} has no nacelle node {}; it does not tilt", config.editorId, name);
        }
    }
    b.objects = std::make_unique<havok::VehicleObjects>();
    b.objects->ref = ref.GetFormID();
    const bool rayCast = UseRayCast(config.wheelCollide, settings::RayCastWheels());
    havok::Assemble(*b.objects, config, centres, Vtables(), rayCast);
    for (std::size_t i = 0; i < config.wheels.size() && i < havok::kMaxWheels && !rayCast; ++i)
        b.objects->wheelStates[i].shape = WheelShape(b.objects->wheelCollide, config.wheels[i].width, config.wheels[i].radius);
    std::vector<float> across;
    for (std::size_t i = 0; i < config.wheels.size() && i < havok::kMaxWheels; ++i)
        across.push_back(b.objects->suspensionParams[i].hardpointChassisSpace.x * kHavokToGame);
    b.lanes = skid::Lanes(config, across, config.wheels.front().width * kHavokToGame * 0.5F);
    auto& instance = b.objects->instance;
    instance.world = np;
    instance.bodyId = b.body;
    instance.wheelCollide->wheelCollisionFilterInfo = WheelFilter(body.m_collisionFilterInfo);

    np->m_worldLock.lock_write();
    motion->inverseInertia[3] = havok::ToHalf(1.0F / config.physics.mass);
    // hknpVehicleInstance::init (vfunc 10): hknpVehicleData::init, chassis inertia from the unit inertias and
    // mass, wheel info, then the wheel collide's init.
    using Init = void (*)(void*);
    reinterpret_cast<Init>((*reinterpret_cast<void* const* const*>(&instance))[10])(&instance);
    const bool added = AddAction(np, &instance);
    np->m_worldLock.unlock_write();
    if (!added) {
        spdlog::error("vehicles: hknpActionManager::addAction refused {}", config.editorId);
        Freeze(collision, np, b.body);
        unbuildable = true;
        return std::nullopt;
    }
    np->ActivateBody(BodyId(b.body));
    spdlog::info("vehicles: {} driving (body {}, group {}, {} {} wheels)", config.editorId, b.body, body.m_collisionFilterInfo >> 16, b.wheels.size(),
        rayCast ? "ray-cast" : "swept");
    return b;
}

void Build(Drive& d, RE::TESObjectREFR& ref)
{
    d.built = BuildVehicle(*d.config, ref, d.unbuildable);
    // Built again in mid-drive (a save, unstuck): back up at the height it rode, not through the climb again.
    if (d.built && d.rideRaise > 0.0F) {
        const Basis axes = FrameOf(BodyOf(*d.built)).rotation;
        SetBodyPose(*d.built, axes, d.built->refOrigin + axes.c2 * (d.rideRaise * kHavokToGame));
    }
    d.dive.reset();
    d.airStart = d.config->plane || (d.config->rotor && !d.gearDown) ? plane::kAirStartSeconds : 0.0F;
    // The arms keep their pose when the driver leaves, so a raised lift is picked up where it was.
    if (d.built && d.built->liftArms) {
        const auto& at = d.built->liftArms->local;
        const auto& lift = d.config->lift;
        d.lift.position = lift.slides.empty() ? LiftPosition(FromNi(at.rotate).c1, lift.maxDeg) : SlidePosition(ToVec(at.translate), lift.slides.front().by);
    }
}

const Assets& AssetsOf(const Config& config);

const Config* ConfigOf(const RE::TESObjectREFR* ref)
{
    const auto found = ref ? configs.find(ref->GetObjectReference()) : configs.end();
    return found == configs.end() ? nullptr : &mods::With(*ref, found->second);
}

// The configured vehicle the player sits in (seated, not entering or standing).
RE::NiPointer<RE::TESObjectREFR> SeatedVehicle(RE::PlayerCharacter& player)
{
    if (drive && drive->armoredDriver) {
        if (drive->standing || !RE::PowerArmor::PlayerInPowerArmor() || player.DoGetSitSleepState() != RE::SIT_SLEEP_STATE::kNormal) return {};
        auto ref = drive->handle.get();
        if (!ref || ref->IsDeleted() || ref->IsDisabled() || !ref->Get3D()) return {};
        return ref;
    }
    if (player.DoGetSitSleepState() != RE::SIT_SLEEP_STATE::kIsSitting || !player.currentProcess) return {};
    auto ref = player.currentProcess->GetOccupiedFurniture().get();
    return ConfigOf(ref.get()) ? ref : RE::NiPointer<RE::TESObjectREFR>{};
}

bool FirstPerson()
{
    auto* camera = RE::PlayerCamera::GetSingleton();
    return camera && camera->QCameraEquals(RE::CameraState::kFirstPerson);
}

// Photo mode's camera, or the console's tfc.
bool FreeCameraUp()
{
    const auto* camera = RE::PlayerCamera::GetSingleton();
    return camera && camera->QCameraEquals(RE::CameraState::kFree);
}

using pose::PipboyUp;

settings::CameraAdjustments DriverCamera(const Drive& d)
{
    return d.config->firstPerson && !d.mine && FirstPerson() && !PipboyUp() ? d.camera : settings::CameraAdjustments{};
}

// The driver's first person is the turret's view (Turret::viewEye). Not with the Pip-Boy up: its arm stays in the seat.
bool TurretView(const Drive& d) { return d.turret && d.config->turret.viewEye && !d.mine && FirstPerson() && !PipboyUp(); }

void HideArms(Drive& d, RE::PlayerCharacter& player, bool hide)
{
    if (hide == d.armsHidden) return;
    if (auto* arms = player.Get3D(true)) arms->SetAppCulled(hide);
    d.armsHidden = hide;
}

// Hands the current camera state the POV key as the game does. True: a camera mod took it.
bool SendPov(RE::PlayerCamera& camera, float value, float heldSecs)
{
    RE::ButtonEvent tap;
    *reinterpret_cast<std::uintptr_t*>(&tap) = REL::Relocation<std::uintptr_t>{RE::VTABLE::ButtonEvent[0]}.address();
    tap.device = RE::INPUT_DEVICE::kKeyboard;
    tap.eventType = RE::INPUT_EVENT_TYPE::kButton;
    tap.strUserEvent = RE::BSFixedString("TogglePOV");
    tap.value = value;
    tap.heldDownSecs = heldSecs;
    static_cast<RE::BSInputEventUser*>(camera.currentState.get())->OnButtonEvent(&tap);
    return tap.handled == RE::InputEvent::HANDLED_RESULT::kStop;
}

void SetCamera(RE::CameraState state)
{
    auto* camera = RE::PlayerCamera::GetSingleton();
    if (!camera) return;
    // As the game's own POV key let go: True First Person keeps its first-person view through any other switch to third.
    if (state == RE::CameraState::k3rdPerson && FirstPerson()) {
        SendPov(*camera, 0.0F, 1.0F);
        if (!FirstPerson()) return;
    }
    if (auto target = camera->GetState(state)) camera->SetState(target.get());
}

// True First Person remembers which view its seat was last switched to and leaves the seat in it, so a switch it took
// to third person is undone first.
void ShowFirstPerson(Drive& d)
{
    auto* camera = RE::PlayerCamera::GetSingleton();
    if (std::exchange(d.povPressed, false) && camera && camera->QCameraEquals(RE::CameraState::k3rdPerson)) SendPov(*camera, 1.0F, 0.0F);
    SetCamera(RE::CameraState::kFirstPerson);
}

// Each driven frame, before the camera's update: the last frame's picture against the view it should have been.
void ShowAskedView(Drive& d)
{
    auto* camera = RE::PlayerCamera::GetSingleton();
    const auto shot = std::exchange(d.chaseShot, std::nullopt);
    if (!shot || !camera || !camera->cameraRoot || !camera->QCameraEquals(RE::CameraState::k3rdPerson)) return;
    const auto step = d.heldView.Next(HeldAtHead(*shot, ToVec(camera->cameraRoot->world.translate)), d.config->firstPerson);
    if (step == HeldView::Step::kNone) return;
    if (step == HeldView::Step::kFirstPerson) {
        spdlog::info("vehicles: a camera mod holds first person over the chase view: the engine's first person takes over");
        return ShowFirstPerson(d);
    }
    if (!d.config->firstPerson) d.forcedThird = true;
    d.povPressed = SendPov(*camera, 1.0F, 0.0F);
    spdlog::info("vehicles: a camera mod holds first person over the chase view: POV key sent, {}", d.povPressed ? "taken" : "not taken");
    if (d.povPressed) return;
    // The engine's own handler had the press: without this it waits for the key to be let go.
    camera->GetState<RE::ThirdPersonState>()->togglePOVPressRegistered = false;
    d.heldView.tries = HeldView::kTries;
}

float WaterGainHere(const RE::NiAVObject* boat, const Config& config)
{
    auto* camera = RE::PlayerCamera::GetSingleton();
    // A submarine's water is as loud at any distance.
    if (!boat || !camera || !camera->cameraRoot || config.boat->dive) return 1.0F;
    return NearWaterGain((ToVec(camera->cameraRoot->world.translate) - ToVec(boat->world.translate)).Length(), config.chaseDistance);
}

// FirstPersonState's fSittingRotation and fSittingPitch (radians, +0x60 on OG and AE): a seated player's mouse and stick
// look, which the engine adds to the view and never brings back. The player's heading and pitch do not change with it.
struct SeatedLook {
    float yaw, pitch;
};
SeatedLook* LookOfSeat()
{
    auto* camera = RE::PlayerCamera::GetSingleton();
    auto* state = camera ? camera->cameraStates[RE::CameraStates::kFirstPerson].get() : nullptr;
    return state ? reinterpret_cast<SeatedLook*>(reinterpret_cast<std::uintptr_t>(state) + 0x60) : nullptr;
}

// The way the view looks, from the camera itself: the player's heading plus ThirdPersonState's free rotation is not it for
// a seated player once the vehicle has turned (the first play test's Liberty Prime had his back to the view's way).
float ViewHeading() { return Heading(gunfire::CameraPoint(1.0F) - gunfire::CameraPoint(0.0F)); }

// The chase distance the player last zoomed each vehicle type to (V + wheel), for the session.
std::unordered_map<std::string, float> chaseDistances;

float ChaseDistance(const Drive& d)
{
    const auto found = chaseDistances.find(d.config->editorId);
    return found != chaseDistances.end() ? found->second : d.config->chaseDistance;
}

// Third person is a chase view. ThirdPersonState puts the camera behind PlayerCharacter::GetHeading() plus the
// free rotation, fVanityModeMinDist + (fVanityModeMaxDist - fVanityModeMinDist) * zoom away and pitched by the
// player's look angle (UpdateRotation, UpdateTranslation; the zoom is not clamped there), so this zoom puts the
// camera ChaseDistance behind the driver and ChaseCamera's free rotation puts it behind the chassis' heading.
// The engine moves the shown zoom to its target at fMouseWheelZoomSpeed of the min-to-max range a second
// (ThirdPersonState::UpdateOffsets), so the APC's 1600 units would take seconds to reach; this eases the shown zoom
// itself (`ChaseEased`) and puts the target on it, which leaves the engine's step nothing to do.
void EaseChase(Drive& d, float delta)
{
    auto* camera = RE::PlayerCamera::GetSingleton();
    const auto third = camera ? camera->GetState<RE::ThirdPersonState>() : nullptr;
    const auto* nearest = RE::GetINISetting("fVanityModeMinDist:Camera");
    const auto* farthest = RE::GetINISetting("fVanityModeMaxDist:Camera");
    if (!third || !nearest || !farthest || farthest->GetFloat() <= nearest->GetFloat()) return;
    if (!d.savedZoom) d.savedZoom = third->targetZoomOffset;
    const float minDist = nearest->GetFloat(), range = farthest->GetFloat() - minDist;
    const float shown = ChaseEased(minDist + range * third->currentZoomOffset, ChaseDistance(d), delta);
    third->currentZoomOffset = third->targetZoomOffset = (shown - minDist) / range;
}

// With screen-space movement (Actor::UseScreenSpaceMovement: holstered, bUseScreenSpaceControls) ThirdPersonState's yaw is
// its free rotation alone, otherwise the free rotation is added to the heading. Only a train's driver, who stands, has it.
bool AbsoluteChase(const Drive& d, const RE::ThirdPersonState& third) { return d.config->rail && third.wasUsingScreenSpaceLastFrame; }

// The view starts behind the chassis' `heading`, level for an armed vehicle (kChaseRaise), else looking down at it;
// an airship's over its stern (ChaseLookDownOver).
void ChaseCamera(const Drive& d, RE::PlayerCharacter& player, float heading)
{
    auto* camera = RE::PlayerCamera::GetSingleton();
    const auto third = camera ? camera->GetState<RE::ThirdPersonState>() : nullptr;
    if (!third) return;
    third->freeRotation = {AbsoluteChase(d, *third) ? heading : std::remainder(heading - player.GetHeading(), 2.0F * kPi), 0.0F};
    const auto& ship = d.config->airship;
    player.data.angle.x = ship                                 ? ChaseLookDownOver(-ship->hullMin.y, ship->hullMax.z, kAirshipChaseClearance)
                          : d.mine || !d.assets->guns.empty() ? 0.0F
                                                              : kChaseLookDown;
}

// A wheel notch with the POV key held, in the chase view.
void ZoomChase(Drive& d, bool in)
{
    const bool huge = d.config->airship || (d.config->boat && d.config->boat->dive);
    chaseDistances[d.config->editorId] = ChaseZoomed(ChaseDistance(d), in, huge ? kAirshipChaseMax : kChaseMax);
}

// FirstPersonState::Update lets the first-person camera trail the player on a damped spring, about 50 ms behind:
// unnoticed on foot, 56 units behind the seat at 55 km/h (measured). With these four at zero the view is rigid.
constexpr std::array<const char*, 4> kViewSprings{"f1stHorzDampeningSpringConstant:Camera", "f1stHorzDampeningVelocityDampening:Camera",
    "f1stVertDampeningSpringConstant:Camera", "f1stVertDampeningVelocityDampening:Camera"};

// With this on (FO4's default), ThirdPersonState::Update turns the placed camera to look at the player's CamTarget bone
// (Actor::Load3D adds one to every actor) instead of along the look pitch, so a chase camera at the driver's eye height
// looks level whatever the mouse does and the guns cannot be raised (OG 1.10.163 and AE 1.11.240 alike).
constexpr const char* kCameraNodeAnimations = "bApplyCameraNodeAnimations:Camera";

// `rigid` saves and zeroes the springs; otherwise they get their saved values back.
void SetViewSprings(Drive& d, bool rigid)
{
    if (rigid == d.savedSprings.has_value()) return;
    auto values = rigid ? std::array<float, 4>{} : *d.savedSprings;
    for (std::size_t i = 0; i < kViewSprings.size(); ++i) {
        if (auto* setting = RE::GetINISetting(kViewSprings[i])) setting->SetFloat(std::exchange(values[i], setting->GetFloat()));
    }
    if (rigid) {
        spdlog::debug("vehicles: first-person camera springs off (were {:g} {:g} {:g} {:g})", values[0], values[1], values[2], values[3]);
        d.savedSprings = values;
    } else {
        d.savedSprings.reset();
    }
}

void HideDriver(Drive& d, RE::PlayerCharacter& player, bool hide)
{
    if (!hide && !std::exchange(d.driverHidden, false)) return;
    auto* body = player.Get3D(false);
    if (!body || body->GetAppCulled() == hide) return;
    body->SetAppCulled(hide);
    d.driverHidden = hide;
}

// A mech's bones as its legs, torso and head have them.
std::vector<mech::ModelPose> PoseMech(Walking& w, const mech::Rig& rig, const Mech& config)
{
    const auto pose = mech::PoseOf(w.walker, rig, w.yaw, w.pitch);
    for (std::size_t i = 0; i < w.nodes.size(); ++i) {
        const auto& [node, parent] = w.nodes[i];
        if (!node) continue;
        const auto above = parent >= 0 ? pose[static_cast<std::size_t>(parent)] : mech::ModelPose{};
        node->local.translate = ToNi(above.turn.ApplyInverse(pose[i].at - above.at));
        node->local.rotate = ToNi(Compose(Transposed(above.turn), pose[i].turn));
    }
    w.eye = pose[static_cast<std::size_t>(rig.head)].at + RotateZ(-(w.walker.torso + w.yaw)).Apply(config.eye);
    return pose;
}

// Its bones on `root`, and its torso as it is turned there.
void BindBones(Walking& w, const mech::Rig& rig, RE::NiAVObject& root)
{
    w.root.reset(&root);
    w.nodes.clear();
    for (const auto& bone : rig.bones) w.nodes.push_back({RE::NiPointer<RE::NiAVObject>{root.GetObjectByName(RE::BSFixedString(bone.name))}});
    for (std::size_t i = 0; i < w.nodes.size(); ++i)
        for (int above = rig.bones[i].parent; w.nodes[i].node && above >= 0; above = rig.bones[static_cast<std::size_t>(above)].parent)
            if (const auto& node = w.nodes[static_cast<std::size_t>(above)].node; node && node.get() == w.nodes[i].node->parent) {
                w.nodes[i].parent = above;
                break;
            }
    mech::Step(w.walker, rig, {}, {}, 0.0F);
    if (const auto& waist = w.nodes[static_cast<std::size_t>(rig.spine)].node) {
        const Basis rest = mech::PoseOf(w.walker, rig, 0, 0)[static_cast<std::size_t>(rig.spine)].turn;
        const Basis now = Compose(Transposed(FromNi(root.world.rotate)), FromNi(waist->world.rotate));
        w.walker.torso = Heading(Compose(now, Transposed(rest)).c1);
    }
}

void MechWrecked(const RE::TESObjectREFR& ref, const mech::Walker& w);
bool Destroyed(const RE::TESObjectREFR& ref);
bool BailingOut();

void HideMechHead(const Walking& w, bool hide)
{
    if (auto* helmet = w.root->GetObjectByName(garage::kPrimeHelmet)) return helmet->SetAppCulled(hide);
    for (const auto& shape : w.head) shape->SetAppCulled(hide);
}

// Left standing as a parked one is, its torso where it was turned; its head shows again. Wrecked, it goes down as it stood.
void LeaveMech(Drive& d)
{
    if (!d.walking) return;
    if (d.config->mech->creature) {
        pose::Clear(0);
        d.saddle = {};
        d.saddleLean = {};
    }
    sparedMech.store(0, std::memory_order_relaxed);
    auto& w = *d.walking;
    HideMechHead(w, false);
    if (w.bomb && w.bomb->parent) w.bomb->parent->DetachChild(w.bomb.get());
    if (const auto ref = d.handle.get(); ref && Destroyed(*ref) && !IsCreature(*d.config)) {
        MechWrecked(*ref, w.walker);
        d.walking.reset();
        return;
    }
    // A creature loafs on from however it stood.
    if (const auto ref = d.handle.get(); ref && d.config->mech->creature) {
        w.walker.from = w.walker.shown;
        w.walker.blended = w.walker.at = 0;
        w.walker.lift = {};
        const bool tumbled = w.tumbled;
        if (tumbled) w.walker.over = mech::BlendFor(mech::Gait::kLand);
        loafing[ref->GetFormID()] = {std::move(w), {.wait = d.config->mech->creature->idleSeconds[0], .down = tumbled, .tumbled = tumbled}};
        d.walking.reset();
        return;
    }
    w.walker.gait = mech::Gait::kIdle;
    w.walker.hurl.reset();
    w.walker.jump = {};
    mech::PoseAt(mech::ClipOf(*d.assets->rig, mech::Gait::kIdle), 0.0F, w.walker.shown);
    w.yaw = w.pitch = 0;
    PoseMech(w, *d.assets->rig, *d.config->mech);
    UpdateNode(w.root.get());
    d.walking.reset();
}

void RestoreFov(Drive& d)
{
    if (auto* camera = RE::PlayerCamera::GetSingleton()) {
        if (d.savedWorldFov) camera->worldFOV = *d.savedWorldFov;
        if (d.savedArmsFov) camera->firstPersonFOV = *d.savedArmsFov;
    }
    d.savedWorldFov.reset();
    d.savedArmsFov.reset();
}

void RestoreView(Drive& d)
{
    LeaveMech(d);
    if (auto* player = RE::PlayerCharacter::GetSingleton()) HideDriver(d, *player, false), HideArms(d, *player, false);
    SetViewSprings(d, false);
    RestoreFov(d);
    auto* camera = RE::PlayerCamera::GetSingleton();
    const auto third = camera ? camera->GetState<RE::ThirdPersonState>() : nullptr;
    // At once, as the driver steps out: the engine's step would take seconds back in from a long chase view.
    if (third && d.savedZoom) third->currentZoomOffset = third->targetZoomOffset = *d.savedZoom;
    d.savedZoom.reset();
    if (third && d.savedShoulder) std::tie(third->targetShoulderOffset, third->currentShoulderOffset) = std::pair{(*d.savedShoulder)[0], (*d.savedShoulder)[1]};
    d.savedShoulder.reset();
    d.trees = {};
    d.treesRadius = -1;
    if (auto* setting = RE::GetINISetting(kCameraNodeAnimations); setting && d.savedNodeAnimations) setting->SetBinary(*d.savedNodeAnimations);
    d.savedNodeAnimations.reset();
    if (std::exchange(d.forcedThird, false)) ShowFirstPerson(d);
}

RE::TESIdleForm* GunnerStance() { return fusionframework::forms::LookupForm<RE::TESIdleForm>(0x000992, "B21_Vehicles.esp"); }
// On a deck: the game's own clips, by what they hold.
RE::TESIdleForm* DeckIdle(bool longGun, bool walking)
{
    return fusionframework::forms::LookupForm<RE::TESIdleForm>(0x000995 + (longGun ? 0 : 2) + (walking ? 1 : 0), "B21_Vehicles.esp");
}
RE::TESIdleForm* DriverSit() { return fusionframework::forms::LookupForm<RE::TESIdleForm>(0x000990, "B21_Vehicles.esp"); }

// Whether the triggers are the pedals; again whenever the layout or the vehicle's config changes, as the stick's events do not set it.
const bindings::Profile& Bindings(const Drive& d) { return controlProfiles[bindings::ModeOf(*d.config)]; }
std::uint32_t EngineKey(const Drive& d)
{
    return Bindings(d).keys[std::ranges::find(bindings::slots, codes::kUnbound, &bindings::Slot::key) - bindings::slots.begin()];
}
bool autoEngine = true;

// Tells a driver who asks a vehicle to move with its engine off how to start it.
void StepEngineOff(Drive& d)
{
    const auto key = EngineKey(d);
    if (autoEngine && key == codes::kUnbound) d.engineOff = false;
    const bool flies = d.config->rotor || d.config->plane || d.config->airship;
    const bool asked = d.engineOff && !d.mine && (Analog(d.keys).positionY != 0 || (flies && (d.climb || d.boostHeld)));
    if (asked && !d.engineOffTold)
        Notify((key == codes::kUnbound ? i18n::Text("The engine is off. Bind the Engine key in Vehicles > Controls to start it.")
                                       : i18n::Format("The engine is off. Press {} to start it.", bindings::Name(key))).c_str());
    d.engineOffTold = asked;
}
bool EngineRuns(const Drive& d) { return d.powered && !fuel::AutoStopped(d.still); }

// Someone works the vehicle's controls. The driver's own keys, not Steered's: a drunk's hands never rest.
bool Controlled(const Drive& d)
{
    const auto input = Analog(d.keys);
    return input.positionX != 0 || input.positionY != 0 || (d.keys.forward && d.keys.back) || d.climb || d.descend || d.boostHeld || d.hopHeld ||
           d.vacuuming || d.routed;
}

// One frame of the engine at `load`, burning `rate`. One that `works` for nothing stops by itself.
void StepEngine(Drive& d, RE::TESObjectREFR& ref, float rate, float load, float delta, bool works)
{
    // Refuelled or switched on again it runs for a while first. A vehicle that burns nothing has no engine to stop.
    d.still = fuel::StillSeconds(d.still, works || !d.powered || !d.config->fuel || shelter::Heats(*d.config), delta);
    d.powered = !d.engineOff && (!d.config->fuel || fuel::Burn(ref, rate, load, fuel::AutoStopped(d.still) ? 0.0F : delta, *d.config, &d.refuelDelay) > 0.0F);
}
PadLayout Layout(const Drive& d) { return Bindings(d).layout.value_or(padLayout); }
void Repedal(Drive& d) { d.keys.pedals = Layout(d) == PadLayout::kTriggers && TriggerPedals(*d.config); }

// What the vehicle is steered by: the player's controls, through their hands when they have been drinking (StepDrunk).
AnalogInput Steered(const Drive& d)
{
    auto input = Analog(d.keys);
    if (d.drunkSteer) input.positionX = *d.drunkSteer;
    return input;
}

// Every frame the player is aboard, for the next. Only while they steer it themselves: not at a gun, with a companion
// at the controls, in a taxi or while it lands by itself.
void StepDrunk(Drive& d, bool taxi, float speedKmh, float delta)
{
    const bool steers = !d.mine && !d.copilot && !taxi && !d.landing;
    const float steer = d.hands.Step(Analog(d.keys).positionX, steers ? drink::Drunkenness(drink::Drinks()) : 0.0F, speedKmh, delta);
    d.drunkSteer = steers && d.hands.drunk > 0 ? std::optional(steer) : std::nullopt;
}

void ReleaseControls(Drive& d)
{
    d.keys = {};
    d.exitHeld = 0;
    d.pov = {};
    d.gunKey = {};
    d.exitDown = d.climb = d.descend = d.rudderLeft = d.rudderRight = d.boost = d.boostHeld = d.verticalBoost = d.hopHeld = false;
    d.lift.Press(false);
    d.unstuck.Press(false);
    d.fireDown = d.broadsideAsked = false;
    SetAiming(d, false);
}

void ParkCoasting()
{
    if (!coasting) return;
    Unbuild(*coasting);
    coasting.reset();
}

void Begin(RE::PlayerCharacter& player, RE::TESObjectREFR& ref, bool armoredDriver = false)
{
    ParkCoasting();
    Drive d;
    d.armoredDriver = armoredDriver;
    d.handle = ref.GetHandle();
    d.config = ConfigOf(&ref);
    d.engineOff = !autoEngine && d.config->fuel && !fuel::LeftOn(ref);
    Repedal(d);
    d.assets = &AssetsOf(*d.config);
    // The old Vintage Tank cupola shared the coaxial gun's WEAP, but used a second 5.56 magazine.
    if (d.config->key == FormKey{"B21_Vehicles.esp", 0xDC0}) {
        const auto* old = fusionframework::forms::LookupForm<RE::TESObjectWEAP>(0x1B5EDD, "Fallout4.esm");
        auto* ammo556 = fusionframework::forms::LookupForm<RE::TESAmmo>(0x1F278, "Fallout4.esm");
        if (old && ammo556 && std::ranges::none_of(d.assets->guns, [&](const Gun& gun) { return gun.form == old && gun.slot == 1; })) {
            if (const int rounds = ammo::TakeOut(ref, *old, 1); rounds > 0)
                ref.AddObjectToContainer(ammo556, {}, rounds, nullptr, RE::ITEM_REMOVE_REASON::kNone);
        }
    }
    if (std::exchange(steppedOn, false) && d.config->rider.feet) {
        d.footDown = true;
        d.footShare = 1;
    }
    d.power.resize(d.assets->guns.size());
    for (std::size_t i = 0; i < d.assets->guns.size(); ++i)
        if (const auto& gun = d.assets->guns[i]; RoundsOf(gun)) ammo::Restore(ref, *gun.form, gun.slot, gun.config, d.power[i]);
    auto* root = ref.Get3D();
    const auto* furniture = ref.GetObjectReference()->As<RE::TESFurniture>();
    if (!root || !furniture || furniture->markersArray.empty()) return;
    // The seat is the furniture's driver marker (the first; ReadVehicleData opens it), not where the sit left the
    // player: with no path to the marker the engine leaves them on the ground under the chassis.
    d.seat = ToVec(furniture->markersArray[0].position);
    d.seatHeading = d.headingOffset = furniture->markersArray[0].heading;
    d.camera = settings::CameraFor(d.config->key, true);
    if (auto* collision = Chassis(root); collision && collision->GetBody()) {
        d.savedGroup = collision->GetBody()->m_collisionFilterInfo >> 16;
        RE::bhkWorld::SetCollisionGroup(root, kCameraGroup, true, true);
        d.savedPlayerGroup = SetRiderGroup(player, kCameraGroup);
    }
    d.grid = ExteriorCell(ToVec(ref.data.location));
    // The helm takes over an airship's route under way, at the speed it was flying. A companion flies a vertibird's (StepRoute).
    if (voyage && voyage->ship == ref.GetFormID() && d.config->airship) {
        d.flight = std::exchange(voyage->flight, {});
        EndVoyage(i18n::Format("You have the helm: {}'s route is cancelled.", garage::DisplayName(ref)));
    }
    if (drifter && drifter->ship == ref.GetFormID()) {
        d.flight = std::move(drifter->flight);
        d.landing = drifter->landing;
        d.stopping = drifter->stopping;
        drifter.reset();
    }
    if (!FirstPerson()) SetCamera(RE::CameraState::k3rdPerson);
    SetViewSprings(d, true);
    spdlog::info("vehicles: entered {}", d.config->editorId);
    if (IsTaxi(ref)) Notify(i18n::Format("Vertibird taxi to {}", voyage->to.name).c_str());
    else if (Bindings(d) != bindings::Profile{}) {
        const auto& keys = Bindings(d);
        Notify(i18n::Format("Hold {} or {} to get out when stopped.", keys.Hint("E", false), keys.Hint("A", true)).c_str());
    } else if (d.config->plane) Notify(i18n::Text("W taxi, S brake, A/D steer and bank. Hold W + Space to take off. Space/Ctrl nose up/down. Hold E when stopped to get out.").c_str());
    else if (d.config->rotor) Notify(i18n::Text("Space take off and climb, Ctrl descend, L land, W/S fly, A/D turn; hold E landed to get out").c_str());
    else if (IsCarrier(*d.config)) Notify(i18n::Text("W ahead, S stop and astern, A/D turn; hold E to leave the helm").c_str());
    else if (HasTrailerRamp(*d.config)) Notify(i18n::Text("Stop and press Z to lower or raise the trailer ramps.").c_str());
    else if (HasRamps(*d.config)) Notify(i18n::Text("W ahead, S stop and astern, A/D turn, Z ramps; hold E to leave the helm").c_str());
    else if (d.config->airship) Notify(i18n::Text("Space climb, Ctrl descend, U emergency stop, L land, P plan route, W/S fly, A/D turn; hold E to leave the helm").c_str());
    // Saved at a gun, the player is loaded in its stance.
    if (const auto* process = player.currentProcess; process && process->middleHigh && process->middleHigh->currentIdle && process->middleHigh->currentIdle == GunnerStance()) d.idle = DriverSit();
    drive = std::move(d);
    Restrict(true);
    BoardGunners(*drive, player);
    BoardPassengers(*drive, player, false);
    if (IsTaxi(ref)) return;
    if (drive->config->fuel) fuel::Board(ref, *drive->config);
    owned::Drive(ref);
    if (dock::HasDavits(*drive->config)) SupplyRowboat(ref);
}

void RestoreGroup(Drive& d, RE::TESObjectREFR* ref)
{
    if (auto* player = RE::PlayerCharacter::GetSingleton()) SetRiderGroup(*player, std::exchange(d.savedPlayerGroup, 0xFFFF'FFFF));
    if (d.savedGroup == 0xFFFF'FFFF || !ref || !ref->Get3D()) return;
    RE::bhkWorld::SetCollisionGroup(ref->Get3D(), d.savedGroup, true, true);
    d.savedGroup = 0xFFFF'FFFF;
}

void DropGun(Drive& d, bool keepView = false);
void StopIdle(RE::Actor& actor);

// Ends driving without the stand-up: the rover parks where it is.
void End()
{
    if (!drive) return;
    if (drive->config->rail) {
        pose::Clear(0);
        pose::Clear(1);
        SetHud(*drive, false);
        Restrict(false);
        if (auto* camera = RE::PlayerCamera::GetSingleton(); camera && drive->savedFreeRotation)
            if (auto third = camera->GetState<RE::ThirdPersonState>()) third->SetFreeRotationMode(*drive->savedFreeRotation, true);
        RestoreView(*drive);
        spdlog::info("vehicles: left rail engine {}", drive->config->editorId);
        drive.reset();
        return;
    }
    DropGun(*drive);
    if (auto* player = RE::PlayerCharacter::GetSingleton(); player && drive->idle)
        if (const auto* process = player->currentProcess; process && process->middleHigh && process->middleHigh->currentIdle == drive->idle) StopIdle(*player);
    Seal(false);
    LeaveHelm(*drive);
    Unbuild(*drive);
    if (auto* player = RE::PlayerCharacter::GetSingleton()) ridegun::Release(*player);
    SetAiming(*drive, false);
    SetSlowMotion(*drive, false);
    SetHud(*drive, false);
    StopEffects(*drive);
    Restrict(false);
    auto ref = drive->handle.get();
    UnloadCompanions(*drive, ref.get());
    RestoreGroup(*drive, ref.get());
    RestoreView(*drive);
    if (auto* controls = RE::PlayerControls::GetSingleton()) controls->data.autoMove = false;
    // A bailout stops the engine without switching it off, or it would stay dead when the driver gets back in.
    if (ref && BailingOut()) fuel::ForgetEngine(ref->GetFormID());
    else if (ref) fuel::LeaveEngine(*ref, !drive->engineOff);
    spdlog::info("vehicles: left {}", drive->config->editorId);
    drive.reset();
}

// Where the player is (chassis frame): the driver's seat, or behind their gun.
Vec3 RiderSeat(const Drive& d) { return d.mine ? d.mine->spot : d.seat; }

bool Dived(const Drive& d) { return d.dive && boat::Submerged(*d.dive); }

// --- Under water in a submarine ---------------------------------------------------------------------------

// Read by Actor::Update, which may run off the main thread.
std::atomic<bool> sealed{false};
using FurnitureModeFn = bool (*)(const RE::PlayerCamera*);
FurnitureModeFn originalFurnitureMode = nullptr;

// Seated in furniture mode the player does not swim, drown or take the water's radiation; a driver at a vehicle's chase
// camera is in no such mode, so a dived submarine says it is.
bool FurnitureMode(const RE::PlayerCamera* camera) { return sealed.load(std::memory_order_relaxed) || originalFurnitureMode(camera); }

// The underwater fog's far end, in chase distances: the bow of either submarine is 1.5 off, under half way into it.
constexpr float kFogPastView = 4.0F;

void SubmarineView(bool under)
{
    static RE::ImageSpaceBaseData clearWater;
    static const RE::ImageSpaceBaseData* original = nullptr;
    auto* images = RE::ImageSpaceManager::GetSingleton();
    if (!images) return;
    auto& water = images->underwaterBaseData;
    if (!under) {
        if (water == &clearWater) water = original;
        original = nullptr;
    } else if (water && water != &clearWater && water->dofData.strength > 0) {
        original = water;
        clearWater = *water;
        // Zero can disable the whole depth-of-field pass, including the underwater fog at the horizon.
        clearWater.dofData.strength = std::numeric_limits<float>::epsilon();
        water = &clearWater;
    }
}

// The driver shut in under water or out again, and every water's underwater fog meanwhile thinned out to past the chase
// view, `view` back: vanilla's hides the submarine from its own camera.
void Seal(bool under, float view)
{
    static std::vector<std::pair<std::uint32_t, std::array<float, 2>>> fogs;
    static float thinnedFor = 0;
    const bool was = sealed.exchange(under);
    if (was != under) spdlog::info("vehicles: the submarine is {}", under ? "under water" : "up again");
    // Entering a different body of water can replace the camera's image space mid-dive.
    if (under || was) SubmarineView(under);
    if (was == under && (!under || view == thinnedFor)) return;
    thinnedFor = view;
    if (under && !fogs.empty()) {
        for (const auto& [id, fog] : fogs)
            if (auto* water = RE::TESForm::GetFormByID<RE::TESWaterForm>(id)) water->data.underwaterFogDistFar = std::max(fog[1], kFogPastView * view);
        return;
    }
    if (!under) {
        for (const auto& [id, fog] : fogs)
            if (auto* water = RE::TESForm::GetFormByID<RE::TESWaterForm>(id)) std::tie(water->data.underwaterFogDistNear, water->data.underwaterFogDistFar) = std::tie(fog[0], fog[1]);
        fogs.clear();
        return;
    }
    auto* data = RE::TESDataHandler::GetSingleton();
    if (!data) return;
    for (auto* water : data->GetFormArray<RE::TESWaterForm>()) {
        if (!water) continue;
        fogs.push_back({water->GetFormID(), {water->data.underwaterFogDistNear, water->data.underwaterFogDistFar}});
        water->data.underwaterFogDistNear = 0.0F;
        water->data.underwaterFogDistFar = std::max(water->data.underwaterFogDistFar, kFogPastView * view);
    }
}

// The first point from `start` to `end` on a body of one of `layers` (bits by COL_LAYER), and that body's id in `body`
// and the surface's normal there in `normal`.
std::optional<Vec3> PickOn(RE::TESObjectCELL& cell, Vec3 start, Vec3 end, std::uint64_t layers, std::uint32_t* body = nullptr, Vec3* normal = nullptr)
{
    const auto hit = gunfire::PickBody(&cell, start, end, layers, normal);
    if (!hit) return std::nullopt;
    if (body) *body = hit->second;
    return start + (end - start) * hit->first;
}

// The first point from `start` to `end` on what an exit cannot pass: the ground, statics, other vehicles, trees, props
// and clutter.
std::optional<Vec3> ExitPick(RE::TESObjectCELL& cell, Vec3 start, Vec3 end, std::uint32_t* body = nullptr)
{
    std::uint64_t layers = 0;
    for (const auto layer : {RE::COL_LAYER::kStatic, RE::COL_LAYER::kAnimStatic, RE::COL_LAYER::kTerrain, RE::COL_LAYER::kGround, RE::COL_LAYER::kTrees,
             RE::COL_LAYER::kProps, RE::COL_LAYER::kClutter, RE::COL_LAYER::kClutterLarge})
        layers |= 1ULL << std::to_underlying(layer);
    return PickOn(cell, start, end, layers, body);
}

// The height of the water's surface at `at` (world), if there is water there above `at.z - below`: every water
// plane, a cell's, is an AutoWater box on L_WATER whose top is the surface, and placed water (a reference that IsWater)
// a body there too. Waterfalls and current zones are on L_WATER but are no surface (StandingWater): passed.
// So is a plane with land over it (the world's water plane runs on under the hills).
// Picked down from `above` over `at`.
RE::TESObjectREFR* FindBodyIdRef(RE::hknpBSWorld* world, std::uint32_t body);
std::optional<float> WaterSurface(RE::TESObjectCELL& cell, Vec3 at, float above, float below = 50.0F, std::uint32_t* body = nullptr)
{
    auto* world = cell.GetbhkWorld();
    auto* np = world ? world->m_worldNP.get() : nullptr;
    return StandingWater(at.z + above, at.z - below, [&](float top, float bottom) -> std::optional<std::pair<float, bool>> {
        std::uint32_t id = 0;
        const auto hit = PickOn(cell, {at.x, at.y, top}, {at.x, at.y, bottom}, 1ULL << std::to_underlying(RE::COL_LAYER::kWater), &id);
        if (!hit) return std::nullopt;
        const auto* ref = np ? FindBodyIdRef(np, id) : nullptr;
        static std::uint32_t lastLogged = 0;  // ActivateText asks every frame: log a current once
        if (ref && !ref->IsWater()) {
            if (std::exchange(lastLogged, ref->GetFormID()) != ref->GetFormID())
                spdlog::info("vehicles: L_WATER at {:.0f} over {:.0f} {:.0f} is {:08X}'s current or waterfall, not water", hit->z, at.x, at.y, ref->GetFormID());
            return std::pair{hit->z, false};
        }
        // Land over it (picked from high above, as a heightfield is met only from above): the plane runs under the land.
        // shortcut: terrain and L_GROUND only, so a pier or bridge (L_STATIC) still has water under it; a water plane
        // under a static floor away from any terrain is still taken.
        constexpr float kLandAbove = 10000.0F;
        if (const auto land = gunfire::PickGround(&cell, {at.x, at.y, hit->z + kLandAbove}, {at.x, at.y, hit->z}); land && *land < 1.0F) {
            static std::set<std::pair<int, int>> loggedCells;  // a ring search alternates cells: log each once a session
            if (loggedCells.insert({int(std::floor(at.x / 4096.0F)), int(std::floor(at.y / 4096.0F))}).second)
                spdlog::info("vehicles: water at {:.0f} under {:.0f} {:.0f} lies under land at {:.0f}: not water", hit->z, at.x, at.y,
                    hit->z + kLandAbove * (1.0F - *land));
            return std::pair{hit->z, false};
        }
        if (body) *body = id;
        return std::pair{hit->z, true};
    });
}

// How far over a vehicle's origin its water is looked for: a submarine's is as far up as it dives.
float WaterAbove(const Config* config, const Box& box)
{
    constexpr float kDiveReach = 20000.0F;
    return box.max.z + (config && config->boat && config->boat->dive ? kDiveReach : 1000.0F);
}

// A picked body for the log: its id, layer and group (m_collisionFilterInfo), and whether it is the vehicle's own.
std::string BodyName(const Built& b, std::uint32_t id)
{
    const auto& bodies = b.np->m_bodyManager.m_bodies;
    if (id >= static_cast<std::uint32_t>(bodies.size())) return std::format("body {}", id);
    const auto filter = bodies[id].m_collisionFilterInfo;
    return std::format("body {}{} layer {} group {}", id, id == b.body ? " (its own)" : "", filter & 0x7F, filter >> 16);
}

Box BoundsOf(const RE::TESBoundObject& base)
{
    const auto corner = [](const RE::NiNPShortPoint3& p) { return Vec3{float(p.x), float(p.y), float(p.z)}; };
    return {corner(base.boundData.boundMin), corner(base.boundData.boundMax)};
}

// The height of a ferry's deck under `at`, no ferry being at `self` (Ferry.inl).
std::optional<float> FerryDeck(Vec3 at, Vec3 self);

// ChooseUnstuck's and ChooseRest's ground: the height over `origin` at (x, y) in the frame turned by `yaw`, picked from
// `top` down to kUnstuckDepth under the origin. Keyframed bodies (ANIMSTATIC) are left out: the vehicle's own chassis
// is one. But a ferry's deck is ground.
auto GroundUnder(RE::TESObjectCELL* cell, Vec3 origin, Basis yaw)
{
    return [=](float x, float y, float top) -> std::optional<float> {
        const Vec3 at = origin + yaw.Apply({x, y, 0});
        const auto hit = gunfire::Pick(cell, at + kUp * top, at - kUp * kUnstuckDepth, false);
        const auto under = hit ? std::optional(top - (top + kUnstuckDepth) * *hit) : std::nullopt;
        const auto deck = FerryDeck(at + kUp * top, origin);
        return deck ? std::optional(std::max(*deck - origin.z, under.value_or(*deck - origin.z))) : under;
    };
}

bool OverCarport(const Box& box, const UnstuckPlace& place);

// Nothing in a vehicle's `box` set at `place` (world) from kClearFloor over its bottom to its top: lines along its
// edges and diagonals at both heights, picked on statics, keyframed bodies (a parked vehicle), trees, props, large
// clutter and actors (their ragdolls and character controllers). Nor is a carport's roof a clear place.
// `self`: a vehicle that may stay partly where it is: its own hull and any actor (its riders) are no obstacle.
// shortcut: 12 lines a box, so a post standing between them is missed; add lines or layers if one turns up.
bool BoxClear(RE::TESObjectCELL& cell, const Box& box, const UnstuckPlace& place, const RE::TESObjectREFR* self = nullptr)
{
    std::uint64_t layers = 0;
    for (const auto layer : {RE::COL_LAYER::kStatic, RE::COL_LAYER::kAnimStatic, RE::COL_LAYER::kTrees, RE::COL_LAYER::kProps, RE::COL_LAYER::kClutterLarge,
             RE::COL_LAYER::kBiped, RE::COL_LAYER::kCharController})
        layers |= 1ULL << std::to_underlying(layer);
    auto* world = cell.GetbhkWorld();
    auto* np = world ? world->m_worldNP.get() : nullptr;
    const auto blocked = [&](Vec3 from, Vec3 to) {
        constexpr int kMostPassed = 8;
        const Vec3 way = (to - from) * (1.0F / std::max(1.0F, (to - from).Length()));
        for (int i = 0; i < kMostPassed; ++i) {
            std::uint32_t body = 0;
            const auto hit = PickOn(cell, from, to, layers, &body);
            if (!hit) return false;
            auto* ref = self && np ? FindBodyIdRef(np, body) : nullptr;
            if (!ref || (ref != self && !ref->As<RE::Actor>())) return true;
            from = *hit + way;
            if (Dot(to - from, way) <= 0.0F) return false;
        }
        return true;
    };
    for (const float z : {box.min.z + kClearFloor, box.max.z}) {
        const auto at = [&](float x, float y) { return place.origin + place.axes.Apply({x, y, z}); };
        const std::array<Vec3, 4> c{at(box.min.x, box.min.y), at(box.max.x, box.min.y), at(box.max.x, box.max.y), at(box.min.x, box.max.y)};
        for (std::size_t i = 0; i < c.size(); ++i)
            if (blocked(c[i], c[(i + 1) % c.size()])) return false;
        if (blocked(c[0], c[2]) || blocked(c[1], c[3])) return false;
    }
    return !OverCarport(box, place);
}

// ChooseDryLand round `origin` for a footprint `box` turned to `heading`, in the world; `water` is the surface's height.
std::optional<Vec3> DryLand(RE::TESObjectCELL& cell, const Box& box, Vec3 origin, float heading, float water, float reach = kDryLandReach)
{
    const Basis yaw = RotateZ(-heading);
    // Keyframed bodies (ANIMSTATIC) are left out as FindUnstuck leaves them: the vehicle's own chassis is one.
    const auto ground = [&](float x, float y, float top) -> std::optional<float> {
        const Vec3 at = origin + yaw.Apply({x, y, 0});
        const auto hit = gunfire::Pick(&cell, at + kUp * top, at - kUp * kUnstuckDepth, false);
        return hit ? std::optional(top - (top + kUnstuckDepth) * *hit) : std::nullopt;
    };
    const auto dry = [&](Vec3 spot) { return !WaterSurface(cell, origin + yaw.Apply(spot), box.max.z + 1000.0F, 0.0F); };
    const auto place = ChooseDryLand(box, ground, water - origin.z, reach, dry);
    return place ? std::optional(origin + yaw.Apply(*place)) : std::nullopt;
}

// What Papyrus MoveToNearestNavmeshLocation puts an object on: the navmesh point nearest `point` (GameIDs.h).
std::optional<Vec3> NearestNavmesh(RE::TESObjectCELL& cell, Vec3 point, float above, float below)
{
    struct TraversableFilter {
        void* vtable;
        float maxDistAbove, maxDistBelow;
        std::uint8_t traversalFlags;
    };
    static_assert(sizeof(TraversableFilter) == 24);
    static REL::Relocation<void**> pathing{ids::PathingInstance};
    static REL::Relocation<RE::BSPathingLocation*(void*, RE::BSPathingLocation*, const RE::NiPoint3&, RE::TESObjectCELL*)> make{ids::MakePathingLocationAt};
    static REL::Relocation<TraversableFilter*(TraversableFilter*, std::uint8_t, float, float)> traversable{ids::TraversableFilter};
    static REL::Relocation<bool(RE::BSPathingLocation*, TraversableFilter&)> resolve{ids::ResolveToClosestNavmesh};
    if (!*pathing) return std::nullopt;
    RE::BSPathingLocation location{};
    make(*pathing, &location, ToNi(point), &cell);
    TraversableFilter filter;
    traversable(&filter, std::uint8_t{1}, above, below);
    if (!resolve(&location, filter)) return std::nullopt;
    return ToVec(location.location);
}

// Where the driver gets out (ChooseExit), world space. Room at a probe: nothing above knee height, a floor below,
// and nothing between the footprint and the probe at waist height (a wall, a crate, the next room).
ExitPlace ExitSpot(RE::TESObjectREFR& ref, const Basis& basis, Vec3 origin, const Drive& d, bool outside = false)
{
    auto* cell = ref.GetParentCell();
    const auto* base = ref.GetObjectReference();
    if (!cell || !cell->GetbhkWorld() || !base) return {};
    constexpr float kAbove = 120.0F, kBelow = 200.0F, kKnee = 30.0F, kWaist = 60.0F;
    auto box = BoundsOf(*base);
    // The FURN bounds end at the bike. Its outboard wheel is on the fitted part.
    if (d.config->rider.sidecar && d.built) box.max.x = std::max(box.max.x, d.built->pathHi.x);
    const auto world = [&](Vec3 p) { return origin + basis.Apply(p); };
    const auto local = [&](Vec3 p) { return basis.ApplyInverse(p - origin); };
    const auto room = [&](Vec3 probe) -> std::optional<Vec3> {
        if ((outside || d.config->rider.sidecar) && !OffFootprint(box, probe)) return std::nullopt;
        const auto at = world(probe);
        const auto floor = ExitPick(*cell, at + kUp * kAbove, at - kUp * kBelow);
        if (!floor || floor->z > at.z + kKnee) return std::nullopt;
        // A pick that starts inside the hull misses it: under a vertibird's belly is no room.
        std::uint32_t over = 0;
        if (d.built && ExitPick(*cell, *floor + kUp * 10.0F, *floor + kUp * (box.max.z - box.min.z), &over) && over == d.built->body)
            return std::nullopt;
        const auto edge = NearestOnFootprint(box, probe);
        if ((probe - edge).Length() > 1.0F && ExitPick(*cell, world(edge + kUp * kWaist), world(probe + kUp * kWaist))) return std::nullopt;
        return local(*floor);
    };
    const auto navmesh = [&](Vec3 probe) -> std::optional<Vec3> {
        const auto at = NearestNavmesh(*cell, world(probe), kAbove, kBelow);
        return at ? std::optional{local(*at)} : std::nullopt;
    };
    auto place = ChooseExit(RiderSeat(d), box, room, navmesh);
    place.spot = world(place.spot);
    return place;
}

// A creature swimming with its rider.
bool Paddling(const Drive& d) { return d.walking && d.walking->walker.gait == mech::Gait::kSwim; }

// Out of a boat afloat: onto the nearest dock or shore in reach (ChooseDryLand for a standing rider), else into the
// water beside the hull (boat::WaterSide). A beached boat is left as any vehicle is (ExitSpot).
ExitPlace BoatExit(RE::TESObjectREFR& ref, const Basis& basis, Vec3 origin, const Drive& d)
{
    constexpr Box kRider{{-30, -30, 0}, {30, 30, 180}};
    auto* cell = ref.GetParentCell();
    const auto* base = ref.GetObjectReference();
    const auto water = cell && base ? WaterSurface(*cell, origin, WaterAbove(ConfigOf(&ref), BoundsOf(*base))) : std::nullopt;
    if (!water) return ExitSpot(ref, basis, origin, d);
    const float heading = Heading(basis.c1);
    if (const auto dry = DryLand(*cell, kRider, origin, heading, *water, boat::kExitReach)) return {ExitWay::kRing, *dry};
    return {ExitWay::kRing, origin + RotateZ(-heading).Apply(boat::WaterSide(BoundsOf(*base), RiderSeat(d), *water - origin.z))};
}

void Notify(const char* text)
{
    RE::SendHUDMessage::ShowHUDMessage(text, nullptr, true, true);
}

// A notice's subject: the name the player gave the vehicle (Rename), else `fallback`.
std::string Called(const RE::TESObjectREFR& ref, std::string_view fallback)
{
    return std::string(garage::ShownName(garage::CustomName(ref), fallback));
}

// --- Turret ---------------------------------------------------------------------------------------------
}

RE::NiPointer<RE::NiNode> LoadModel(const char* path)
{
    if (!path || !*path) return {};
    RE::BSModelDB::DBTraits::ArgsType args{};
    args.prepareAfterLoad = true;
    args.performProcess = true;
    args.loadTextures = true;
    RE::NiPointer<RE::NiNode> source;
    if (RE::BSModelDB::Demand(path, &source, args) != RE::BSResource::ErrorCode::kNone || !source) return {};
    RE::NiCloningProcess cloning{};
    cloning.copyType = RE::NiCloningProcess::CopyType::kCopyExact;
    cloning.scale = {1.0F, 1.0F, 1.0F};
    RE::NiPointer<RE::NiObject> copy{source->CreateClone(cloning)};
    // NiObject::Clone calls ProcessClone on the source after its virtual CreateClone.
    source->ProcessClone(cloning);
    return RE::NiPointer<RE::NiNode>(copy ? copy->IsNode() : nullptr);
}

void UpdateNode(RE::NiAVObject* node)
{
    RE::NiUpdateData update;
    node->Update(update);
}

std::optional<Vec3> NearestWater(RE::TESObjectCELL& cell, const Box& box, const Boat& b, Vec3 origin, const Basis& yaw, float reach);

namespace {
// --- Motion vectors (DrawnWorlds) ---
// The driven vehicle's and its rider's 3D, set by the player's update and read by the draw on the main thread.
std::mutex drawnLock;
std::vector<RE::NiPointer<RE::NiAVObject>> drawnRoots;
struct SeatedRoot {
    RE::NiPointer<RE::NiAVObject> body, vehicle;
    RE::NiTransform seat;
};
std::vector<SeatedRoot> drawnPassengers;
// The main thread's alone. shortcut: keyed by address, so a node freed and another made at its address before the next
// draw takes the old one's world as previous for one frame (vanilla gives a new node a wrong one too).
DrawnWorlds<RE::NiAVObject*, RE::NiTransform> drawnWorlds;
// The debug line's check, under drawnLock: the seat as placed (chassis root's frame) and, since the last line, the
// most the drawn rider (and in first person the view, level) was off it at a draw.
std::optional<Vec3> drawnSeat;
bool drawnFirstPerson = false;
// Whether the first-person hands are on the steering, under drawnLock.
bool drawnHolding = false;
float riderMiss = 0, viewMiss = 0;
// Under drawnLock, the first-person view against the drawn chassis since the last debug line, degrees: the least and most
// it was turned right of the nose (they part under a steady look when the view lags a turn), and the most its up leaned off;
// and how far the nose and the view pointed up at the last draw.
struct ViewTurn {
    float least = 360.0F, most = -360.0F, tilt = 0, nosePitch = 0, viewPitch = 0;
};
ViewTurn viewTurn;

void PublishDrawn(RE::PlayerCharacter& player)
{
    std::vector<RE::NiPointer<RE::NiAVObject>> roots;
    if (const auto seated = SeatedVehicle(player))
        for (auto* root : {seated->Get3D(), player.Get3D(false)})
            if (root) roots.emplace_back(root);
    const std::scoped_lock guard(drawnLock);
    drawnSeat = roots.size() == 2 && drive && !drive->standing ? std::optional{drive->seatOnRoot} : std::nullopt;
    drawnPassengers.clear();
    if (drawnSeat) {
        const auto remember = [&](const RE::ObjectRefHandle& handle, bool trailer) {
            const auto actor = handle.get();
            auto* vehicle = trailer && drive->trailer ? drive->trailer->collision->sceneObject : roots[0].get();
            if (auto* body = actor ? actor->Get3D(false) : nullptr; body && vehicle)
                drawnPassengers.push_back({body, vehicle, pose::solve::Into(vehicle->world, body->world)});
        };
        remember(player.GetHandle(), false);
        for (const auto& rider : drive->passengers) {
            if ((rider.idle || rider.powerBench) && !rider.hidden && rider.placed) remember(rider.actor, rider.cart);
        }
        for (const auto& gunner : drive->gunners) {
            if (!gunner.relieved) remember(gunner.actor, gunner.actor != drive->copilot && drive->config->gunners[gunner.index].onTrailer);
        }
    }
    drawnFirstPerson = FirstPerson();
    drawnHolding = drawnFirstPerson && drive && (drive->mine || (drive->built && drive->built->steering) || (drive->helm && drive->helm->steering));
    drawnRoots = std::move(roots);
}

// Main thread, at the draw: how far the rider's 3D root (and the first-person camera) is from the seat on the chassis.
void MeasureMiss(const std::vector<RE::NiPointer<RE::NiAVObject>>& roots, Vec3 seat, bool firstPerson)
{
    const auto& chassis = roots[0]->world;
    const Vec3 expected = ToVec(chassis.translate) + FromNi(chassis.rotate).Apply(seat);
    riderMiss = std::max(riderMiss, (ToVec(roots[1]->world.translate) - expected).Length());
    auto* camera = RE::PlayerCamera::GetSingleton();
    if (!firstPerson || !camera || !camera->cameraRoot) return;
    // The eye is straight over the placed player.
    const Vec3 off = ToVec(camera->cameraRoot->world.translate) - expected;
    viewMiss = std::max(viewMiss, Vec3{off.x, off.y, 0}.Length());
    const Basis view = FromNi(camera->cameraRoot->world.rotate), drawn = FromNi(chassis.rotate);
    const float turned = std::remainder(Heading(view.c1) - Heading(drawn.c1), 2.0F * kPi) / kDegToRad;
    viewTurn.least = std::min(viewTurn.least, turned);
    viewTurn.most = std::max(viewTurn.most, turned);
    viewTurn.tilt = std::max(viewTurn.tilt, std::acos(std::clamp(Dot(view.c2, drawn.c2), -1.0F, 1.0F)) / kDegToRad);
    viewTurn.nosePitch = std::asin(std::clamp(drawn.c1.z, -1.0F, 1.0F)) / kDegToRad;
    viewTurn.viewPitch = std::asin(std::clamp(view.c1.z, -1.0F, 1.0F)) / kDegToRad;
}

std::pair<float, float> TakeMisses()
{
    const std::scoped_lock guard(drawnLock);
    return {std::exchange(riderMiss, 0.0F), std::exchange(viewMiss, 0.0F)};
}

ViewTurn TakeViewTurn()
{
    const std::scoped_lock guard(drawnLock);
    return std::exchange(viewTurn, {});
}

void KeepDrawn(RE::NiAVObject& node)
{
    if (const auto* previous = drawnWorlds.Previous(&node, node.world)) node.previousWorld = *previous;
    if (auto* parent = node.IsNode())
        for (auto& child : parent->children)
            if (child) KeepDrawn(*child);
}

// Main::DrawWorld_And_UI: nothing updates the scene graph from here to the prepass that writes the motion vectors.
using DrawFn = std::uint64_t (*)(RE::Main*, bool);
DrawFn originalDraw = nullptr;

// The engine draws the first-person arms over the world, so the fingers behind a rim show in front of it and the hand
// looks beside the steering it holds. This graph variable (its own, read by the draw) has the world hide them.
void HideArmsBehindWorld(bool holding)
{
    static bool hidden = false;
    auto* player = RE::PlayerCharacter::GetSingleton();
    // The raised Pip-Boy would go through the dash.
    const bool want = holding && !fusionui::fo4::menurefs::IsOpen("PipboyMenu");
    if (!player || (!holding && !hidden)) return;
    // Every frame, the Pip-Boy's off too: the furniture's behavior graph may set it.
    const bool set = player->SetGraphVariableBool("bRenderFirstPersonInWorld", want);
    if (set && want != hidden) spdlog::info("vehicles: the world {} the first-person arms", want ? "hides" : "no longer hides");
    if (set) hidden = want;
}

void LogCrossingFrame();

std::uint64_t Draw(RE::Main* main, bool background)
{
    std::vector<RE::NiPointer<RE::NiAVObject>> roots;
    std::vector<SeatedRoot> seated;
    bool holding = false;
    {
        const std::scoped_lock guard(drawnLock);
        roots = drawnRoots;
        holding = drawnHolding;
        if (drawnSeat) MeasureMiss(roots, *drawnSeat, drawnFirstPerson);
        if (!drawnPassengers.empty() && FreeCameraUp()) seated = drawnPassengers;
    }
    // Between the player's last update and a freeze the vehicle still rolls on, and NPC controllers drop to the road.
    for (const auto& [body, vehicle, seat] : seated) {
        const auto at = pose::solve::OutOf(vehicle->world, seat);
        body->local = body->parent ? pose::solve::Into(body->parent->world, at) : at;
        UpdateNode(body.get());
    }
    HideArmsBehindWorld(holding);
    LogCrossingFrame();
    if (auto* player = RE::PlayerCharacter::GetSingleton()) pose::LogWorn(*player);
    for (const auto& root : roots) KeepDrawn(*root);
    drawnWorlds.Drawn();
    return originalDraw(main, background);
}

// The turret model under the vehicle's TurretBase (the NIF root when the conversion lost it), at its VCTT mount,
// with the bones the plugin turns. Made once per loaded 3D; found again by name.
std::optional<TurretRig> EnsureTurret(RE::TESObjectREFR& ref, const Config& config, const Assets& forms)
{
    auto* root = ref.Get3D();
    if (!root) return std::nullopt;
    const auto rigOf = [&](RE::NiNode* mount) {
        const auto find = [&](const std::string& name, RE::NiAVObject* otherwise) {
            auto* found = name.empty() ? nullptr : mount->GetObjectByName(RE::BSFixedString(name));
            return RE::NiPointer<RE::NiAVObject>(found ? found : otherwise);
        };
        const auto yaw = find(kTurretYawBone, mount);
        const auto pitch = find(kTurretPitchBone, yaw.get());
        const Vec3 pivot = FromNi(root->world.rotate).ApplyInverse(ToVec(yaw->world.translate) - ToVec(root->world.translate));
        return TurretRig{RE::NiPointer<RE::NiNode>(mount), yaw, pitch, find(config.turret.muzzleNode, find("ProjectileNode", pitch.get()).get()), pivot};
    };
    // A model with its own turret (the tank's barrels are muzzles on it) needs no gun to bring one.
    if (auto* existing = root->GetObjectByName(RE::BSFixedString(kTurretNode)); existing && existing->IsNode()) return rigOf(existing->IsNode());
    const auto turretGun = std::ranges::find_if(forms.guns, [](const Gun& gun) { return gun.config.muzzles.empty(); });
    if (turretGun == forms.guns.end() && config.turret.model.empty()) return std::nullopt;
    auto* base = root->GetObjectByName(RE::BSFixedString("TurretBase"));
    auto* parent = base && base->IsNode() ? base->IsNode() : root->IsNode();
    if (!parent) return std::nullopt;
    std::string path = config.turret.model;
    if (path.empty() && turretGun != forms.guns.end())
        if (const char* model = turretGun->form->GetModel()) path = model;
    auto mount = LoadModel(path.c_str());
    if (!mount) {
        spdlog::warn("vehicles: {}: turret model '{}' did not load; the weapon fires from the turret mount", config.editorId, path);
        mount = RE::NiPointer<RE::NiNode>(new RE::NiNode(0));
    }
    // VCTT's three angles are clockwise turns about the mount node's X, then Y, then Z. On the REV-8 (90, 90, 0
    // under a TurretBase whose axes are forward, up, right) that stands the model upright facing forward and puts
    // its base bone, 0.37 m under the model origin, on TurretBase.
    // shortcut: the Z turn's place in the order is unread (the REV-8's is 0); check it on a vehicle that has one.
    const auto& t = config.turret;
    mount->name = kTurretNode;
    mount->local.translate = ToNi(t.offset);
    mount->local.rotate = ToNi(Compose(RotateZ(-t.rollDeg * kDegToRad), Compose(RotateY(-t.yawDeg * kDegToRad), RotateX(-t.pitchDeg * kDegToRad))));
    mount->local.scale = t.scale;
    parent->AttachChild(mount.get(), true);
    UpdateNode(mount.get());
    const auto rig = rigOf(mount.get());
    spdlog::info("vehicles: {} turret attached under {} (turns on {}, tilts on {})", config.editorId, parent->name.c_str(), rig.yaw->name.c_str(),
        rig.pitch->name.c_str());
    return rig;
}

void Turn(RE::NiAVObject& node, const Basis& world)
{
    if (!node.parent) return;
    const Basis parent = FromNi(node.parent->world.rotate);
    node.local.rotate = ToNi(Basis{parent.ApplyInverse(world.c0), parent.ApplyInverse(world.c1), parent.ApplyInverse(world.c2)});
    UpdateNode(&node);
}

// The base bone follows the chassis-relative yaw and the head bone adds the pitch, so the head's +Y is the aim.
void PoseTurret(const TurretRig& rig, const Basis& chassis, Aim aim)
{
    const Basis yawed = Compose(chassis, RotateZ(-aim.yaw)), aimed = Compose(yawed, RotateX(aim.pitch));
    Turn(*rig.yaw, rig.pitch == rig.yaw ? aimed : yawed);
    if (rig.pitch != rig.yaw) Turn(*rig.pitch, aimed);
}

// The turret's fire sound: a one-shot plays per shot. A loop (the APC's turret burst, a vanilla auto-weapon sound)
// starts with the first shot and plays until the burst ends (UpdateTurret), as a loop started per shot never stops.
void FireSound(auto& shooter, RE::BGSSoundDescriptorForm* sound, RE::NiAVObject& muzzle, const RE::NiPoint3& at, bool ridden)
{
    if (!Loops(sound)) return PlaySoundAt(sound, at, ridden);
    if (!shooter.fireLoop) shooter.fireLoop = StartSound(sound, &muzzle, ridden);
}

void StopFireLoop(auto& shooter)
{
    if (shooter.fireLoop) shooter.fireLoop->Stop();
    shooter.fireLoop.reset();
    EndEffects(shooter.streams);
}

RE::NiAVObject* Find(RE::TESObjectREFR& ref, const std::string& name)
{
    auto* root = ref.Get3D();
    return root && !name.empty() ? root->GetObjectByName(RE::BSFixedString(name)) : nullptr;
}

// On every muzzle, though they fire in turn, until the burst ends (StopFireLoop).
void ShowStreams(auto& shooter, RE::TESObjectREFR& ref, const Gun& gun)
{
    if (!gun.stream || !shooter.streams.empty()) return;
    for (const auto& muzzle : gun.config.muzzles)
        if (auto* node = Find(ref, muzzle.node))
            if (auto* effect = ref.ApplyArtObject(gun.stream, -1.0F, nullptr, false, false, node)) shooter.streams.push_back(effect);
}

Drive::Recoil& RecoilOf(Drive& d, const RE::NiAVObject& node)
{
    // First seen at rest: nothing moves a barrel before it fires.
    return d.recoils.try_emplace(node.name.c_str(), Drive::Recoil{node.local.translate}).first->second;
}

// Vanilla cannon projectiles flash a machine gun's muzzle model for 0.05 s, about a frame at 30 fps.
constexpr float kMinFlashSeconds = 0.1F;

// The projectile's muzzle flash on the barrel that fired, for its flash time.
// shortcut: no flash light (the PROJ's muzzleFlashLight); add one if the flash looks flat at night.
void Flash(Drive& d, const RE::BGSProjectile& projectile, RE::NiAVObject& muzzle)
{
    auto* parent = muzzle.IsNode();
    if (!parent || !(projectile.data.flags & static_cast<std::uint32_t>(RE::BGSProjectile::BGSProjectileFlags::kMuzzleFlash))) return;
    auto flash = LoadModel(projectile.muzzleFlashModel.GetModel());
    if (!flash) return;
    parent->AttachChild(flash.get(), true);
    UpdateNode(flash.get());
    d.flashes.emplace_back(std::move(flash), std::max(projectile.data.muzzleFlashDuration, kMinFlashSeconds));
}

using SpawnMuzzleFlashFn = void (*)(RE::TESObjectREFR*, RE::Projectile*);
SpawnMuzzleFlashFn originalSpawnMuzzleFlash = nullptr;
// Written each frame on the main thread; a projectile's 3D can load elsewhere.
std::atomic<bool> playerDrives{false};

// A vehicle's guns fire as the player, so the engine's own flash for each shot goes off at the player's holstered
// weapon, in the right hand; Flash shows it at the gun instead.
void SpawnMuzzleFlash(RE::TESObjectREFR* shooter, RE::Projectile* projectile)
{
    if (shooter && shooter == RE::PlayerCharacter::GetSingleton() && playerDrives.load(std::memory_order_relaxed)) return;
    originalSpawnMuzzleFlash(shooter, projectile);
}

void RemoveFlashes(Drive& d, float delta)
{
    std::erase_if(d.flashes, [delta](auto& flash) {
        if ((flash.second -= delta) > 0.0F) return false;
        if (auto* parent = flash.first->parent) parent->DetachChild(flash.first.get());
        return true;
    });
}

// Every gun's recoiling barrels, `delta` on: back as one fires, then home.
void PoseRecoils(Drive& d, RE::TESObjectREFR& ref, float delta)
{
    for (const auto& gun : d.assets->guns)
        for (const auto& barrel : gun.config.muzzles) {
            auto* node = Find(ref, barrel.recoil);
            if (!node) continue;
            auto& recoil = RecoilOf(d, *node);
            recoil.sinceShot += delta;
            node->local.translate = recoil.rest - RE::NiPoint3(0, barrel.travel * RecoilShare(recoil.sinceShot), 0);
            UpdateNode(node);
        }
}

// Turns `gun`'s own swivels toward `target`; false: it has none.
bool AimHullGuns(Drive& d, RE::TESObjectREFR& ref, const Gun& gun, const Basis& chassis, Aim target, float delta)
{
    const auto& barrels = gun.config.muzzles;
    if (std::ranges::all_of(barrels, [](const Muzzle& barrel) { return barrel.aims.empty(); })) return false;
    d.hullAim = gunner::Step(d.hullAim, target, delta);
    const Basis level = Compose(chassis, RotateZ(-d.hullAim.at.yaw)), aimed = Compose(level, RotateX(d.hullAim.at.pitch));
    // Rings before guns: a gun may hang under its ring, and Turn reads the parent's world rotation.
    for (const auto& barrel : barrels)
        if (auto* node = Find(ref, barrel.slews.empty() && !barrel.aims.empty() ? std::string(kCupolaNode) : barrel.slews)) Turn(*node, level);
    for (const auto& barrel : barrels)
        if (auto* node = Find(ref, barrel.aims)) Turn(*node, aimed);
    return true;
}

void SpinBarrels(Drive& d, RE::TESObjectREFR& ref, const Gun& gun, float delta)
{
    d.barrelSpin = std::remainder(d.barrelSpin + gunner::kSpinPerSecond * delta, 2.0F * kPi);
    for (const auto& barrel : gun.config.muzzles)
        if (auto* node = Find(ref, barrel.spins)) {
            node->local.rotate = ToNi(RotateY(d.barrelSpin));
            UpdateNode(node);
        }
}

// `from`: where the shot starts; none = just past the muzzle.
RE::ObjectRefHandle FireGun(Drive& d, RE::Actor& shooter, RE::TESObjectREFR& ref, const Gun& gun, RE::NiAVObject& muzzle, Vec3 direction,
    std::optional<float> speed = std::nullopt, std::optional<Vec3> from = std::nullopt)
{
    auto& data = gun.form->weaponData;
    auto& meter = d.power[d.weaponIndex];
    // A gun's shell (a missile's warhead goes off in UpdateMissiles): its own round in place of the gun's.
    const auto* shell = !gun.config.lob && d.warhead < gun.config.warheads.size() ? &gun.config.warheads[d.warhead] : nullptr;
    auto* round = shell ? gun.rounds[d.warhead] : nullptr;
    auto* projectile = round ? RE::TESObjectWEAP::GetProjectile(round, round->weaponData.ammo, &round->weaponData) : ProjectileOf(gun);
    // A broadside's guns keep the ripple's time (GunsDue), several in one frame at a low frame rate.
    const float interval = gun.config.broadside ? 0.0F : std::max(0.1F, gun.config.shotSeconds > 0 ? gun.config.shotSeconds : data.attackDelaySec);
    if (!projectile || !meter.TryFire(gun.config, interval, shooter.IsPlayerRef() && GodMode(), d.nextMuzzle)) return {};
    d.shotInterval = meter.cooldown;
    if (const auto& barrels = gun.config.muzzles; !barrels.empty()) {
        if (auto* recoil = Find(ref, barrels[d.nextMuzzle % barrels.size()].recoil)) RecoilOf(d, *recoil).sinceShot = 0;
        ++d.nextMuzzle;
    }
    // Past the muzzle, so the shot clears the rover's own collision.
    const Vec3 origin = from ? *from : ToVec(muzzle.world.translate) + direction * 30.0F;
    if (shell && shell->speedScale != 1.0F && !speed) speed = projectile->data.speed * shell->speedScale;
    const auto fired = gunfire::Launch(round ? *round : *gun.form, *projectile, shooter, ref.GetParentCell(), origin, direction, speed);
    if (gun.config.guidedTurnDegPerS && fired) d.guided.emplace_back(fired, *gun.config.guidedTurnDegPerS * kDegToRad);
    // shortcut: assumes the engine reads a shot's explosion and damage at impact, not only at launch; not seen in game yet.
    if (const auto shot = fired.get(); auto* p = shell && shot ? shot->As<RE::Projectile>() : nullptr) {
        if (auto* blast = gun.warheads[d.warhead]) p->explosion = blast;
        if (shell->hitDamage > 0) p->damage = shell->hitDamage;
    }
    if (const auto& own = shell && shell->penetration ? shell->penetration : gun.config.penetration) armor::Tag(fired, *own);
    Flash(d, *projectile, muzzle);
    spdlog::debug("vehicles: {} charge {:.2f}", d.weaponIndex, meter.charge);
    if (gun.config.lob && Ridden(d) && gun.fireSound && !Loops(gun.fireSound)) {
        // The chase camera is up to 10,000 units behind the hatch. The projectile carries the separate spatial roar.
        if (fired) d.launchSound = StartSound(gun.fireSound, nullptr, true);
    } else {
        FireSound(d, gun.fireSound ? gun.fireSound : data.attackSound, muzzle, ToNi(origin), Ridden(d));
    }
    ShowStreams(d, ref, gun);
    return fired;
}

// The node `gun` fires its next shot from: the turret's muzzle, or its own muzzles in turn.
RE::NiAVObject* MuzzleOf(const Drive& d, RE::TESObjectREFR& ref, const Gun& gun)
{
    const auto& barrels = gun.config.muzzles;
    if (barrels.empty()) return d.turret ? d.turret->muzzle.get() : nullptr;
    return Find(ref, barrels[d.nextMuzzle % barrels.size()].node);
}

float ShotSeconds(const Gun& gun) { return gun.config.shotSeconds > 0 ? gun.config.shotSeconds : gun.form->weaponData.attackDelaySec; }

reticle::Style StyleOf(const Gun& gun) { return reticle::StyleOf(gun.config, ShotSeconds(gun)); }

// The middle of the gun's barrels: aimed and sighted from there, the guns and the reticle hold still while the barrels take turns.
Vec3 BarrelsMiddle(RE::TESObjectREFR& ref, const Gun& gun, Vec3 fallback)
{
    Vec3 sum{};
    int found = 0;
    for (const auto& barrel : gun.config.muzzles)
        if (const auto* node = Find(ref, barrel.node)) {
            sum = sum + ToVec(node->world.translate);
            ++found;
        }
    return found ? sum * (1.0F / static_cast<float>(found)) : fallback;
}

bool Under(const RE::NiAVObject* node, const RE::NiAVObject* ancestor)
{
    for (; node; node = node->parent)
        if (node == ancestor) return true;
    return false;
}

void SetSlowMotion(Drive& d, bool on)
{
    if (on == d.slowMotion) return;
    d.slowMotion = on;
    if (auto* timer = RE::BSTimer::GetSingleton()) timer->SetGlobalTimeMultiplier(on ? kAimTimeScale : 1.0F, true);
}

// ADS: narrower FOV and Starfield's slowed time, paid in Action Points (Starfield pays oxygen) until they run out.
void UpdateAiming(Drive& d, RE::PlayerCharacter& player, float delta)
{
    if (!d.aiming) return SetSlowMotion(d, false);
    const auto& ap = *RE::ActorValue::GetSingleton()->actionPoints;
    const float current = player.GetActorValue(ap);
    if (current <= 0.0F) return SetSlowMotion(d, false);
    SetSlowMotion(d, true);
    if (player.IsGodMode()) return;
    // The game delta is already slowed; the drain runs on real seconds.
    const float drain = AimActionPointDrain(delta / kAimTimeScale, player.GetPermanentActorValue(ap));
    player.ModActorValue(RE::ACTOR_VALUE_MODIFIER::kDamage, ap, -std::min(current, drain));
}

// Ends a shot's `path` where it first meets statics, terrain, ground, trees, props, actors or the water (keyframed bodies
// left out: the driven ship's own hull is one).
void CutPath(RE::TESObjectCELL& cell, std::vector<Vec3>& path)
{
    std::uint64_t layers = 0;
    for (const auto layer : {RE::COL_LAYER::kStatic, RE::COL_LAYER::kTerrain, RE::COL_LAYER::kGround, RE::COL_LAYER::kTrees, RE::COL_LAYER::kProps,
             RE::COL_LAYER::kBiped, RE::COL_LAYER::kCharController})
        layers |= 1ULL << std::to_underlying(layer);
    for (std::size_t i = 1; i < path.size(); ++i) {
        const Vec3 from = path[i - 1], to = path[i];
        auto end = PickOn(cell, from, to, layers);
        if (to.z < from.z)
            if (const auto water = WaterSurface(cell, to, from.z - to.z, 0.0F); water && (!end || *water > end->z))
                end = from + (to - from) * ((from.z - *water) / (from.z - to.z));
        if (end) {
            path[i] = *end;
            path.resize(i + 1);
            break;
        }
    }
}

// Turns tube `i`'s lid to how far its hatch is open.
void PoseHatch(Drive& d, RE::TESObjectREFR& ref, const Gun& gun, std::size_t i)
{
    auto* lid = Find(ref, gun.config.muzzles[i].hatch);
    if (!lid) return;
    auto& tube = d.tubes[i];
    // First seen at rest, as a recoiling barrel.
    if (!tube.rest) tube.rest = FromNi(lid->local.rotate);
    lid->local.rotate = ToNi(Compose(AxisRotation(kRight, missile::HatchAngle(tube.hatch.open)), *tube.rest));
    UpdateNode(lid);
}

void ShutHatches(Drive& d)
{
    d.launching.reset();
    const auto ref = d.handle.get();
    for (const auto& gun : d.assets->guns)
        for (std::size_t i = 0; gun.config.lob && ref && i < d.tubes.size(); ++i) {
            d.tubes[i].hatch = {};
            PoseHatch(d, *ref, gun, i);
        }
}

// A submarine's missiles in the air: they fly on whatever becomes of the drive, a reload ends their steering.
struct Missile {
    RE::ObjectRefHandle handle;
    missile::Flight flight;
    float water = 0;
    RE::TESWorldSpace* world = nullptr;
    Vec3 at;
    RE::BGSExplosion* warhead = nullptr;
    float age = 0;
    RE::NiPointer<RE::NiNode> flame;
    // Its drawn model and what that hangs under, kept for when the engine takes the projectile away.
    RE::NiPointer<RE::NiAVObject> body;
    RE::NiPointer<RE::NiNode> scene;
};
std::vector<Missile> missiles;

// A missile going off at `at`, the player's doing. The Fat Man's cloud is drawn from one side only (its -Y), so it is turned to the
// camera, which the projectile's own explosion cannot be.
void Blast(const Missile& m, Vec3 at, RE::Projectile* shot)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* cell = player ? player->GetParentCell() : nullptr;
    if (!m.warhead || !cell || cell->worldSpace != m.world) return;
    gunfire::Explode(*m.warhead, *cell, player, shot, at, RotateZ(-Heading(at - gunfire::CameraPoint(0.0F))));
    spdlog::info("vehicles: a missile went off {:.0f} from the player, {} s out", (at - ToVec(player->data.location)).Length(), int(m.age));
}

void DropBody(Missile& m)
{
    if (m.body && m.scene && m.body->parent == m.scene.get()) m.scene->DetachChild(m.body.get());
}

// The height a missile comes down at round `at`: the water's, or the land's highest there, which is known past the loaded
// cells too.
float LandingHeight(const RE::TESObjectCELL& cell, Vec3 at, float water)
{
    static REL::Relocation<bool (*)(const RE::TESWorldSpace*, const RE::NiPoint3&, float&)> maxHeight{ids::WorldMaxHeightAt};
    float land = water;
    if (cell.worldSpace) maxHeight(cell.worldSpace, ToNi(at), land);
    return std::max(land, water);
}

// The missile's flame and smoke bursting out of its hatch; it harms and pushes nothing.
void LaunchBurst(RE::TESObjectREFR& ref, Vec3 at)
{
    static auto* const burst = fusionframework::forms::LookupForm<RE::BGSExplosion>(0x000C7F, "B21_Vehicles.esp");
    Place(burst, ref, at, {});
}

// Keeps each missile on its way (FlightVelocity), its nose along it and its exhaust burning: the PROJ has no gravity, and the
// engine moves one by its velocity and turns it only as gravity bends it (Projectile::Move, ApplyGravity). Hit, it is the
// engine's. One whose body leaves the physics world, about the loaded cells, the engine kills in the air
// (Projectile::HavokDetached): from there its model flies on by itself.
void SteerMissiles(float delta)
{
    const auto flyOn = [delta](Missile& m) {
        auto* player = RE::PlayerCharacter::GetSingleton();
        auto* cell = player ? player->GetParentCell() : nullptr;
        if (!cell || cell->worldSpace != m.world) return false;
        m.age += delta;
        const Vec3 velocity = missile::FlightVelocity(m.flight, m.age, m.at), next = m.at + velocity * delta;
        const auto hit = gunfire::Pick(cell, m.at, next, false);
        m.at = hit ? m.at + (next - m.at) * *hit : next;
        if (hit || missile::GoesOff(m.flight, m.age, OverLoadedGround(*cell, m.at), m.at.z, m.water)) {
            Blast(m, m.at, nullptr);
            return false;
        }
        if (!m.body || !m.scene) return true;
        // Again if the engine's own removal of it comes frames later.
        if (m.body->parent != m.scene.get()) m.scene->AttachChild(m.body.get(), true);
        m.body->SetAppCulled(false);
        m.body->local.translate = ToNi(m.at);
        m.body->local.rotate = ToNi(missile::FlightAxes(m.flight, velocity));
        if (m.flame) RunFlameControllers(*m.flame, m.age);
        UpdateNode(m.body.get());
        return true;
    };
    static const JetFlames kExhaust{"Effects\\Rocket01Projectile.nif", "RocketFire01"};
    // Warhead01.nif's tail, and the flame as wide as it.
    constexpr Vec3 kTail{0, -394, 0};
    constexpr float kFlameSize = 30.0F;
    std::erase_if(missiles, [&](Missile& m) {
        const auto ref = m.handle.get();
        auto* shot = ref ? ref->As<RE::Projectile>() : nullptr;
        if (!shot || shot->IsDeleted()) {
            if (shot && !shot->impacts.empty()) {
                Blast(m, ToVec(shot->impacts[0].location), nullptr);
                return true;
            }
            if (flyOn(m)) return false;
            DropBody(m);
            return true;
        }
        m.age += delta;
        const bool hit = !shot->impacts.empty();
        m.at = ToVec(hit ? shot->impacts[0].location : shot->data.location);
        const auto* cell = shot->GetParentCell();
        if (hit || missile::GoesOff(m.flight, m.age, cell && OverLoadedGround(*cell, m.at), m.at.z, m.water)) {
            Blast(m, m.at, shot);
            shot->sndHandle.Stop();
            // MissileProjectile::UpdateImpl removes one past its range.
            shot->range = 0;
            return true;
        }
        const Vec3 velocity = missile::FlightVelocity(m.flight, m.age, ToVec(shot->data.location));
        shot->velocity = ToNi(velocity);
        const Basis axes = missile::FlightAxes(m.flight, velocity);
        shot->SetAngleOnReference(ToNi(RefAngles(axes)));
        auto* root = shot->Get3D();
        if (!root) return false;
        m.body.reset(root);
        m.scene.reset(root->parent);
        root->local.rotate = ToNi(axes);
        if (auto* node = root->IsNode(); node && !m.flame) {
            m.flame = JetFlame(kExhaust, kTail);
            if (m.flame) {
                m.flame->local.scale = kFlameSize;
                m.flame->SetAppCulled(false);
                node->AttachChild(m.flame.get(), true);
            }
        }
        if (m.flame) RunFlameControllers(*m.flame, m.age);
        UpdateNode(root);
        return false;
    });
}

// Missiles out of upright tubes (MissileRules.h): fire opens the next tube's hatch, holding the aim opens it ahead, and
// the missile leaves once it is open. It comes down on what the view is on (LobTarget), and the arc shows where while the
// aim is held. On the surface only.
void UpdateLob(Drive& d, RE::PlayerCharacter& player, RE::TESObjectREFR& ref, const Gun& gun, const Basis& chassis, float delta)
{
    // The arc (not a reticle) shows where it comes down.
    d.aimPoint.reset();
    const auto& muzzles = gun.config.muzzles;
    const auto* projectile = ProjectileOf(gun);
    auto* base = ref.GetObjectReference();
    auto* cell = ref.GetParentCell();
    if (!projectile || !base || !cell || muzzles.empty()) return;
    d.tubes.resize(muzzles.size());
    const bool loaded = GodMode() || ammo::Loaded(d.power[d.weaponIndex].charge, ammo::Capacity(gun.config)) > 0;
    const bool surfaced = !Dived(d);
    if (std::exchange(d.broadsideAsked, false) && loaded && !d.launching) {
        if (surfaced) d.launching = d.nextMuzzle % muzzles.size();
        else Notify(i18n::Text("Surface to fire.").c_str());
    }
    if (!surfaced || !loaded) d.launching.reset();
    const std::size_t next = d.launching.value_or(d.nextMuzzle % muzzles.size());
    for (std::size_t i = 0; i < d.tubes.size(); ++i) {
        auto& hatch = d.tubes[i].hatch;
        const auto before = hatch;
        if (!surfaced) hatch.hold = 0;
        hatch = missile::StepHatch(hatch, surfaced && i == next && (d.launching || (d.aiming && loaded)), delta);
        if (hatch.open == before.open) continue;
        if (before.open == 0.0F) PlayOnce(d, "hatch_open", Find(ref, muzzles[i].hatch));
        if (before.open == 1.0F) PlayOnce(d, "hatch_close", Find(ref, muzzles[i].hatch));
        PoseHatch(d, ref, gun, i);
    }
    auto* muzzle = Find(ref, muzzles[next].node);
    if (!muzzle || !surfaced) return trajectory::Hide();
    const Vec3 from = ToVec(muzzle->world.translate), origin = ToVec(ref.data.location);
    const Vec3 eye = gunfire::CameraPoint(0.0F), view = gunfire::CameraPoint(1.0F) - eye;
    const Basis yaw = RotateZ(-Heading(chassis.c1));
    const float water = d.waterZ.value_or(origin.z);
    // Near, the land is what a ray meets: the height known past the loaded cells is the highest of 2048 square.
    constexpr float kNear = 8192.0F;
    const Box box = BoundsOf(*base);
    Vec3 seen = missile::SeenAt(eye, view, [&](Vec3 at) { return (at - origin).Length() < kNear ? water : LandingHeight(*cell, at, water); });
    // From past the submarine itself: no missile comes down nearer.
    const Vec3 past = eye + view * ((from - eye).Length() + (box.max - box.min).Length() * 0.5F);
    if (Dot(seen - past, view) > 0)
        if (const auto hit = gunfire::Pick(cell, past, seen, false)) seen = past + (seen - past) * *hit;
    Vec3 target = origin + yaw.Apply(missile::LobTarget(box, yaw.ApplyInverse(from - origin), yaw.ApplyInverse(view), yaw.ApplyInverse(seen - origin), 0,
        yaw.ApplyInverse(d.haveVelocity ? d.lastVelocity * kHavokToGame : Vec3{})));
    target.z = LandingHeight(*cell, target, water);
    const auto flight = missile::FlightTo(from, target);
    std::vector<Vec3> path;
    if (d.aiming && loaded) {
        constexpr int kPoints = 90;
        for (int i = 0; i <= kPoints; ++i) path.push_back(missile::FlightAt(flight, flight.seconds * float(i) / float(kPoints)));
        // On down to what is there: the height it flies to is the highest round the place.
        const float under = target.z - 3000.0F;
        path.push_back({target.x, target.y, under});
        CutPath(*cell, path);
        if (path.back().z == under) path.pop_back();
    }
    auto* warhead = d.warhead < gun.warheads.size() ? gun.warheads[d.warhead] : nullptr;
    trajectory::Show(cell, path, warhead ? warhead->data.outerRadius : missile::kBlastReach);
    if (d.launching && d.tubes[next].hatch.open >= 1.0F) {
        // FireGun fires, and steps past, nextMuzzle's.
        d.nextMuzzle = next;
        if (auto shot = FireGun(d, player, ref, gun, *muzzle, kUp, missile::FlightVelocity(flight, 0, from).Length(), from)) {
            missiles.push_back({std::move(shot), flight, water, cell->worldSpace, from, warhead});
            LaunchBurst(ref, from);
        }
        d.tubes[next].hatch.hold = missile::kHatchHold;
        d.launching.reset();
    }
}

std::optional<std::size_t> BatteryOf(const std::vector<Gun>& guns, Side side)
{
    for (std::size_t i = 0; i < guns.size(); ++i)
        if (guns[i].config.broadside == side) return i;
    return std::nullopt;
}

// The gun the weapon switch steps to after `from`: a broadside is the view's to pick, never the switch's.
std::optional<std::size_t> NextGun(const std::vector<Gun>& guns, std::size_t from)
{
    for (std::size_t step = 1; step <= guns.size(); ++step)
        if (const std::size_t i = (from + step) % guns.size(); !guns[i].config.broadside && !guns[i].config.hurled) return i;
    return std::nullopt;
}

// Each guided missile still in the air turns toward `to` at its rate (missile::SteerToward), facing its way.
// shortcut: assumes the engine moves a missile by the velocity set on it each frame, as Launch's speed does; not seen in game yet.
void SteerGuided(Drive& d, std::optional<Vec3> to, float delta)
{
    std::erase_if(d.guided, [&](const auto& shot) {
        const auto ref = shot.first.get();
        auto* p = ref ? ref->As<RE::Projectile>() : nullptr;
        if (!p || p->IsDeleted()) return true;
        if (!to) return false;
        const Vec3 velocity = missile::SteerToward(ToVec(p->velocity), ToVec(p->data.location), *to, shot.second * delta);
        p->velocity = ToNi(velocity);
        if (const float speed = velocity.Length(); speed > 0) {
            p->data.angle.z = Heading(velocity);
            p->data.angle.x = -std::asin(std::clamp(velocity.z / speed, -1.0F, 1.0F));
        }
        return false;
    });
}

// The hook takes the trigger: on a vehicle with no guns always, else while the weapon switch is on it.
bool HookUp(const Drive& d) { return !d.config->hook.node.empty() && (d.assets->guns.empty() || d.hookSelected); }

// The selected gun's sight while it is up: the driver aims it in first person.
const Weapon::Sight* SightUp(Drive& d)
{
    if (!d.aiming || d.mine || d.assets->guns.empty() || HookUp(d) || !FirstPerson()) return nullptr;
    const auto& sight = d.assets->guns[d.weaponIndex].config.sight;
    if (sight && d.sightZoom <= 0) d.sightZoom = sight->zoomStart;
    return sight ? &*sight : nullptr;
}

void StepSight(Drive& d, bool in)
{
    if (const auto* sight = SightUp(d)) d.sightZoom = StepZoom(*sight, d.sightZoom, in);
}

// A view or station change can happen while aiming. Derive both zoom and the driver's adjustment from the original FOVs.
void UpdateFov(Drive& d)
{
    if (PipboyUp()) return RestoreFov(d);
    const float extra = DriverCamera(d).fov;
    if (!d.aiming && extra == 0) {
        if (d.savedWorldFov || (d.savedArmsFov && !FirstPerson())) RestoreFov(d);
        return;
    }
    auto* camera = RE::PlayerCamera::GetSingleton();
    if (!camera) return;
    if (!d.savedWorldFov) d.savedWorldFov = camera->worldFOV;
    if (!d.savedArmsFov) d.savedArmsFov = camera->firstPersonFOV;
    const float world = extra == 0 ? *d.savedWorldFov : std::clamp(*d.savedWorldFov + extra, 40.0F, 120.0F);
    const auto* sight = SightUp(d);
    const auto zoom = [&](float fov) {
        if (!d.aiming) return fov;
        return sight ? SightFov(fov, d.sightZoom) : fov * kAimFovScale;
    };
    camera->worldFOV = zoom(world);
    camera->firstPersonFOV = extra == 0 ? zoom(*d.savedArmsFov) : camera->worldFOV;
}

void SetAiming(Drive& d, bool on)
{
    if (std::exchange(d.aiming, on) != on) UpdateFov(d);
}

// The selected gun shows on the HUD and takes the trigger: a broadside only while it bears or ripples.
bool GunUp(const Drive& d)
{
    const auto side = d.assets->guns[d.weaponIndex].config.broadside;
    return !side || d.ripple || side == d.bearing;
}

// A ball of `side`'s battery fired at `elevation`: the projectile's speed along the gun, carrying the ship's velocity.
Vec3 BallVelocityOf(const Drive& d, const Basis& chassis, Side side, float elevation, const RE::BGSProjectile* projectile)
{
    const Vec3 ship = d.haveVelocity ? d.lastVelocity * kHavokToGame : Vec3{};
    return broadside::BallVelocity(broadside::GunDirection(chassis, side, elevation), projectile ? projectile->data.speed : 0.0F, ship);
}

// Where a ball from `muzzle` starts: beside its port, clear of the hull (BallStart).
Vec3 BallStartAt(const Drive& d, const Basis& chassis, Vec3 origin, const RE::NiAVObject& muzzle, Side side)
{
    const Vec3 port = chassis.ApplyInverse(ToVec(muzzle.world.translate) - origin);
    const float halfBeam = d.config->boat ? d.config->boat->halfBeam : std::abs(port.x);
    return broadside::BallStart(chassis, origin, port, side, halfBeam);
}

// The ripple's guns that are due fire in turn, bow to stern, each a ball from beside its port. A gun with no round left
// is passed.
void StepRipple(Drive& d, RE::PlayerCharacter& player, RE::TESObjectREFR& ref, const Basis& chassis, float delta)
{
    auto& r = *d.ripple;
    const Gun& gun = d.assets->guns[d.weaponIndex];
    const auto& ports = gun.config.muzzles;
    const auto* projectile = ProjectileOf(gun);
    auto* root = ref.Get3D();
    const Vec3 velocity = BallVelocityOf(d, chassis, r.side, r.elevation, projectile);
    const float speed = velocity.Length();
    if (!projectile || !root || ports.empty() || speed <= 0.0F) return d.ripple.reset();
    const Vec3 origin = ToVec(root->world.translate);
    for (const auto due = broadside::GunsDue(r.since, ports.size(), gun.config.rippleSeconds); r.fired < due; ++r.fired) {
        d.nextMuzzle = r.fired;
        auto* muzzle = MuzzleOf(d, ref, gun);
        if (!muzzle) continue;
        FireGun(d, player, ref, gun, *muzzle, velocity * (1.0F / speed), speed, BallStartAt(d, chassis, origin, *muzzle, r.side));
    }
    r.since += delta;
    if (r.fired >= ports.size()) d.ripple.reset();
}

// The aiming arc: a ball's path from the middle gun of `side`'s battery at the view's elevation, cut where it lands
// (CutPath). A 0.1 s step leaves the Broadsider ball's chord 1.2 units off its curve, well inside the tube.
std::vector<Vec3> ArcOf(const Drive& d, RE::TESObjectREFR& ref, const Basis& chassis, const Gun& gun, Side side)
{
    constexpr float kStep = 0.1F, kReach = 20000.0F;
    const auto& ports = gun.config.muzzles;
    const auto* projectile = ProjectileOf(gun);
    auto* root = ref.Get3D();
    auto* cell = ref.GetParentCell();
    auto* muzzle = ports.empty() ? nullptr : Find(ref, ports[ports.size() / 2].node);
    if (!projectile || !root || !cell || !muzzle) return {};
    auto path = broadside::BallPath(BallStartAt(d, chassis, ToVec(root->world.translate), *muzzle, side),
        BallVelocityOf(d, chassis, side, d.elevation, projectile), projectile->data.gravity * plane::kWorldGravity, kStep, kReach);
    CutPath(*cell, path);
    return path;
}

// A broadside (BroadsideRules.h): the view picks the side and the elevation, and fire starts a ripple of that side's
// loaded guns, which runs its course whatever the view does next. False when the selected gun is another kind.
bool UpdateBroadside(Drive& d, RE::PlayerCharacter& player, RE::TESObjectREFR& ref, const Basis& chassis, float delta)
{
    const auto& guns = d.assets->guns;
    const Vec3 view = gunfire::CameraPoint(1.0F) - gunfire::CameraPoint(0.0F);
    d.bearing = broadside::Bearing(chassis, view);
    d.elevation = broadside::Elevation(chassis, view);
    const auto battery = d.bearing ? BatteryOf(guns, *d.bearing) : std::nullopt;
    // Shown while the aim is held, as a grenade's while its key is.
    d.arc = battery && d.aiming ? ArcOf(d, ref, chassis, guns[*battery], *d.bearing) : std::vector<Vec3>{};
    trajectory::Show(ref.GetParentCell(), d.arc);
    if (std::exchange(d.broadsideAsked, false) && battery && !d.ripple &&
        (GodMode() || ammo::Loaded(d.power[*battery].charge, ammo::Capacity(guns[*battery].config)) > 0)) {
        d.ripple = Drive::Ripple{*d.bearing, 0.0F, 0, d.elevation};
        spdlog::info("vehicles: {} fires its {} broadside at {:.1f} degrees", d.config->editorId, *d.bearing == Side::kPort ? "port" : "starboard",
            d.elevation / kDegToRad);
    }
    if (d.ripple) d.weaponIndex = BatteryOf(guns, d.ripple->side).value_or(d.weaponIndex);
    else if (battery) d.weaponIndex = *battery;
    else if (guns[d.weaponIndex].config.broadside) d.weaponIndex = NextGun(guns, d.weaponIndex).value_or(d.weaponIndex);
    if (!guns[d.weaponIndex].config.broadside) return false;
    // The arc (not a reticle) shows where the balls fall.
    d.aimPoint.reset();
    if (d.ripple) StepRipple(d, player, ref, chassis, delta);
    if (!d.ripple) StopFireLoop(d);
    return true;
}

void UpdateMechGuns(Drive& d, RE::PlayerCharacter& player, RE::TESObjectREFR& ref, float delta);
void UpdateOwnGun(Drive& d, RE::PlayerCharacter& player, RE::TESObjectREFR& ref, const Basis& chassis, float delta);
bool Airborne(const Drive& d);

// Bombs on racks are shapes under their muzzles: each goes as it is dropped and is back with the round.
void ShowRacked(const Drive& d, RE::TESObjectREFR& ref, const Weapon& gun, float charge)
{
    const std::size_t racks = gun.muzzles.size(), left = GodMode() ? racks : static_cast<std::size_t>(ammo::Loaded(charge, ammo::Capacity(gun)));
    for (std::size_t i = 0; i < racks; ++i)
        if (auto* rack = Find(ref, gun.muzzles[i].node); rack && rack->IsNode())
            for (const auto& bomb : rack->IsNode()->children)
                if (bomb) bomb->SetAppCulled((i + racks - d.nextMuzzle % racks) % racks >= left);
}

void UpdateTurret(Drive& d, RE::PlayerCharacter& player, RE::TESObjectREFR& ref, const Basis& chassis, float delta)
{
    if (!d.turret || !d.turret->mount->parent) d.turret = EnsureTurret(ref, *d.config, *d.assets);
    d.reticleEdge.reset();
    const auto& guns = d.assets->guns;
    for (std::size_t i = 0; i < guns.size(); ++i) {
        if (auto* rounds = RoundsOf(guns[i])) ammo::Reload(ref, *guns[i].form, guns[i].slot, *rounds, guns[i].config, d.power[i], delta);
        else d.power[i].Step(delta, guns[i].config);
        if (guns[i].config.drop) ShowRacked(d, ref, guns[i].config, d.power[i].charge);
    }
    if (d.config->mech) return UpdateMechGuns(d, player, ref, delta);
    UpdateAiming(d, player, delta);
    if (d.mine) return UpdateOwnGun(d, player, ref, chassis, delta);
    // The barrel turns (at its own rate) to what the player aims at, where the camera's line meets the world, and fires
    // where it points; the reticle marks its line at that distance, so it settles on the screen's centre once the
    // turret has caught up. The chassis is keyframed, so keyframed bodies are left out of the sight line.
    const Vec3 pivot = d.turret ? ToVec(d.turret->muzzle->world.translate) : ToVec(ref.data.location);
    const Vec3 target = gunfire::SightPoint(ref.GetParentCell(), pivot, kAimRange, false);
    // A sight line that meets nothing ends kAimRange out: the missiles then fly on as they go.
    SteerGuided(d, (target - pivot).Length() < kAimRange - 1.0F ? std::optional(target) : std::nullopt, delta);
    const bool locked = turretLockOn && d.turretLocked;
    if (d.turret) {
        if (!locked) d.aim = StepAim(d.aim, AimAngles(chassis.ApplyInverse(target - ToVec(d.turret->muzzle->world.translate))), d.config->turret, delta);
        PoseTurret(*d.turret, chassis, d.aim.at);
    }
    d.cabYaw = d.turret && d.config->turret.carriesDriver ? d.aim.at.yaw : 0.0F;
    PoseRecoils(d, ref, delta);
    RemoveFlashes(d, delta);
    // The guns hold fire while the hook has the trigger.
    if (HookUp(d)) {
        StopFireLoop(d);
        return d.aimPoint.reset();
    }
    if (std::ranges::any_of(guns, [](const Gun& g) { return g.config.broadside.has_value(); }) && UpdateBroadside(d, player, ref, chassis, delta)) return;
    const Gun* gun = guns.empty() ? nullptr : &guns[d.weaponIndex];
    if (gun && gun->config.FromBay() && !d.config->bayDoors.parts.empty() && (!Airborne(d) || (d.built && !d.built->bayDoors.empty() && d.bay < 1.0F))) {
        StopFireLoop(d);
        return d.aimPoint.reset();
    }
    if (gun && gun->config.lob) return UpdateLob(d, player, ref, *gun, chassis, delta);
    auto* muzzle = gun ? MuzzleOf(d, ref, *gun) : nullptr;
    if (!muzzle) {
        StopFireLoop(d);
        return d.aimPoint.reset();
    }
    const Vec3 from = ToVec(muzzle->world.translate);
    if (gun->config.drop) {
        // A bomb leaves with the vehicle and falls; the reticle is where it lands, on the ground under the vehicle and
        // then under that point (one refinement: rising or falling ground between).
        constexpr float kSightDepth = 40000.0F;
        const Vec3 velocity = d.haveVelocity ? d.lastVelocity * kHavokToGame : Vec3{};
        const auto* projectile = ProjectileOf(*gun);
        const float g = projectile ? projectile->data.gravity * plane::kWorldGravity : plane::kWorldGravity;
        const auto groundUnder = [&](Vec3 at) {
            const auto hit = gunfire::Pick(ref.GetParentCell(), {at.x, at.y, from.z}, {at.x, at.y, from.z - kSightDepth}, false);
            return hit ? from.z - kSightDepth * *hit : from.z - kSightDepth;
        };
        const Vec3 first = plane::BombLanding(from, velocity, g, groundUnder(from));
        d.aimPoint = plane::BombLanding(from, velocity, g, groundUnder(first));
        const auto drop = plane::DropOf(velocity);
        if (d.fireDown) {
            FireGun(d, player, ref, *gun, *muzzle, drop.direction, drop.speed);
            if (d.power[d.weaponIndex].sinceShot == 0) d.sinceDrop = 0;
        }
        if (!FireLoopOn(d.fireDown, d.power[d.weaponIndex].sinceShot, d.shotInterval)) StopFireLoop(d);
        return;
    }
    // A hull gun shoots straight at the aim point while it is within its limits.
    const bool turns = gun->config.muzzles.empty() || (d.turret && Under(muzzle, d.turret->pitch.get()));
    const Vec3 middle = BarrelsMiddle(ref, *gun, from);
    const Aim wanted = AimAngles(chassis.ApplyInverse(target - middle));
    if (!locked) d.lockedHullAim.reset();
    else if (!d.lockedHullAim) d.lockedHullAim = HullGunAim(wanted, gun->config.arc);
    const Aim held = locked ? *d.lockedHullAim : HullGunAim(wanted, gun->config.arc);
    const bool swivels = AimHullGuns(d, ref, *gun, chassis, held, delta);
    const Vec3 shot = AimDirection(chassis, turns ? d.aim.at : swivels ? d.hullAim.at : held);
    // Past a gun's limits its line passes the target by: the reticle goes where that line meets the world.
    const bool reaches = locked ? false : turns ? TurretPitch(wanted.pitch, d.config->turret) == wanted.pitch : held.yaw == wanted.yaw && held.pitch == wanted.pitch;
    const float range = reaches ? (target - middle).Length() : kAimRange * gunfire::Pick(ref.GetParentCell(), middle, middle + shot * kAimRange, false).value_or(1.0F);
    d.aimPoint = middle + shot * range;
    // Each barrel shoots at the reticle, so a pair's rounds meet there.
    const Vec3 toAim = *d.aimPoint - from;
    const float toAimLength = toAim.Length();
    const Vec3 fired = reaches && toAimLength > 1.0F ? toAim * (1.0F / toAimLength) : shot;
    // Bloom: each shot strays within the cone the reticle shows, which firing, moving and turning the guns open.
    const auto spread = reticle::SpreadOf(StyleOf(*gun));
    static std::minstd_rand random{std::random_device{}()};
    std::uniform_real_distribution<float> unit(0.0F, 1.0F);
    if (d.fireDown) FireGun(d, player, ref, *gun, *muzzle, reticle::Stray(fired, reticle::ConeDeg(d.bloom, spread, d.aiming), unit(random), unit(random)));
    const float turnDegPerS = d.lastShot && delta > 0 ? std::acos(std::clamp(Dot(*d.lastShot, shot), -1.0F, 1.0F)) / kDegToRad / delta : 0.0F;
    d.lastShot = shot;
    const bool shotNow = d.fireDown && d.power[d.weaponIndex].sinceShot == 0;
    d.bloom = reticle::StepBloom(d.bloom, spread, shotNow, d.haveVelocity ? d.lastVelocity.Length() : 0.0F, turnDegPerS, delta);
    d.reticleEdge = *d.aimPoint + reticle::Square(shot) * (range * std::tan(reticle::ConeDeg(d.bloom, spread, d.aiming) * kDegToRad));
    if (FireLoopOn(d.fireDown, d.power[d.weaponIndex].sinceShot, d.shotInterval)) SpinBarrels(d, ref, *gun, delta);
    else StopFireLoop(d);
}

// The rider's own pistol on a vehicle with an open seat and no guns of its own (rider.gun): up while the trigger or
// the aim is held and ridegun::kHoldSeconds after, aimed where the camera looks; the reticle marks its aim.
// rideGunOn: [Vehicles] bMountedShooting.
bool rideGunOn = false;
void RiderGun(Drive& d, RE::PlayerCharacter& player, RE::TESObjectREFR& ref, const Basis& drawn, Vec3 origin, float delta)
{
    if (!rideGunOn || !RiderPistol(*d.config) || d.mine) return;
    d.gunHold = d.fireDown || d.aiming ? ridegun::kHoldSeconds : std::max(0.0F, d.gunHold - delta);
    const Basis cab = Compose(drawn, RotateZ(-d.cabYaw)), seated = Compose(cab, RotateZ(-d.seatHeading));
    const Vec3 from = origin + cab.Apply(d.seat);
    const auto target = d.gunHold > 0 ? std::optional{gunfire::SightPoint(ref.GetParentCell(), from, kAimRange, false)} : std::nullopt;
    d.aimPoint = ridegun::Raise(player, target, from, seated.c1, seated.c0, delta);
    d.gunAim = d.aimPoint ? std::optional{*d.aimPoint - origin} : std::nullopt;
}

// Suspension links follow their wheels' travel and steering (LinkRules.h); `shown` scales Havok's steering angle to
// the drawn one.
void UpdateLinks(const Built& b, const Basis& chassis, const Config& config, float shown)
{
    const auto& o = *b.objects;
    const auto lift = [&](std::size_t i) { return WheelLift(config.wheels[i], o.wheelsInfo[i].currentSuspensionLength, havok::RayCast(o), o.archStops[i], o.suspensionParams[i].length - config.wheels[i].suspensionLength) * kHavokToGame; };
    const auto steer = [&](std::size_t i) { return b.wheels[i].carried ? 0.0F : -o.steeringAngles[i] * shown; };
    // A two-wheeler's links and wheels hang under its lean node, so they aim in its lean, wheelie and whip too.
    const Basis aimed = b.lean ? Compose(chassis, Compose(FromNi(b.lean->local.rotate), Transposed(FromNi(b.leanRest.rotate)))) : chassis;
    for (const auto& l : b.links) {
        auto* parent = l.node->parent;
        if (!parent) continue;
        const auto& link = *l.link;
        const std::size_t w = link.wheels[0];
        const Basis parentAxes = FromNi(parent->world.rotate);
        const float parentScale = parent->world.scale != 0.0F ? parent->world.scale : 1.0F;
        RE::NiTransform local = l.rest;
        float extension = 0;
        if (link.kind == LinkKind::Axle) {
            // Turned in the chassis frame, carried into its own axes, and moved in its parent's.
            const float turn = steer(w);
            const Placed pose = link.wheels.size() == 2 ? AxlePose(l.centres[0], l.centres[1], lift(w), lift(link.wheels[1]), l.origin)
                                                        : Placed{RotateZ(turn), l.origin + kUp * lift(w)};
            local.rotate = ToNi(Compose(FromNi(l.rest.rotate), InAxes(l.axes, pose.rotation)));
            local.translate = l.rest.translate + ToNi(parentAxes.ApplyInverse(chassis.Apply(pose.origin - l.origin)) * (1.0F / parentScale));
        } else {
            // Aimed in its parent's axes, so a parent that moves (a link it hangs under) takes it along.
            const Vec3 to = l.target ? ToVec(l.target->world.translate) - (ToVec(parent->world.translate) + parentAxes.Apply(ToVec(l.rest.translate) * parentScale))
                                     : aimed.Apply(OnHub(l.attach, l.centres[0], lift(w), link.kind == LinkKind::Steer ? steer(w) : 0.0F) - l.origin);
            extension = to.Length() - l.reach;
            Basis pose = LookAt(FromNi(l.rest.rotate), l.along, parentAxes.ApplyInverse(to));
            if (!l.target && link.kind != LinkKind::Strut) pose = Compose(pose, Stretch(l.along, l.reach, extension));
            local.rotate = ToNi(pose);
        }
        l.node->local = local;
        if (l.rod) l.rod->local.translate = l.rodRest.translate + ToNi(l.rodAlong * extension);
        // shortcut: a stretch is a non-orthonormal local rotate (NiTransform has only a uniform scale); if the engine
        // draws that wrong, arms go rigid and springs need their coils cut into nodes of their own.
        if (l.spring) l.spring->local.rotate = ToNi(Compose(FromNi(l.springRest.rotate), Stretch(l.springAxis, l.springLength, extension)));
        UpdateNode(l.node.get());
    }
}

bool WheelDown(const Built& b, std::size_t i) { return b.objects->wheelsInfo[i].currentSuspensionLength < b.objects->suspensionParams[i].length - 1e-3F; }

// Wheels steer and spin about their own axes and ride the suspension, posed from the vehicle's wheel info. A
// monowheel's does not ride: its frame runs on its rim.
void UpdateWheels(Built& b, const Basis& chassis, const Config& config, const skid::Burnout& burnout = {}, float delta = 0)
{
    auto& o = *b.objects;
    const auto& physics = config.physics;
    const float shown = physics.shownSteeringAngleDeg > 0 && physics.maxSteeringAngleDeg > 0
        ? physics.shownSteeringAngleDeg / physics.maxSteeringAngleDeg : 1.0F;
    for (std::size_t i = 0; i < b.wheels.size(); ++i) {
        auto& w = b.wheels[i];
        auto& info = o.wheelsInfo[i];
        // Havok turns a wheel with the speed over the ground even with nothing under it, so an aircraft's would spin in flight.
        if ((config.plane || config.rotor) && !WheelDown(b, i)) info.spinAngle = w.spinAngle;
        if (burnout.revs > 0 && config.wheels[i].axle == burnout.axle && config.wheels[i].driven && WheelDown(b, i))
            info.spinAngle += burnout.Slip(physics) * delta / config.wheels[i].radius;
        w.spinAngle = info.spinAngle;
        const float travel = w.onLink || b.swing ? 0.0F : WheelLift(config.wheels[i], info.currentSuspensionLength, havok::RayCast(o), o.archStops[i], o.suspensionParams[i].length - config.wheels[i].suspensionLength);
        // The turn is made in the chassis frame and carried into the node's own axes. Havok's spin angle rises driving
        // forward (hknpVehicleInstance::applyResultsToWheelInfo adds the chassis' forward speed over the ground / the
        // radius), so the wheel turns by its negative about the axle (+X), which takes the top of the wheel forward.
        // Havok steers about the suspension direction (-Z), so a positive angle turns right.
        const Basis turn = Compose(RotateZ(w.carried || w.onLink ? 0.0F : -o.steeringAngles[i] * shown), RotateX(-info.spinAngle));
        RE::NiTransform local = w.rest;
        local.rotate = ToNi(Compose(FromNi(w.rest.rotate), InAxes(w.axes, turn)));
        if (auto* parent = w.node->parent) {
            const auto lift = FromNi(parent->world.rotate).ApplyInverse(chassis.Apply(kUp) * (travel * kHavokToGame));
            const float scale = parent->world.scale != 0.0F ? parent->world.scale : 1.0F;
            local.translate = w.rest.translate + ToNi(lift * (1.0F / scale));
        }
        w.node->local = local;
        UpdateNode(w.node.get());
    }
    UpdateLinks(b, chassis, config, shown);
}

// A tracked vehicle's sprockets turn and its links run round their loops at the ground speed under each track, from
// the chassis' own motion (`velocity` m/s and `spin` rad/s, world axes), so turning on the spot runs them opposite ways.
// Its road wheels ride up and down with the hidden physics wheels under them, and the belts' ground runs with them.
void UpdateTracks(Drive& d, const Built& b, const Basis& chassis, Vec3 velocity, Vec3 spin, float delta)
{
    if (b.tracks.empty() && b.chains.empty()) return;
    d.trackForward += double(Dot(velocity, chassis.c1) * delta * kHavokToGame);
    d.trackTurn += double(Dot(spin, chassis.c2) * delta);
    const auto& wheels = d.config->wheels;
    std::vector<float> lifts(std::min(wheels.size(), kMaxWheels));
    for (std::size_t i = 0; i < lifts.size(); ++i)
        lifts[i] = WheelLift(wheels[i], b.objects->wheelsInfo[i].currentSuspensionLength, havok::RayCast(*b.objects), b.objects->archStops[i]) * kHavokToGame;
    const auto lost = vats::LostTracks(b.objects->ref);
    for (const auto& t : b.tracks) {
        if (lost & (t.x > 0 ? ballistics::kRightTrack : ballistics::kLeftTrack)) continue;
        t.node->local.rotate = ToNi(Compose(FromNi(t.rest.rotate), RotateX(TrackSpin(*t.part, TrackTravel(d.trackForward, d.trackTurn, t.x)))));
        t.node->local.translate = t.rest.translate + ToNi(kUp * TrackLift(*t.part, lifts));
        UpdateNode(t.node.get());
    }
    for (const auto& c : b.chains) {
        const auto loop = MakeLoop(Lifted(c.chain->pulleys, lifts));
        const double travel = TrackTravel(d.trackForward, d.trackTurn, c.chain->x);
        for (std::size_t k = 0; k < c.links.size(); ++k) {
            const auto at = LinkPlace(*c.chain, loop, c.restLength, travel, static_cast<int>(k));
            c.links[k]->local.translate = {c.rest[k].translate.x, at.y, at.z};
            c.links[k]->local.rotate = ToNi(RotateX(at.angle));
            UpdateNode(c.links[k].get());
        }
    }
}

// A loader's arms turn about their hinge with the carriage kept level, and the cylinders follow them; a forklift's
// mast and carriage slide.
void UpdateLift(Drive& d, const Built& b, float delta)
{
    if (!b.liftArms) return;
    const auto& lift = d.config->lift;
    d.lift.Step(delta, lift.seconds);
    if (!b.slides.empty()) {
        for (const auto& s : b.slides) {
            if (s.part->to.Length() > 0)
                s.node->local.rotate = ToNi(StretchSlide(*s.part, d.lift.position));
            else
                s.node->local.translate = ToNi(s.part->by * d.lift.position);
        }
        // One pass each: a part under another sliding one goes with it.
        for (const auto& s : b.slides)
            if (std::ranges::none_of(b.slides, [&](const Built::Slide& o) { return o.node.get() == s.node->parent; })) UpdateNode(s.node.get());
        return;
    }
    const float angle = d.lift.position * lift.maxDeg * kDegToRad;
    if (b.liftLevel) b.liftLevel->local.rotate = ToNi(RotateX(-angle));
    b.liftArms->local.rotate = ToNi(RotateX(angle));
    UpdateNode(b.liftArms.get());
    for (const auto& c : b.cylinders) {
        if (c.stretch) {
            c.node->local.rotate = ToNi(StretchCylinder(c.pivot, c.attach, b.liftHinge, angle));
            UpdateNode(c.node.get());
            continue;
        }
        const auto pose = AimCylinder(c.pivot, c.attach, b.liftHinge, angle);
        if (c.rod) c.rod->local.translate = ToNi(c.along * pose.extension);
        c.node->local.rotate = ToNi(RotateX(pose.angle));
        UpdateNode(c.node.get());
    }
}

RE::TESObjectREFR* FindBodyIdRef(RE::hknpBSWorld* world, std::uint32_t body)
{
    using Fn = RE::TESObjectREFR* (*)(RE::hknpBSWorld*, std::uint32_t);
    static REL::Relocation<Fn> find{ids::FindBodyIdRef};
    return find(world, body);
}

// What a crane's hook takes: loose things Havok moves (clutter, props, debris, dropped weapons).
constexpr std::uint64_t kHookLayers = (1ULL << std::to_underlying(RE::COL_LAYER::kClutter)) | (1ULL << std::to_underlying(RE::COL_LAYER::kClutterLarge)) |
    (1ULL << std::to_underlying(RE::COL_LAYER::kProps)) | (1ULL << std::to_underlying(RE::COL_LAYER::kDebrisSmall)) |
    (1ULL << std::to_underlying(RE::COL_LAYER::kDebrisLarge)) | (1ULL << std::to_underlying(RE::COL_LAYER::kWeapon));

// A dynamic body of a reference that is neither an actor (a ragdoll is many bodies) nor the crane.
bool Liftable(const Built& b, std::uint32_t body, RE::TESObjectREFR* ref, const RE::TESObjectREFR& crane)
{
    if (!ref || ref == &crane || ref->As<RE::Actor>() || body >= static_cast<std::uint32_t>(b.np->m_bodyManager.m_bodies.size())) return false;
    return b.np->m_bodyManager.m_bodies[body].m_flags.any(RE::hknpCollisionFlagsEnum::kIsDynamic);
}

// Parked vehicles (Lift.inl).
bool HoldsVehicle();
bool UpdateWinch(Drive& d, const Built& b, RE::TESObjectREFR& crane, float delta, bool pressed);
bool TakeVehicle(const Drive& d, RE::TESObjectCELL& cell, RE::TESObjectREFR& crane, float hookHeading, Vec3 at, Vec3 start, Vec3 end, std::optional<Vec3> loose, std::string& why);
void CarryVehicle(const Drive& d, float hookHeading, Vec3 at, float delta);
void LetVehicleGo();
// Tow.inl.
void UpdateTow(Drive& d, RE::TESObjectREFR& truck, float delta);
void UnhookFrom(const RE::TESObjectREFR& truck);

void TakeLoad(Drive& d, const Built& b, RE::TESObjectCELL& cell, RE::TESObjectREFR& crane, float hookHeading, Vec3 at)
{
    const auto taken = [&] { Notify((d.config->hook.beam ? i18n::Text("Load in the beam") : i18n::Text("Load hooked")).c_str()); };
    std::string why;
    for (const auto& [start, end] : hook::Picks(at, b.cables ? hook::kMinHang + 4.0F : d.config->hook.reach)) {
        std::uint32_t body = 0x7FFF'FFFF;
        const auto loose = PickOn(cell, start, end, kHookLayers, &body);
        if (TakeVehicle(d, cell, crane, hookHeading, at, start, end, loose, why)) return taken();
        if (!loose) continue;
        auto* ref = FindBodyIdRef(b.np, body);
        if (!Liftable(b, body, ref, crane)) continue;
        const float loadZ = b.refOrigin.z + (FrameOf(b.np->m_bodyManager.m_bodies[body]).translation.z - b.bodyOrigin.z) * kHavokToGame;
        d.load = Drive::Load{ref->GetHandle(), body, hook::HangOf(at.z, loadZ, d.config->hook.reach), std::nullopt};
        spdlog::info("vehicles: the hook took {:08X} (body {})", ref->GetFormID(), body);
        return taken();
    }
    Notify((!why.empty() ? why : d.config->hook.beam ? i18n::Text("Nothing loose under the beam") : i18n::Text("Nothing loose under the hook")).c_str());
}

// The load follows the hook point by its velocity (HookRules.h); the hook lets go of one it cannot keep up with.
void CarryLoad(Drive& d, const Built& b, Vec3 at, float delta)
{
    auto& load = *d.load;
    const auto ref = load.ref.get();
    if (!ref || load.body >= static_cast<std::uint32_t>(b.np->m_bodyManager.m_bodies.size()) || FindBodyIdRef(b.np, load.body) != ref.get()) {
        spdlog::info("vehicles: the hook's load is gone");
        d.load.reset();
        return;
    }
    const auto& body = b.np->m_bodyManager.m_bodies[load.body];
    if (d.config->hook.beam) load.hang = hook::Reeled(load.hang, delta);
    const Vec3 target = b.bodyOrigin + (at - kUp * load.hang - b.refOrigin) * kGameToHavok;
    const Vec3 gap = target - FrameOf(body).translation;
    const float jump = load.lastTarget ? (target - *load.lastTarget).Length() * kHavokToGame : 0.0F;
    if (hook::Slipped(gap.Length() * kHavokToGame, jump)) {
        spdlog::info("vehicles: the hook let go of {:08X}, {:.0f} from the hook, the hook moved {:.0f}", ref->GetFormID(), gap.Length() * kHavokToGame, jump);
        d.load.reset();
        Notify((d.config->hook.beam ? i18n::Text("The load slipped out of the beam") : i18n::Text("The load slipped off the hook")).c_str());
        return;
    }
    const Vec3 hookVelocity = load.lastTarget && delta > 0 ? (target - *load.lastTarget) * (1.0F / delta) : Vec3{};
    load.lastTarget = target;
    const auto& motion = *MotionOf(b.np, body);
    const auto& q = motion.orientation;
    const Vec3 spin = hook::DampedSpin(QuatRotate({q.x, q.y, q.z}, q.w, {motion.angularVelocity.x, motion.angularVelocity.y, motion.angularVelocity.z}), delta);
    const Vec3 v = hook::FollowVelocity(gap, hookVelocity);
    b.np->SetBodyVelocity(BodyId(load.body), RE::hkVector4f{v.x, v.y, v.z, 0}, RE::hkVector4f{spin.x, spin.y, spin.z, 0});
    b.np->ActivateBody(BodyId(load.body));
}

// The beam's light: plumb under the node however the saucer leans, down to the ground. What hangs in it does not shorten it.
void UpdateBeam(Drive& d, const Built& b, RE::TESObjectREFR& saucer, Vec3 at, float delta)
{
    if (!b.beam || !b.beam->parent) return;
    d.beamFlash = std::max(0.0F, d.beamFlash - delta);
    d.beamOut = Approach(d.beamOut, d.load || HoldsVehicle() || d.beamFlash > 0.0F ? 1.0F : 0.0F, delta / hook::kBeamOut);
    std::optional<float> ground;
    const float reach = d.config->hook.reach;
    if (auto* cell = d.beamOut > 0.0F ? saucer.GetParentCell() : nullptr)
        if (const auto hit = gunfire::Pick(cell, at, at - kUp * reach, false, false, false)) ground = *hit * reach;
    const float stretch = hook::BeamStretch(d.beamOut, ground, reach);
    b.beam->SetAppCulled(stretch <= 0.0F);
    if (stretch <= 0.0F) return;
    const auto& root = b.beam->parent->world;
    const Basis axes = FromNi(root.rotate);
    b.beam->local.translate = ToNi(axes.ApplyInverse(at - ToVec(root.translate)));
    b.beam->local.rotate = ToNi(Compose(Transposed(axes), Basis{{1, 0, 0}, {0, 1, 0}, {0, 0, stretch}}));
    RunFlameControllers(*b.beam, d.flameClock);
    UpdateNode(b.beam.get());
}

// The fire key takes a load or lets it go; a load on the hook follows it.
void UpdateHook(Drive& d, const Built& b, RE::TESObjectREFR& crane, float delta)
{
    if (d.config->hook.tow) return UpdateTow(d, crane, delta);
    if (!b.hook || (b.cables && !b.hook->parent)) return;
    bool grab = std::exchange(d.hookAsked, false);
    if (b.cables) grab = UpdateWinch(d, b, crane, delta, grab);
    const Vec3 at = ToVec(b.hook->world.translate);
    const float heading = Heading(FromNi(b.hook->world.rotate).c1);
    if (grab) {
        if (d.load) {
            d.load.reset();
            Notify(i18n::Text("Load dropped").c_str());
        } else if (HoldsVehicle())
            LetVehicleGo();
        else if (auto* cell = crane.GetParentCell())
            TakeLoad(d, b, *cell, crane, heading, at);
        d.beamFlash = d.load || HoldsVehicle() ? 0.0F : hook::kBeamFlash;
    }
    if (d.load) CarryLoad(d, b, at, delta);
    CarryVehicle(d, heading, at, delta);
    UpdateBeam(d, b, crane, at, delta);
}

// What the player can pick up by hand and the vacuum takes: never what would be stealing, nor anything a quest holds
// (any alias, or a persistent reference).
bool Vacuumable(RE::TESObjectREFR& ref)
{
    const auto* base = ref.GetObjectReference();
    if (!base || ref.IsDisabled() || ref.IsDeleted() || !ref.Get3D()) return false;
    switch (base->GetFormType()) {
    case RE::ENUM_FORM_ID::kMISC:
    case RE::ENUM_FORM_ID::kWEAP:
    case RE::ENUM_FORM_ID::kARMO:
    case RE::ENUM_FORM_ID::kAMMO:
    case RE::ENUM_FORM_ID::kALCH:
    case RE::ENUM_FORM_ID::kINGR:
    case RE::ENUM_FORM_ID::kBOOK:
    case RE::ENUM_FORM_ID::kNOTE:
    case RE::ENUM_FORM_ID::kKEYM:
        break;
    default:
        return false;
    }
    constexpr std::uint32_t kPersistent = 1U << 10;
    return !(ref.formFlags & kPersistent) && base->GetPlayable(nullptr) && !ref.IsCrimeToActivate() &&
           !(ref.extraList && ref.extraList->GetByType(RE::EXTRA_DATA_TYPE::kAliasInstanceArray));
}

// The first body under `object`, if Havok moves it.
std::optional<std::uint32_t> LooseBody(const Built& b, RE::NiAVObject* object)
{
    if (!object) return std::nullopt;
    if (auto* collision = netimmerse_cast<RE::bhkNPCollisionObject*>(object->collisionObject.get())) {
        const auto* body = collision->GetBody();
        if (!body || !body->m_flags.any(RE::hknpCollisionFlagsEnum::kIsDynamic)) return std::nullopt;
        const auto id = body->m_id.m_value;
        return id < static_cast<std::uint32_t>(b.np->m_bodyManager.m_bodies.size()) ? std::optional{id} : std::nullopt;
    }
    if (auto* node = object->IsNode())
        for (auto& child : node->children)
            if (const auto id = LooseBody(b, child.get())) return id;
    return std::nullopt;
}

float WeightOf(const RE::TESBoundObject& object, const RE::ExtraDataList* extra)
{
    const auto* instance = extra ? extra->GetByType<RE::ExtraInstanceData>() : nullptr;
    return RE::TESWeightForm::GetFormWeight(&object, instance ? instance->data.get() : nullptr);
}

std::uint32_t CountOf(const RE::TESObjectREFR& ref)
{
    // ExtraCount, which CommonLib does not lay out: a short after the BSExtraData header.
    const auto* extra = ref.extraList ? ref.extraList->GetByType(RE::EXTRA_DATA_TYPE::kCount) : nullptr;
    const auto count = extra ? *reinterpret_cast<const std::int16_t*>(reinterpret_cast<const std::byte*>(extra) + sizeof(RE::BSExtraData)) : std::int16_t{1};
    return static_cast<std::uint32_t>(std::max<std::int16_t>(count, 1));
}

bool FitsTrunk(const Drive& d, RE::TESObjectREFR& vehicle, RE::TESObjectREFR& item)
{
    const auto count = CountOf(item);
    return garage::TrunkFits(vehicle.GetWeightInContainer(), WeightOf(*item.GetObjectReference(), item.extraList.get()), count, d.config->trunk) == count;
}

void SayTrunkFull(Drive& d)
{
    if (!std::exchange(d.vacuumFull, true)) Notify(i18n::Text("The trunk is full.").c_str());
}

// Moves what the player could take from `body` into the trunk, as much as it holds. Whether anything went.
bool EmptyBody(Drive& d, RE::TESObjectREFR& vehicle, RE::Actor& body)
{
    std::set<const RE::TESBoundObject*> left;
    bool any = false;
    while (body.inventoryList) {
        const float stored = vehicle.GetWeightInContainer();
        RE::TESBoundObject* object = nullptr;
        std::uint32_t stackIndex = 0, count = 0;
        bool full = false;
        {
            RE::BSAutoReadLock read{body.inventoryList->rwLock};
            for (auto& item : body.inventoryList->data) {
                if (!item.object || left.contains(item.object)) continue;
                std::uint32_t index = 0;
                for (auto* stack = item.stackData.get(); stack && !count; stack = stack->nextStack.get(), ++index) {
                    const auto* extra = stack->extra.get();
                    const auto* instance = extra ? extra->GetByType<RE::ExtraInstanceData>() : nullptr;
                    if (!stack->count || !item.object->GetPlayable(instance ? instance->data.get() : nullptr) || (extra && item.IsQuestObject(index))) continue;
                    count = garage::TrunkFits(stored, WeightOf(*item.object, extra), stack->count, d.config->trunk);
                    if (!count) full = true;
                    object = item.object;
                    stackIndex = index;
                }
                if (count) break;
            }
        }
        if (!count) {
            if (full) SayTrunkFull(d);
            return any;
        }
        RE::TESObjectREFR::RemoveItemData removal{object, static_cast<std::int32_t>(count)};
        removal.stackData.push_back(stackIndex);
        removal.otherContainer = &vehicle;
        const auto before = body.GetInventoryObjectCount(object);
        body.RemoveItem(removal);
        if (body.GetInventoryObjectCount(object) >= before) left.insert(object);
        else any = true;
    }
    return any;
}

// Finds what to draw, and empties the dead at the mouth. A wall, the ground or glass (a display case) between the mouth and
// a thing keeps it.
void ScanVacuum(Drive& d, const Built& b, RE::TESObjectREFR& vehicle, const Basis& chassis, Vec3 origin)
{
    auto* tes = RE::TES::GetSingleton();
    auto* cell = vehicle.GetParentCell();
    d.drawn.clear();
    if (!tes || !cell) return;
    const auto& v = d.config->vacuum;
    const Vec3 mouth = origin + chassis.Apply(v.mouth);
    constexpr std::uint64_t kWalls = (1ULL << std::to_underlying(RE::COL_LAYER::kStatic)) | (1ULL << std::to_underlying(RE::COL_LAYER::kTerrain)) |
        (1ULL << std::to_underlying(RE::COL_LAYER::kGround)) | (1ULL << std::to_underlying(RE::COL_LAYER::kTransparent));
    // Picked from over the kerbs and litter the mouth rides between.
    const Vec3 eye = mouth + kUp * 30.0F;
    std::vector<RE::ObjectRefHandle> items, dead;
    tes->ForEachReferenceInRange(ToNi(mouth), v.halfWidth + v.reach, [&](RE::TESObjectREFR* ref) {
        if (!ref || ref == &vehicle) return RE::BSContainer::ForEachResult::kContinue;
        if (const auto* actor = ref->As<RE::Actor>()) {
            if (actor->Get3D() && actor->IsDead(true) && !actor->IsPlayerRef()) dead.push_back(ref->GetHandle());
        } else if (Vacuumable(*ref))
            items.push_back(ref->GetHandle());
        return RE::BSContainer::ForEachResult::kContinue;
    });
    const auto middle = [](RE::TESObjectREFR& ref) { return ToVec(ref.Get3D()->worldBound.center); };
    for (const auto& handle : items) {
        if (d.drawn.size() >= vacuum::kMostDrawn) break;
        const auto ref = handle.get();
        if (!ref) continue;
        const Vec3 at = middle(*ref);
        if (!vacuum::InReach(v, chassis.ApplyInverse(at - origin)) || PickOn(*cell, eye, at + kUp * 5.0F, kWalls)) continue;
        if (!FitsTrunk(d, vehicle, *ref)) {
            SayTrunkFull(d);
            continue;
        }
        d.drawn.emplace_back(handle, LooseBody(b, ref->Get3D()).value_or(0x7FFF'FFFF));
    }
    for (const auto& handle : dead) {
        const auto ref = handle.get();
        auto* body = ref ? ref->As<RE::Actor>() : nullptr;
        if (!body) continue;
        const Vec3 at = middle(*body);
        if (vacuum::ToMouth(v, chassis.ApplyInverse(at - origin)).Length() > vacuum::kBodyReach || PickOn(*cell, eye, at + kUp * 5.0F, kWalls)) continue;
        if (!EmptyBody(d, vehicle, *body)) continue;
        spdlog::info("vehicles: the vacuum emptied {:08X}", body->GetFormID());
        Notify(i18n::Format("Looted {}", body->GetDisplayFullName()).c_str());
    }
}

// Draws what the last scan found to the mouth, and takes what is there into the trunk.
void UpdateVacuum(Drive& d, const Built& b, RE::TESObjectREFR& vehicle, const Basis& chassis, Vec3 origin, float delta)
{
    if (!d.vacuuming) {
        d.drawn.clear();
        return;
    }
    if (!vehicle.inventoryList) vehicle.CreateInventoryList(nullptr);
    if ((d.vacuumScan -= delta) <= 0.0F) {
        d.vacuumScan = vacuum::kScanSeconds;
        ScanVacuum(d, b, vehicle, chassis, origin);
    }
    const auto& moving = MotionOf(b.np, BodyOf(b))->linearVelocity;
    const Vec3 own{moving.x, moving.y, moving.z};
    bool heard = false;
    std::erase_if(d.drawn, [&](const auto& entry) {
        const auto ref = entry.first.get();
        // Picked up, taken or unloaded since the scan.
        if (!ref || !Vacuumable(*ref)) return true;
        const Vec3 gap = vacuum::ToMouth(d.config->vacuum, chassis.ApplyInverse(ToVec(ref->Get3D()->worldBound.center) - origin));
        if (gap.Length() > vacuum::kTaken) {
            if (entry.second >= static_cast<std::uint32_t>(b.np->m_bodyManager.m_bodies.size()) || FindBodyIdRef(b.np, entry.second) != ref.get()) return false;
            const Vec3 velocity = own + chassis.Apply(vacuum::DrawVelocity(d.config->vacuum, gap));
            b.np->SetBodyLinearVelocity(BodyId(entry.second), RE::hkVector4f{velocity.x, velocity.y, velocity.z, 0});
            b.np->ActivateBody(BodyId(entry.second));
            return false;
        }
        if (!FitsTrunk(d, vehicle, *ref)) {
            SayTrunkFull(d);
            return true;
        }
        auto* base = ref->GetObjectReference();
        const auto before = vehicle.GetInventoryObjectCount(base);
        static REL::Relocation<void (*)(RE::TESObjectREFR*, RE::TESObjectREFR*, std::int32_t)> add{ids::AddReferenceItem};
        add(&vehicle, ref.get(), static_cast<std::int32_t>(CountOf(*ref)));
        if (vehicle.GetInventoryObjectCount(base) <= before) {
            spdlog::error("vehicles: the trunk did not take {:08X} ({:08X}); it stays in the world", ref->GetFormID(), base->GetFormID());
            return true;
        }
        if (!std::exchange(heard, true)) RE::PlayerCharacter::GetSingleton()->PlayPickUpSound(base, true, false);
        Remove(entry.first);
        return true;
    });
}

// A wheel whose suspension is loaded: on the ground.
std::size_t WheelsDown(const Built& b)
{
    std::size_t down = 0;
    for (std::size_t i = 0; i < b.wheels.size(); ++i) down += WheelDown(b, i);
    return down;
}

// Changes the velocity of `b`, standing at `frame`, by `change` (m/s); `steady` takes that share of its pitch and roll spin away.
void Push(const Built& b, const Basis& frame, Vec3 change, float steady)
{
    const auto& m = *MotionOf(b.np, BodyOf(b));
    const Vec3 v = Vec3{m.linearVelocity.x, m.linearVelocity.y, m.linearVelocity.z} + change;
    Vec3 spin = QuatRotate({m.orientation.x, m.orientation.y, m.orientation.z}, m.orientation.w, {m.angularVelocity.x, m.angularVelocity.y, m.angularVelocity.z});
    const Vec3 yaw = frame.c2 * Dot(spin, frame.c2);
    spin = yaw + (spin - yaw) * (1.0F - steady);
    b.np->SetBodyVelocity(BodyId(b.body), RE::hkVector4f{v.x, v.y, v.z, 0}, RE::hkVector4f{spin.x, spin.y, spin.z, 0});
}

// Starfield's boost (BoostMeter, BoostDelta): each held boost pushes while the meter lasts, neither once the vehicle is
// off the ground and kBoostCeiling above where it left it. Vertical boost with a wheel off the ground also damps the
// pitch and roll spin by 3 x dt a step, as Starfield's does.
void Boost(Built& b, Drive& d, const Basis& chassis, Vec3 origin, float delta)
{
    const std::size_t down = WheelsDown(b);
    // A hover car's wheels touch nothing: it stands on its cushion.
    const bool grounded = d.config->hover ? d.cushioned : down > 0;
    if (grounded) d.takeoffZ = origin.z;
    const bool atCeiling = !grounded && (origin.z - d.takeoffZ) * kGameToHavok >= kBoostCeiling;
    const auto push = d.boostMeter.Step(d.config->boostTuning, delta, d.boost, d.verticalBoost, atCeiling, GodMode());
    d.boosting = push.forward;
    d.verticalBoosting = push.vertical;
    if (!push.forward && !push.vertical) return;
    const auto& moving = MotionOf(b.np, BodyOf(b))->linearVelocity;
    const Vec3 change = BoostDelta(d.config->boostTuning, push, chassis, {moving.x, moving.y, moving.z}, d.config->physics.mass, delta);
    const float steady = push.vertical && down < b.wheels.size() ? std::min(3.0F * delta, 1.0F) : 0.0F;
    Push(b, chassis, change, steady);
    // A trailer rises as fast on jets of its own: hanging from the hitch, it held the tail down and spoiled the jump.
    if (push.vertical && d.trailer) Push(*d.trailer, FrameOf(BodyOf(*d.trailer)).rotation, {0, 0, change.z}, steady);
}

// The front-wheel hop (HopRules.h): a press with every front wheel (axle 0) and a rear one down kicks the chassis' pitch up
// about the rear wheels' contact, or a two-wheeler straight up (Leap), at most once every kCooldownSeconds.
void Hop(Built& b, Drive& d, const Basis& chassis, float delta)
{
    d.hopCooldown = std::max(0.0F, d.hopCooldown - delta);
    if (!std::exchange(d.hopAsked, false) || d.hopCooldown > 0.0F || !d.powered) return;
    const auto& wheels = d.config->wheels;
    Vec3 front, rear;
    std::size_t fronts = 0, rears = 0;
    for (std::size_t i = 0; i < b.wheels.size(); ++i) {
        const auto& info = b.objects->wheelsInfo[i];
        if (wheels[i].axle == 0) {
            if (!WheelDown(b, i)) return;
            front = front + Vec3{info.hardPointWs.x, info.hardPointWs.y, info.hardPointWs.z};
            ++fronts;
        } else if (WheelDown(b, i)) {
            rear = rear + Vec3{info.contactPosition.x, info.contactPosition.y, info.contactPosition.z};
            ++rears;
        }
    }
    if (fronts == 0 || rears == 0) return;
    front = front * (1.0F / float(fronts));
    rear = rear * (1.0F / float(rears));
    const auto& motion = *MotionOf(b.np, BodyOf(b));
    Vec3 v{motion.linearVelocity.x, motion.linearVelocity.y, motion.linearVelocity.z};
    const Vec3 com = Vec3{motion.centerOfMassAndMassFactor.x, motion.centerOfMassAndMassFactor.y, motion.centerOfMassAndMassFactor.z} - rear;
    const auto& physics = d.config->physics;
    const float world = -b.np->m_gravity.z;
    const float gravity = (world > 1.0F && world < 30.0F ? world : 9.8F) + std::max(0.0F, -physics.extraGravity.z);
    if (!d.config->leanNode.empty()) {
        d.hopCooldown = hop::kCooldownSeconds;
        v = v + chassis.c2 * hop::Leap(d.config->hopHeight, gravity, Dot(v, chassis.c2));
        b.np->SetBodyLinearVelocity(BodyId(b.body), RE::hkVector4f{v.x, v.y, v.z, 0});
        return;
    }
    const hop::Body body{physics.unitInertiaPitch, gravity,
        physics.normalSpinDamping, physics.collisionSpinDamping, physics.collisionThreshold, rollAssist ? d.config->reorient : Reorient{0, 0}, fronts, b.wheels.size()};
    const auto kick = hop::KickFor(d.config->hopHeight, {Dot(front - rear, chassis.c1), Dot(com, chassis.c1), Dot(com, chassis.c2)}, body);
    if (!kick) return;
    d.hopCooldown = hop::kCooldownSeconds;
    const auto& q = motion.orientation;
    Vec3 spin = QuatRotate({q.x, q.y, q.z}, q.w, {motion.angularVelocity.x, motion.angularVelocity.y, motion.angularVelocity.z});
    spin = spin + chassis.c0 * (kick->pitchRate - Dot(spin, chassis.c0));
    v = v + chassis.c2 * kick->climb;
    b.np->SetBodyVelocity(BodyId(b.body), RE::hkVector4f{v.x, v.y, v.z, 0}, RE::hkVector4f{spin.x, spin.y, spin.z, 0});
}

// The ride height setting (metres; Raisable): the suspension let out to it, and the body with it.
std::atomic<float> rideHeight{0.0F};
void RideHeight(Built& b, Drive& d, float delta)
{
    const float target = havok::RayCast(*b.objects) && Raisable(*d.config) ? rideHeight.load(std::memory_order_relaxed) : 0.0F;
    d.rideRaise = Approach(d.rideRaise, target, kRideRaiseSpeed * delta);
    for (std::size_t i = 0; i < d.config->wheels.size() && i < havok::kMaxWheels; ++i)
        b.objects->suspensionParams[i].length = d.config->wheels[i].suspensionLength + d.rideRaise;
}

// The roll-over assist (RollRules.h) on the chassis' angular velocity, after the plugin's own pushes. Boats, hover cars
// and aircraft write their own; the unstuck key's hold, its reset and the drop after it are left alone.
void RollAssist(Built& b, Drive& d, const Basis& chassis, float delta)
{
    if (!rollAssist || d.config->boat || d.swimming || d.config->hover || d.config->plane || d.config->rotor || d.unstuck.down || d.unstuckCooldown > 0.0F) return;
    const auto& motion = *MotionOf(b.np, BodyOf(b));
    const auto& q = motion.orientation;
    const Vec3 spin = QuatRotate({q.x, q.y, q.z}, q.w, {motion.angularVelocity.x, motion.angularVelocity.y, motion.angularVelocity.z});
    const auto down = d.wheelsOff.Down(WheelsDown(b), b.wheels.size(), delta);
    const Vec3 next = spin + roll::Nudge(d.config->reorient, chassis, spin, down, b.wheels.size(), delta);
    b.np->SetBodyAngularVelocity(BodyId(b.body), RE::hkVector4f{next.x, next.y, next.z, 0});
}

// A chassis that keeps shaking (ShakeWatch) logs what drives it: the step, the body's mass and unit inertias against the
// catalog's (an engine keyframe and our re-dynamic rebuild them from the hull), what pushes it, and each wheel.
void LogShake(const Built& b, Drive& d, const Basis& chassis, float speedKmh, float delta)
{
    const auto& body = BodyOf(b);
    const auto& m = *MotionOf(b.np, body);
    const auto& q = m.orientation;
    const Vec3 spin = QuatRotate({q.x, q.y, q.z}, q.w, {m.angularVelocity.x, m.angularVelocity.y, m.angularVelocity.z});
    const Vec3 v{m.linearVelocity.x, m.linearVelocity.y, m.linearVelocity.z};
    const std::array rates{Dot(v, chassis.c2), Dot(spin, chassis.c0), Dot(spin, chassis.c1)};
    constexpr std::array kLeast{0.1F, 0.2F, 0.2F};
    bool shaking = false;
    for (std::size_t i = 0; i < rates.size(); ++i) shaking |= d.shakes[i].Step(rates[i], kLeast[i], delta);
    if (!shaking) return;
    const float inverseMass = havok::FromHalf(m.inverseInertia[3]);
    const auto unit = [&](int axis) { return inverseMass / havok::FromHalf(m.inverseInertia[axis]); };
    const auto& p = d.config->physics;
    const auto& o = *b.objects;
    std::string wheels;
    for (std::size_t i = 0; i < havok::kMaxWheels && i < d.config->wheels.size(); ++i) {
        const auto& w = o.wheelsInfo[i];
        wheels += std::format(" | {} {}: read {:.3f} of {:.3f} (arch {:.3f}), spin {:.1f}, side {:.0f}", i, d.config->wheels[i].node,
            w.currentSuspensionLength, o.suspensionParams[i].length, o.archStops[i], w.spinVelocity, w.sideForce);
        if (w.contactBodyId == havok::kInvalidBodyId) wheels += " off";
    }
    spdlog::warn("vehicles: {} shakes at {:.0f} km/h (heave {:.2f} m/s, pitch {:.2f}, roll {:.2f} rad/s): step {:.1f} ms x {:.0f}, frame {:.1f} ms; "
                 "mass {:.0f} (catalog {:.0f}), unit inertia x {:.3f} y {:.3f} z {:.3f} (catalog pitch {:.3f} roll {:.3f} yaw {:.3f}), body flags {:X}, adrift {}; "
                 "roll assist {}, wheels off {:.2f} s, pivot {}, boost {}, ride raise {:.3f}, gear {}, friction impulse {:.0f} {:.0f}{}",
        d.config->editorId, speedKmh, rates[0], rates[1], rates[2], StepTime() * 1000.0F, FrameStepTime() / StepTime(), delta * 1000.0F,
        inverseMass > 0.0F ? 1.0F / inverseMass : 0.0F, p.mass, unit(0), unit(1), unit(2), p.unitInertiaPitch, p.unitInertiaRoll, p.unitInertiaYaw,
        body.m_flags.underlying(), b.adrift, rollAssist, d.wheelsOff.off, d.pivoting, d.boosting, d.rideRaise, o.instance.currentGear,
        o.instance.frictionStatus[0].delayedForwardImpulse, o.instance.frictionStatus[1].delayedForwardImpulse, wheels);
}

// --- Aircraft -------------------------------------------------------------------------------------------

// Game units from the chassis origin (the bottom of the drawn wheels) down to the first ground, static, tree or prop.
// The ray starts kClearance above the origin, under the chassis body (which is ANIMSTATIC, left out as well).
float HeightAboveGround(RE::TESObjectREFR& ref, Vec3 origin)
{
    constexpr float kClearance = 30.0F, kDepth = 20000.0F;
    const auto deck = FerryDeck(origin + kUp * kClearance, ToVec(ref.data.location));
    const float over = deck ? origin.z - *deck : kDepth;
    auto* cell = ref.GetParentCell();
    if (!cell || !cell->GetbhkWorld()) return over;
    RE::bhkPickData pick;
    const RE::NiPoint3 start{origin.x, origin.y, origin.z + kClearance};
    const RE::NiPoint3 end{origin.x, origin.y, origin.z - kDepth};
    pick.SetStartEnd(start, end);
    pick.allowFailedPicks = false;
    pick.customCollideLayers = (1ULL << std::to_underlying(RE::COL_LAYER::kStatic)) | (1ULL << std::to_underlying(RE::COL_LAYER::kTerrain)) |
        (1ULL << std::to_underlying(RE::COL_LAYER::kGround)) | (1ULL << std::to_underlying(RE::COL_LAYER::kTrees)) |
        (1ULL << std::to_underlying(RE::COL_LAYER::kProps));
    (void)cell->Pick(pick);
    // The pick's fraction is over the ray length, which is in castQuery's direction.w.
    const float rayLength = pick.castQuery.m_ray.m_direction.w;
    if (pick.pickFailed || !pick.result.hitResult.val() || !std::isfinite(rayLength) || rayLength <= 0.0F) return over;
    const float fraction = pick.result.fraction.val() / rayLength;
    if (!std::isfinite(fraction) || fraction < 0.0F || fraction > 1.0F) return over;
    return std::min(over, (kClearance + kDepth) * fraction - kClearance);
}

// Whether any wheel has the ground under it (its suspension is compressed).
bool OnWheels(const Built& b) { return WheelsDown(b) > 0; }

// In the air: no wheel down, and a rocket ship not afloat either.
bool Airborne(const Drive& d) { return d.built && !OnWheels(*d.built) && !(RocketShip(*d.config) && d.afloat); }

// The flight look-ahead can reach a connected world before its exterior grid is loaded.
std::span<const FusionWorld_Region> FlightRegions()
{
    static const auto* atlas = fusionframework::api::Find<FusionWorld_Api>(kFusionWorldApi);
    if (!atlas) return {};
    const FusionWorld_Region* data = nullptr;
    const auto count = atlas->regions(&data);
    return {data, count};
}

bool ConnectedFlight(RE::TESObjectREFR& ref)
{
    const auto* cell = ref.GetParentCell();
    return cell && cell->worldSpace && std::ranges::contains(FlightRegions(), cell->worldSpace->GetFormID(), &FusionWorld_Region::world);
}

// An aircraft's flight model on the chassis (PlaneRules.h) and its gear: the pedal only brakes (thrust moves it), and
// with the gear up the wheel rays find nothing.
void Fly(Drive& d, Built& b, RE::TESObjectREFR& ref, const Basis& chassis, Vec3 origin, const AnalogInput& input, float delta)
{
    const auto& body = BodyOf(b);
    const auto& motion = *MotionOf(b.np, body);
    Vec3 velocity{motion.linearVelocity.x, motion.linearVelocity.y, motion.linearVelocity.z};
    const auto& q = motion.orientation;
    const Vec3 spin = QuatRotate({q.x, q.y, q.z}, q.w, {motion.angularVelocity.x, motion.angularVelocity.y, motion.angularVelocity.z});
    const bool grounded = OnWheels(b);
    // A vehicle just built reads as on its wheels until Havok has stepped it, so the wait takes two frames or more.
    const bool aloft = d.airStart > 0 && (d.airStart -= std::min(delta, 0.5F * plane::kAirStartSeconds)) <= 0 && !grounded && HeightAboveGround(ref, origin) > plane::kAloft;
    if (std::exchange(d.launch, false) || aloft) {
        d.airStart = 0;
        velocity = Compose(chassis, d.config->airframe).c1 * (plane::kAirStartShare * d.config->flight.stallSpeed);
        d.throttle = d.powered ? 1.0F : 0.0F;
        spdlog::info("vehicles: {} starts in the air at {:.0f} {:.0f} {:.0f}", d.config->editorId, origin.x, origin.y, origin.z);
    }
    auto controls = plane::ControlsOf(input, d.climb, d.descend, float(d.rudderRight) - float(d.rudderLeft), plane::StickPitch(d.keys));
    // A plane levels itself only while nobody asks for a roll, and the drift always asks: it leans that far instead, and
    // never winds up into a spiral dive.
    if (d.drunkSteer && !grounded && Analog(d.keys).positionX == 0 && controls.pitch == 0)
        controls.turn = std::clamp(controls.turn - plane::BankOf(Compose(chassis, d.config->airframe)), -1.0F, 1.0F);
    const auto& flight = d.config->flight;
    d.flameAsked = plane::ThrottleAsked(d.throttle, controls, grounded, d.powered, velocity.Length(), flight);
    if ((d.copilot || (d.mine && d.config->soloGunner)) && !grounded && d.powered) {
        const auto frame = Compose(chassis, d.config->airframe);
        const auto& course = d.course;
        controls.turn = std::clamp(course.Turn(Heading(frame.c1)) - plane::BankOf(frame), -1.0F, 1.0F);
        controls.pitch = std::clamp((course.climb - velocity.z) * 0.1F, -1.0F, 1.0F);
        d.flameAsked = std::clamp(course.throttle + (course.speed - std::hypot(velocity.x, velocity.y)) * 0.1F, 0.0F, 1.0F);
    }
    d.throttle = Approach(d.throttle, d.flameAsked, delta / plane::kSpoolSeconds);
    // hknpWorld::m_gravity, which the step adds; anything odd falls back to Earth's.
    const float gravity = -b.np->m_gravity.z;
    auto next = plane::Fly(Compose(chassis, d.config->airframe), {velocity, spin}, controls, d.throttle, grounded, gravity > 1.0F && gravity < 30.0F ? gravity : 9.8F, delta, flight,
        vats::WingsOf(ref));
    if (grounded) d.edgeTurn = 0;
    const Vec3 flat{velocity.x, velocity.y, 0};
    if (!grounded && d.edgeTurn <= 0 && flat.Length() > 1.0F) {
        const float reach = flat.Length() * kHavokToGame / plane::kEdgeTurnRate + rotor::kEdgeRadius;
        const Vec3 ahead = origin + Unit(flat) * reach;
        if ((plane::LeavingFlightGrid(origin, ahead) || !HasCellAt(ref, ahead)) && !ConnectedFlight(ref)) {
            d.edgeTurn = kPi;
            if (d.mine) d.course.heading += kPi;
            spdlog::info("vehicles: {} turns back at the world edge at {:.0f} {:.0f}", d.config->editorId, origin.x, origin.y);
        }
    }
    plane::TurnBack(next, d.edgeTurn, delta);
    b.np->SetBodyVelocity(BodyId(b.body), RE::hkVector4f{next.velocity.x, next.velocity.y, next.velocity.z, 0},
        RE::hkVector4f{next.spin.x, next.spin.y, next.spin.z, 0});
    const bool down = plane::GearDown(d.gearDown, grounded, HeightAboveGround(ref, origin) * kGameToHavok, velocity.Length(), flight.stallSpeed);
    if (down != std::exchange(d.gearDown, down)) Notify(down ? i18n::Text("Landing gear down").c_str() : i18n::Text("Landing gear up").c_str());
    d.flapsAsked = plane::FlapsAsked(controls.brake && !grounded, velocity.Length(), flight.stallSpeed);
    d.turnAsked = controls.turn;
    d.rudderAsked = grounded ? controls.turn : controls.rudder;
    d.pitchAsked = controls.pitch;
    b.objects->status.positionY = std::max(input.positionY, 0.0F);
    if (!d.gearDown) b.objects->wheelCollide.wheelCollisionFilterInfo = plane::GearUpWheelFilter(body.m_collisionFilterInfo);
}

// A hover car with a `flight` takes off from its cushion, or is back on it. The keys mean other things in the other
// mode; those still held come back with their next event.
void SetFlightMode(Drive& d, RE::TESObjectREFR& ref, bool fly)
{
    if (fly && !d.flightConfig) d.flightConfig = std::make_shared<const Config>(FlightOf(*d.config));
    d.config = fly ? d.flightConfig.get() : ConfigOf(&ref);
    ReleaseControls(d);
    Repedal(d);
    d.takingOff = fly;
    d.landing = false;
    d.throttle = fly ? 1.0F : 0.0F;
    Notify((fly ? i18n::Text("Flight mode") : i18n::Text("Landed")).c_str());
}

// Debug log: what is round an aircraft that is asked to fly and does not, or is near an airship.
void LogHeld(Drive& d, const Built& b, RE::TESObjectREFR& ref, const Basis& chassis, Vec3 origin, Vec3 velocity, const rotor::Controls& controls, float edge, float delta)
{
    constexpr float kHeldSeconds = 2.0F, kMoves = 2.0F, kReach = 1500.0F;
    const bool held = (controls.forward > 0.5F && Dot(velocity, rotor::FlatForward(chassis)) < kMoves) || (controls.climb > 0.5F && velocity.z < kMoves) || !d.dockPrompt.empty();
    d.held = held ? d.held + delta : 0.0F;
    auto* cell = ref.GetParentCell();
    if (d.held < kHeldSeconds || !cell) return;
    d.held = 0;
    std::string round;
    const Vec3 middle = origin + chassis.c2 * 150.0F;
    for (const auto& [name, way] : {std::pair{"ahead", chassis.c1}, std::pair{"astern", chassis.c1 * -1.0F}, std::pair{"right", chassis.c0},
             std::pair{"left", chassis.c0 * -1.0F}, std::pair{"up", chassis.c2}, std::pair{"down", chassis.c2 * -1.0F}}) {
        std::uint32_t body = 0x7FFF'FFFF;
        if (const auto hit = PickOn(*cell, middle, middle + way * kReach, ~0ULL, &body)) round += std::format(", {} {:.0f}: {}", name, (*hit - middle).Length(), BodyName(b, body));
    }
    spdlog::info("vehicles: {} at {:.0f} {:.0f} {:.0f}: {:.1f} {:.1f} {:.1f} m/s, asked {:.1f} ahead {:.1f} up{}, spool {:.2f}, edge {:.0f}{}", d.config->editorId,
        origin.x, origin.y, origin.z, velocity.x, velocity.y, velocity.z, controls.forward, controls.climb, controls.land ? " (landing)" : "", d.throttle, edge, round);
}

// A rotorcraft's flight model on the chassis (RotorRules.h). The rotors spin up with a live engine and down without;
// on its wheels the pedal only brakes (it has no drive), and in the air it is held short of the edge of the world.
// Out of fuel in the air it comes down. Its gear folds up and down with its height and speed and the land key.
// A rocket ship stands on the water as on its wheels, and over land on a floor kLandHold over the ground. Returns
// whether it flew (else a boat floats).
bool FlyRotor(Drive& d, Built& b, RE::TESObjectREFR& ref, const Basis& chassis, Vec3 origin, const AnalogInput& input, float delta,
    const rotor::Controls* pilot = nullptr, float speedLimit = rotor::kNoEdge)
{
    const auto& tuning = d.config->rotor->flight;
    const auto& body = BodyOf(b);
    const auto& motion = *MotionOf(b.np, body);
    const Vec3 velocity{motion.linearVelocity.x, motion.linearVelocity.y, motion.linearVelocity.z};
    const auto& q = motion.orientation;
    const Vec3 spin = QuatRotate({q.x, q.y, q.z}, q.w, {motion.angularVelocity.x, motion.angularVelocity.y, motion.angularVelocity.z});
    const bool rocket = RocketShip(*d.config), car = FlyingCar(*d.config);
    bool grounded = OnWheels(b);
    float height = HeightAboveGround(ref, origin) * kGameToHavok;
    rotor::Floor floor{height};
    if (rocket || car) {
        auto* cell = ref.GetParentCell();
        auto* base = ref.GetObjectReference();
        constexpr float kWaterBelow = 20000.0F;
        const auto water = cell && base ? WaterSurface(*cell, origin, BoundsOf(*base).max.z + 1000.0F, kWaterBelow) : std::nullopt;
        const auto overWater = water ? std::optional((origin.z - *water) * kGameToHavok) : std::nullopt;
        floor = car ? rotor::CarFloor(height, overWater, d.config->hover->height * kGameToHavok) : rotor::RocketFloor(height, overWater, d.powered);
        d.overWater = floor.water;
        d.afloat = rotor::Afloat(floor);
        grounded = grounded || d.afloat;
        height = floor.height;
    }
    if (grounded) d.landing = false;
    // A landing begun over water ends at the shore: over land the ship holds its height instead.
    if (d.landing && !rotor::MayLand(rocket, floor.water)) {
        d.landing = false;
        Notify(i18n::Text("Land on water.").c_str());
    }
    const bool down = rotor::GearDown(d.gearDown, grounded && d.airStart <= 0, d.landing, height, velocity.Length());
    if (d.airStart > 0) d.airStart -= delta;
    if (down != std::exchange(d.gearDown, down) && !b.landingGear.empty() && !pilot) Notify(down ? i18n::Text("Landing gear down").c_str() : i18n::Text("Landing gear up").c_str());
    const float spool = rocket ? rotor::RocketSpool(d.powered, grounded, d.climb) : rotor::SpoolTarget(EngineRuns(d), grounded);
    if (d.powered && spool > 0.0F && d.throttle <= 0.0F) PlayOnce(d, "liftoff", ref.Get3D());
    // The rockets' flames follow the rockets asked for at once, as a jet's do; their thrust and sound still spool.
    if (rocket) d.flameAsked = d.powered ? spool : 0.0F;
    d.throttle = Approach(d.throttle, spool, delta / rotor::kSpoolSeconds);
    auto controls = pilot ? *pilot : rotor::ControlsOf(input, d.climb, d.descend, d.boostHeld);
    if (!pilot && d.copilot && !grounded && !d.landing) controls = d.course.Rotor(Heading(rotor::FlatForward(chassis)), tuning);
    if (!d.powered || vats::LostLift(ref)) controls = rotor::Unpowered(controls);
    controls.land = d.landing;
    // An engine that hovers it burns low, higher with the speed asked for, and full with the boost.
    if (!rocket) d.flameAsked = !d.powered || spool <= 0.0F ? 0.0F : controls.boost && controls.forward > 0 ? 1.0F : 0.45F + 0.3F * std::abs(controls.forward);
    if (car) {
        if (rotor::CarDown(floor, controls, Dot(velocity, rotor::FlatForward(chassis)))) {
            SetFlightMode(d, ref, false);
            return false;
        }
        d.takingOff = d.takingOff && d.powered && !d.landing && controls.climb >= 0 && height < rotor::kCarTakeoff;
        if (d.takingOff) controls.climb = 1.0F;
        // Its jets, as the boosts' on its cushion: up, and flying fast.
        d.verticalBoosting = controls.climb > 0;
        d.boosting = d.powered && controls.boost && controls.forward > 0;
        b.objects->wheelCollide.wheelCollisionFilterInfo = plane::GearUpWheelFilter(body.m_collisionFilterInfo);
    } else {
        b.objects->status.positionY = std::max(input.positionY, 0.0F);
    }
    if (rocket || car) controls.climb = rotor::HeldClimb(controls.climb, floor, tuning, car ? rotor::kCarHold : rotor::kSinkPerMetre);
    if (!rotor::Flying(d.throttle, grounded, controls)) return false;
    const float gravity = rotor::CancelledGravity(-b.np->m_gravity.z, GravityFactor(*b.np, motion), rocket);
    const Vec3 ahead = rotor::FlatForward(chassis);
    const float speed = velocity.Length() * kHavokToGame;
    const auto edgeAlong = [&](Vec3 way) { return rotor::EdgeDistance(origin, way, rotor::LookAhead(speed), [&](Vec3 at) { return HasCellAt(ref, at) || ConnectedFlight(ref); }); };
    float edge = edgeAlong(ahead);
    // It drifts through turns, so the way it moves is looked along too.
    if (const Vec3 flat{velocity.x, velocity.y, 0}; flat.Length() > 1.0F) edge = std::min(edge, edgeAlong(Unit(flat)));
    LogHeld(d, b, ref, chassis, origin, velocity, controls, edge, delta);
    const auto next = rotor::Fly(chassis, {velocity, spin}, controls, d.throttle, grounded, height,
        gravity, delta, tuning, std::min(speedLimit, rotor::EdgeSpeed(edge) * kGameToHavok), d.rockClock += delta);
    b.np->SetBodyVelocity(BodyId(b.body), RE::hkVector4f{next.velocity.x, next.velocity.y, next.velocity.z, 0},
        RE::hkVector4f{next.spin.x, next.spin.y, next.spin.z, 0});
    return true;
}

// The rotors turn with the spool (still with it run down), and the nacelles tilt forward with the speed ahead.
void UpdateRotors(Drive& d, const Built& b, const Basis& chassis, Vec3 velocity, float delta)
{
    if (!d.config->rotor) return;
    const auto& r = *d.config->rotor;
    d.rotorAngle = std::fmod(d.rotorAngle + plane::PropellerTurn(r.rpm, d.throttle, d.throttle > 0.0F, delta) * d.throttle, 2.0F * std::numbers::pi_v<float>);
    for (const auto& rotorNode : b.rotors) {
        rotorNode.node->local.rotate = ToNi(Compose(AxisRotation(Unit(rotorNode.rotor->axis), d.rotorAngle), FromNi(rotorNode.rest.rotate)));
        UpdateNode(rotorNode.node.get());
    }
    const float share = rotor::NacelleTilt(Dot(velocity, rotor::FlatForward(chassis)), r.flight);
    const float tilt = (r.hoverDeg + (r.cruiseDeg - r.hoverDeg) * share) * kDegToRad;
    for (const auto& [node, rest] : b.nacelles) {
        node->local.rotate = ToNi(Compose(AxisRotation(Unit(r.nacelleAxis), tilt), FromNi(rest.rotate)));
        UpdateNode(node.get());
    }
}

void TurnHinged(const Built::GearNode& g, float share)
{
    g.node->local.rotate = ToNi(Compose(AxisRotation(Unit(g.part->axis), share * g.part->deg * kDegToRad), FromNi(g.node->local.rotate)));
    UpdateNode(g.node.get());
}

void PoseGear(std::span<const Built::GearNode> gear, float up)
{
    for (const auto& g : gear) {
        if (!g.part->keys.empty()) {
            const auto [turn, place] = plane::GearPose(*g.part, up);
            g.node->local.rotate = ToNi(Compose(turn, FromNi(g.rest.rotate)));
            g.node->local.translate = ToNi(place);
            UpdateNode(g.node.get());
            continue;
        }
        g.node->SetAppCulled((up >= 1.0F) != g.part->closes);
        g.node->local.rotate = g.rest.rotate;
        TurnHinged(g, up);
    }
}

void UpdateGear(Drive& d, const Built& b, float delta)
{
    if (b.landingGear.empty()) return;
    d.gearUp = plane::GearTravel(d.gearUp, d.gearDown, delta, d.config->landingGear.seconds);
    PoseGear(b.landingGear, d.gearUp);
}

// The flaps, ailerons, elevators and rudders turn toward where Fly asks for them (Sail: a boat's rudders, and its
// diving planes as elevators). One node may be two of them (the StingRay's V tail), so each turns on top of the last.
void UpdateSurfaces(Drive& d, const Built& b, float delta)
{
    d.flaps = Approach(d.flaps, d.flapsAsked, delta / d.config->flaps.seconds);
    d.ailerons = Approach(d.ailerons, d.turnAsked, delta / d.config->ailerons.seconds);
    d.elevators = Approach(d.elevators, d.pitchAsked, delta / d.config->elevators.seconds);
    d.rudder = Approach(d.rudder, d.rudderAsked, delta / d.config->rudders.seconds);
    if (!b.bayDoors.empty()) {
        const auto& guns = d.assets->guns;
        const bool bombs = !d.mine && !guns.empty() && guns[d.weaponIndex].config.FromBay() && Airborne(d);
        d.sinceDrop += delta;
        d.bay = Approach(d.bay, plane::BayOpenAsked(bombs, d.sinceDrop) ? 1.0F : 0.0F, delta / d.config->bayDoors.seconds);
    }
    const std::array surfaces{std::pair{&b.flaps, d.flaps}, std::pair{&b.ailerons, d.ailerons}, std::pair{&b.elevators, d.elevators},
        std::pair{&b.rudders, d.rudder}, std::pair{&b.bayDoors, d.bay}};
    for (const auto& [parts, share] : surfaces)
        for (const auto& s : *parts) s.node->local.rotate = s.rest.rotate;
    for (const auto& [parts, share] : surfaces)
        for (const auto& s : *parts) TurnHinged(s, share);
}

// The share of gravity the physics step adds to a body: its motion properties' gravity factor (the library's entries,
// 64 bytes each, at +40; the factor at +8 of one), which FO4 sets to fWaterGravityFactor (0.1) while it has the body
// in water and back to 1 once out (BGSWaterCollisionManager's ProcessBody and SetWaterGravityFactor, read on OG
// 1.10.163 and AE 1.11.240).
float GravityFactor(RE::hknpBSWorld& world, const havok::Motion& motion)
{
    const auto* library = reinterpret_cast<const std::byte*>(world.m_motionPropertiesLibrary.get());
    const auto* entries = library ? *reinterpret_cast<const std::byte* const*>(library + 40) : nullptr;
    const float factor = entries ? *reinterpret_cast<const float*>(entries + 64 * std::size_t(motion.motionPropertiesId) + 8) : 1.0F;
    return std::isfinite(factor) && factor >= 0.0F && factor <= 4.0F ? factor : 1.0F;
}

// The highest ground under a submarine going `along` (game units/s) and ahead of it, picked down from the surface (from
// high over it where the land is out of the water: a heightfield is met only from above). None where nothing is met (its
// cells are not loaded).
std::optional<float> BottomUnder(const Drive& d, RE::TESObjectCELL& cell, const Basis& chassis, Vec3 origin, float water, float along)
{
    constexpr float kDepth = 30000.0F, kLandAbove = 10000.0F;
    const Basis yaw = RotateZ(-Heading(chassis.c1));
    std::optional<float> bottom;
    for (const Vec3 sample : boat::BottomSamples(*d.config->boat, along)) {
        const Vec3 at = origin + yaw.Apply(sample), top{at.x, at.y, water};
        std::optional<float> ground;
        if (const auto hit = gunfire::Pick(&cell, top, top - kUp * kDepth, false)) ground = water - kDepth * *hit;
        else if (gunfire::PickGround(&cell, top + kUp * kLandAbove, top)) ground = water;
        if (ground && (!bottom || *ground > *bottom)) bottom = ground;
    }
    return bottom;
}

void TellShallow(RE::TESObjectREFR& ref, const Config& config, bool driven);

// The boat a vehicle is sailed as now: a boat's own, an amphibian's while it floats.
const Boat* SailingAs(const Drive& d) { return d.config->boat ? &*d.config->boat : d.swimming ? &*d.config->amphibious : nullptr; }

// A boat (BoatRules.h): buoyancy, the water's drag, the propeller and the rudder on the chassis, whose wheels cast on a
// layer that meets nothing. FO4 also works on a body in water (ProcessBody): it cuts its gravity, which Float takes
// from the body, and above fSubmergedMaxSpeed it damps the horizontal velocity by fSubmergedLinearDampingH a second,
// which is given back here, so the catalog's thrust and top speed hold. Its vertical and angular damping stay.
void StackSmoke(RE::NiAVObject& emitter, float size, float load, bool running)
{
    const float scale = running ? size * std::lerp(0.35F, 1.0F, std::clamp(std::abs(load), 0.0F, 1.0F)) : size;
    if (emitter.local.scale != scale) {
        emitter.local.scale = scale;
        UpdateNode(&emitter);
    }
    // Showing a BSValueNode registers it again, so only do this on a change.
    if (running == emitter.GetAppCulled()) emitter.SetAppCulled(!running);
}

void Sail(Drive& d, Built& b, RE::TESObjectREFR& ref, const Basis& chassis, Vec3 origin, const AnalogInput& input, float delta, const Boat& boat)
{
    auto* cell = ref.GetParentCell();
    auto* base = ref.GetObjectReference();
    if (!cell || !base) return;
    const auto& body = BodyOf(b);
    const auto& motion = *MotionOf(b.np, body);
    const Vec3 velocity{motion.linearVelocity.x, motion.linearVelocity.y, motion.linearVelocity.z};
    const auto& q = motion.orientation;
    const Vec3 spin = QuatRotate({q.x, q.y, q.z}, q.w, {motion.angularVelocity.x, motion.angularVelocity.y, motion.angularVelocity.z});
    const Vec3 com{motion.centerOfMassAndMassFactor.x, motion.centerOfMassAndMassFactor.y, motion.centerOfMassAndMassFactor.z};
    const Vec3 keel = FrameOf(body).translation;
    const auto water = WaterSurface(*cell, origin, WaterAbove(d.config, BoundsOf(*base)));
    auto surface = water ? std::optional(keel.z + (*water - origin.z) * kGameToHavok) : std::nullopt;
    Vec3 slope;
    std::optional<float> bottom;
    if (!water) d.dive.reset();
    else if (boat.dive) {
        if (!d.dive) {
            // Taken over where it is: on its floating line, or as deep as a save or the unstuck key left it.
            const float under = *water - boat.draft - origin.z;
            d.dive = boat::Depth{under, 0.0F, under};
            if (!boat::Submerged(*d.dive)) d.dive = boat::Depth{};
        }
        const float along = Dot(velocity, chassis.c1);
        bottom = BottomUnder(d, *cell, chassis, origin, *water, along * kHavokToGame);
        const float most = bottom ? boat::DeepestOf(boat, *water, *bottom) : d.dive->under;
        // Without power it comes up.
        const float asked = !d.powered ? 1.0F : float(d.climb) - float(d.descend);
        d.dive = boat::StepDive(*boat.dive, *d.dive, asked, most, delta);
        d.diveRoom = most;
        if (const bool lifted = boat::Lifted(*d.dive, d.lifted); lifted != std::exchange(d.lifted, lifted) && lifted)
            Notify(i18n::Format("The sea floor is rising: {} comes up with it.", garage::DisplayName(ref)).c_str());
        // Its hull floats at a surface as far down as it has dived, tilted as it dives and rises.
        *surface -= d.dive->under * kGameToHavok;
        slope = Vec3{chassis.c1.x, chassis.c1.y, 0} * boat::DiveSlope(boat, *d.dive, most, along / (boat.topSpeedKmh / 3.6F));
    }
    // An amphibian's wheels take it ashore before it would beach (Swims).
    const bool beached = !d.swimming && HeightAboveGround(ref, origin) < boat::kBeachContact;
    auto controls = boat::ControlsOf(input);
    d.rudderAsked = controls.rudder;
    d.pitchAsked = float(d.climb) - float(d.descend);
    if (!d.powered && PedalNeedsPower(*d.config)) controls.throttle = 0;
    if (d.dive && boat::Aground(boat, *water, bottom, controls.throttle, velocity.Length())) {
        d.aground += delta;
        if (d.aground >= boat::kAgroundSeconds) {
            d.aground -= boat::kAgroundAgain;
            TellShallow(ref, *d.config, true);
        }
    } else {
        d.aground = std::min(d.aground + delta, 0.0F);
    }
    // The oars' stroke (stepped in PoseRider) pushes only where it is drawn.
    if (b.oars[0]) controls.throttle *= RowingPush(d.rowing, controls.throttle);
    if (b.paddle) controls.throttle *= PaddlePush(d.rowing);
    d.propellerThrottle = Approach(d.propellerThrottle, controls.throttle, delta / plane::kSpoolSeconds);
    if (b.smoke) StackSmoke(*b.smoke, b.smokeSize, d.propellerThrottle, EngineRuns(d) && !Dived(d));
    const float gravity = -b.np->m_gravity.z, factor = GravityFactor(*b.np, motion);
    d.sea.time += delta;
    d.sea.run += Dot(velocity, chassis.c1) * delta;
    const float pull = gravity > 1.0F && gravity < 30.0F ? gravity : 9.8F;
    const auto& p = d.config->physics;
    auto next = boat::Float(boat, {p.unitInertiaPitch, p.unitInertiaRoll, p.unitInertiaYaw}, chassis, keel, com, {velocity, spin}, controls,
        surface, beached, pull, factor, FrameStepTime(), slope, Dived(d) ? std::nullopt : std::optional(d.sea));
    static auto* settings = RE::GameSettingCollection::GetSingleton();
    static auto* maxSpeed = settings ? settings->GetSetting("fSubmergedMaxSpeed") : nullptr;
    static auto* dampingH = settings ? settings->GetSetting("fSubmergedLinearDampingH") : nullptr;
    // shortcut: "in FO4's water" is told by the cut gravity, so an INI fWaterGravityFactor of 1 leaves the damping on.
    if (factor < 1.0F && maxSpeed && dampingH && next.velocity.Length() > maxSpeed->GetFloat()) {
        const float back = std::exp(dampingH->GetFloat() * delta);
        next.velocity = {next.velocity.x * back, next.velocity.y * back, next.velocity.z};
    }
    if (d.dive && *water > origin.z) {
        // Measured under the centre of mass, whose velocity is set.
        const Vec3 centre = chassis.ApplyInverse(com - keel) * kHavokToGame;
        const float off = (*water - boat.draft - d.dive->under - (origin + chassis.Apply({centre.x, centre.y, 0})).z) * kGameToHavok;
        if (!beached || off > 0.0F) next.velocity.z = boat::DepthVelocity(off, d.dive->rate * kGameToHavok, pull * factor, FrameStepTime());
    }
    b.np->SetBodyVelocity(BodyId(b.body), RE::hkVector4f{next.velocity.x, next.velocity.y, next.velocity.z, 0},
        RE::hkVector4f{next.spin.x, next.spin.y, next.spin.z, 0});
    // A rocket ship's legs stand it on land; wheel casts never meet water.
    if (!d.config->rotor) b.objects->wheelCollide.wheelCollisionFilterInfo = plane::GearUpWheelFilter(body.m_collisionFilterInfo);
}

// The first surface under `at` (picked straight down from it) that holds up a hover car whose bottom is at `bottom`:
// the ground, statics, trees, props and keyframed bodies (ANIMSTATIC: the Vault 111 lift's platform, a parked vehicle;
// HeightAboveGround leaves them out), but not its own chassis (`self`) or anything more than its height over its
// bottom (boat::HoverHolds: a wall top, a ceiling), under which the pick goes on.
std::optional<float> HoverSupport(RE::TESObjectCELL& cell, Vec3 at, float bottom, const Hover& hover, std::uint32_t self)
{
    constexpr float kDepth = 20000.0F;
    constexpr int kTries = 6;
    std::uint64_t layers = 0;
    for (const auto layer : {RE::COL_LAYER::kStatic, RE::COL_LAYER::kAnimStatic, RE::COL_LAYER::kTerrain, RE::COL_LAYER::kGround, RE::COL_LAYER::kTrees,
             RE::COL_LAYER::kProps})
        layers |= 1ULL << std::to_underlying(layer);
    const Vec3 end = at - kUp * kDepth;
    Vec3 from = at;
    for (int i = 0; i < kTries && from.z > end.z; ++i) {
        std::uint32_t body = 0;
        const auto hit = PickOn(cell, from, end, layers, &body);
        if (!hit) return std::nullopt;
        if (body != self && boat::HoverHolds(hover, bottom, hit->z)) return hit->z;
        from = *hit - kUp;
    }
    return std::nullopt;
}

// A hover car (BoatRules.h HoverAsBoat): the boat's model, its surface the cushion over the plane of the floor under its
// middle and box corners (boat::HoverSamples, each a HoverSupport pick) and the water under its middle, where it is and
// kHoverLookAhead seconds ahead (boat::HoverPlane), so it tilts with the ground. A floor higher than `height` over its
// bottom there is a wall, a ceiling or a lintel, not a step to climb. Water counts down to kProbeOver under where it
// should ride. Never beached; its wheels cast on nothing.
void Hover(Drive& d, Built& b, RE::TESObjectREFR& ref, const Basis& chassis, Vec3 origin, const AnalogInput& input)
{
    auto* cell = ref.GetParentCell();
    auto* base = ref.GetObjectReference();
    if (!cell || !base) return;
    const auto& hover = *d.config->hover;
    const auto& body = BodyOf(b);
    const auto& motion = *MotionOf(b.np, body);
    const Vec3 velocity{motion.linearVelocity.x, motion.linearVelocity.y, motion.linearVelocity.z};
    const auto& q = motion.orientation;
    const Vec3 spin = QuatRotate({q.x, q.y, q.z}, q.w, {motion.angularVelocity.x, motion.angularVelocity.y, motion.angularVelocity.z});
    const Vec3 com{motion.centerOfMassAndMassFactor.x, motion.centerOfMassAndMassFactor.y, motion.centerOfMassAndMassFactor.z};
    const Vec3 keel = FrameOf(body).translation;
    const auto water = [&](Vec3 at) { return WaterSurface(*cell, at, BoundsOf(*base).max.z + 1000.0F, at.z - boat::HoverLowestWater(hover, origin.z)); };
    // The samples go round its heading, level: a tilted car still feels straight down under its corners.
    const Vec3 level{chassis.c1.x, chassis.c1.y, 0};
    const Vec3 forward = level.Length() > 1e-3F ? level * (1.0F / level.Length()) : kForward;
    const Vec3 right{forward.y, -forward.x, 0};
    const Vec3 drift = Vec3{velocity.x, velocity.y, 0} * (boat::kHoverLookAhead * kHavokToGame);
    const Vec3 top = origin + kUp * (hover.height + boat::kHoverProbeOver);
    boat::HoverPicks under{water(origin)}, ahead{water(top + drift)};
    const auto samples = boat::HoverSamples(hover);
    for (std::size_t i = 0; i < samples.size(); ++i) {
        const Vec3 s = samples[i];
        // Its bottom over the sample as it is tilted now, so the slope it has pitched up to still holds it.
        const float bottom = origin.z + chassis.c0.z * s.x + chassis.c1.z * s.y;
        const Vec3 at = top + right * s.x + forward * s.y + kUp * (bottom - origin.z);
        under.ground[i] = HoverSupport(*cell, at, bottom, hover, b.body);
        ahead.ground[i] = HoverSupport(*cell, at + drift, bottom, hover, b.body);
    }
    const auto ground = boat::HoverPlane(hover, origin.z, under, ahead);
    d.cushioned = ground && origin.z < boat::HoverSurface(hover, ground->z);
    const auto surface = ground && d.powered ? std::optional(keel.z + (boat::HoverSurface(hover, ground->z) - origin.z) * kGameToHavok) : std::nullopt;
    const Vec3 slope = ground ? forward * ground->ahead + right * ground->right : Vec3{};
    const float gravity = -b.np->m_gravity.z;
    const auto& p = d.config->physics;
    const auto next = boat::Float(boat::HoverAsBoat(hover), {p.unitInertiaPitch, p.unitInertiaRoll, p.unitInertiaYaw}, chassis, keel, com, {velocity, spin},
        boat::ControlsOf(input), surface, false, gravity > 1.0F && gravity < 30.0F ? gravity : 9.8F, GravityFactor(*b.np, motion), FrameStepTime(), slope);
    b.np->SetBodyVelocity(BodyId(b.body), RE::hkVector4f{next.velocity.x, next.velocity.y, next.velocity.z, 0},
        RE::hkVector4f{next.spin.x, next.spin.y, next.spin.z, 0});
    b.objects->wheelCollide.wheelCollisionFilterInfo = plane::GearUpWheelFilter(body.m_collisionFilterInfo);
}

// `flames.node` of `flames.model` under a node of its own at the nozzle; the rest of the model (the missile's body
// and its smoke-trail add-on nodes) stays behind.
RE::NiPointer<RE::NiNode> JetFlame(const JetFlames& flames, Vec3 at)
{
    const auto model = LoadModel(flames.model.c_str());
    auto* found = model ? model->GetObjectByName(RE::BSFixedString(flames.node)) : nullptr;
    if (!found || !found->parent) return {};
    RE::NiPointer<RE::NiAVObject> fire;
    found->parent->DetachChild(found, fire);
    // Its own transform controller (the rocket's flame doubling in size at launch) would fight the throttle's scale;
    // the flame starts at the nozzle, not where it sat behind the missile.
    fire->controllers.reset();
    fire->local.translate = {};
    // No slots: CommonLib allocates a sized child array from this DLL's heap, and the game frees it into its own when
    // the node goes (a crash on getting out under Buffout 4's memory manager). AttachChild grows it on the game's.
    RE::NiPointer<RE::NiNode> nozzle(new RE::NiNode(0));
    nozzle->local.translate = ToNi(at);
    nozzle->SetAppCulled(true);
    nozzle->AttachChild(fire.get(), true);
    return nozzle;
}

void UpdatePropeller(Drive& d, const Built& b, float delta)
{
    if (b.propellers.empty()) return;
    const auto& p = d.config->propeller;
    const float throttle = p.steady ? 1.0F : d.config->boat || d.config->amphibious ? d.propellerThrottle : d.throttle;
    d.propellerAngle = std::fmod(d.propellerAngle + plane::PropellerTurn(p.rpm, throttle, EngineRuns(d), delta), 2.0F * std::numbers::pi_v<float>);
    for (const auto& [node, rest] : b.propellers) {
        node->local.rotate = ToNi(Compose(AxisRotation(Unit(p.axis), d.propellerAngle), FromNi(rest.rotate)));
        UpdateNode(node.get());
    }
}

// NiTimeController flags: active; the cycle type's bits (0, loop).
constexpr std::uint16_t kControllerActive = 0x8, kControllerCycle = 0x6;

// A flame's texture animations (the missile exhaust's scroll and flicker, the Constitution's scrolling cones) run on
// `time`, looped. Nothing else runs them: a reference's controllers run only when its model's BSX has the Animated bit
// and they were there when it attached (TESObjectCELL::AttachReference3D), and the missile exhaust's are off (flags 69).
void RunFlameControllers(RE::NiAVObject& flame, float time)
{
    RE::NiUpdateData update;
    update.time = time;
    RE::BSVisit::TraverseScenegraphGeometries(&flame, [&](RE::BSGeometry* geometry) {
        if (auto* shader = geometry->properties[1].get())
            for (auto* c = shader->controllers.get(); c; c = c->next.get()) {
                c->flags.flags = static_cast<std::uint16_t>((c->flags.flags | kControllerActive) & ~kControllerCycle);
                c->Update(update);
            }
        return RE::BSVisitControl::kContinue;
    });
}

// The flames grow with the throttle asked for and go out at idle.
void UpdateFlames(Drive& d, const Built& b, float delta)
{
    d.flameClock += delta;
    d.flame = Approach(d.flame, d.flameAsked, delta / plane::kFlameSeconds);
    const float scale = d.config->flames.size * plane::FlameScale(d.flame);
    for (const auto& flame : b.flames) {
        flame->SetAppCulled(scale <= 0.0F);
        if (scale <= 0.0F) continue;
        flame->local.scale = scale;
        RunFlameControllers(*flame, d.flameClock);
        UpdateNode(flame.get());
    }
    if (b.rocketFlames.empty()) return;
    const float rockets = d.config->rotor->flames.size * plane::FlameScale(d.flame);
    for (const auto& flame : b.rocketFlames) {
        flame->SetAppCulled(rockets <= 0.0F);
        if (rockets <= 0.0F) continue;
        flame->local.scale = rockets;
        RunFlameControllers(*flame, d.flameClock);
        UpdateNode(flame.get());
    }
}

// --- Collisions -----------------------------------------------------------------------------------------

// Actors in the rover's path take Starfield's velocity damage and are knocked down: closing speed (m/s) along
// the line to the actor.
void Harm(RE::Actor& actor, float damage, RE::Actor& driver)
{
    const auto& health = *RE::ActorValue::GetSingleton()->health;
    if (!driver.IsPlayerRef()) {
        // The engine's own way for a hit: an essential or protected companion goes down rather than die.
        static REL::Relocation<bool (*)(RE::Actor*, float, RE::Actor*)> hurt{ids::DoDamage};
        hurt(&actor, damage, &driver);
    } else if (damage >= actor.GetActorValue(health))
        actor.KillImpl(&driver, damage, true, false);
    else
        actor.ModActorValue(RE::ACTOR_VALUE_MODIFIER::kDamage, health, -damage);
}

void RamActors(Drive& d, const Built& b, RE::Actor& driver, const Basis& chassis, Vec3 origin, Vec3 velocity, float delta)
{
    for (auto it = d.struck.begin(); it != d.struck.end();) it = (it->second -= delta) <= 0 ? d.struck.erase(it) : std::next(it);
    auto* lists = RE::ProcessLists::GetSingleton();
    if (!lists || velocity.Length() < kKnockdownSpeed) return;
    // The knock-down has to come before the chassis meets the standing actor: its keyframed bones stop a dynamic
    // body dead or throw it, a ragdoll gives way. So the wheels' box is swept a tenth of a second ahead.
    // shortcut: one girth for every actor and no contact listener; tune if hits feel early on small actors.
    constexpr float kLookahead = 0.1F, kGirth = 40.0F, kHeight = 150.0F;
    const Vec3 sweep = chassis.ApplyInverse(velocity) * (kHavokToGame * kLookahead);
    const auto& health = *RE::ActorValue::GetSingleton()->health;
    for (const auto& handle : lists->highActorHandles) {
        const auto actor = handle.get();
        if (!actor || actor.get() == &driver || actor->IsDead(false) || d.struck.contains(actor->GetFormID())) continue;
        // Nobody seated in a vehicle is knocked out of it: the player at the wheel, a rider.
        if (Rides(d, actor->GetHandle()) || NpcRides(actor->GetHandle()) || (actor.get() == RE::PlayerCharacter::GetSingleton() && drive && !drive->standing))
            continue;
        const auto offset = ToVec(actor->data.location) - origin;
        const Vec3 flat{offset.x, offset.y, 0};
        if (!InPath(chassis.ApplyInverse(offset), b.pathLo, b.pathHi, sweep, kGirth) || std::abs(offset.z) > kHeight || flat.Length() < 1.0F) continue;
        const float closing = Dot(velocity, flat * (1.0F / flat.Length()));
        if (closing < kKnockdownSpeed) continue;
        const bool npc = !driver.IsPlayerRef();
        if (npc && NpcAlly(driver, *actor, false)) continue;
        d.struck[actor->GetFormID()] = 1.0F;
        if (auto* process = actor->currentProcess) process->KnockExplosion(actor.get(), ToNi(origin), closing);
        const float share = ImpactDamageFraction(closing) * RamMassScale(d.config->physics.mass) * d.config->ramDamage;
        const float damage = (npc ? std::min(share, npcdrive::kRamMost) : share) * ramDamage * actor->GetPermanentActorValue(health);
        if (damage <= 0.0F) continue;
        Harm(*actor, damage, driver);
        spdlog::debug("vehicles: struck {:08X} at {:.1f} m/s for {:.0f}", actor->GetFormID(), closing, damage);
    }
}

void ShakeCamera(float strength, Vec3 at)
{
    using Fn = void (*)(float, const RE::NiPoint3&, float, float);
    static REL::Relocation<Fn> shake{ids::ShakeCamera};
    shake(strength, ToNi(at), 0.5F, 1.0F);
}

// Touch-downs (a fall that stopped) shake the camera by the fall speed.
void Impacts(Drive& d, RE::TESObjectREFR& ref, Vec3 origin, Vec3 velocity)
{
    const auto last = std::exchange(d.lastVelocity, velocity);
    if (!std::exchange(d.haveVelocity, true)) return;
    const float fall = -last.z;
    if (fall > 4.0F && velocity.z > -1.0F) {
        if (const float shake = LandingShake(fall); shake > 0) ShakeCamera(shake, origin);
        PlayOnce(d, "landing_ground", ref.Get3D());
        Bark(d, fall > 6.0F ? "vertical_collision" : "vertical_collision_low_velocity");
    }
    // A sudden horizontal stop is a crash.
    const Vec3 lastFlat{last.x, last.y, 0}, flat{velocity.x, velocity.y, 0};
    if (lastFlat.Length() - flat.Length() > 6.0F) Bark(d, "horizontal_collision");
}

// --- Health ---------------------------------------------------------------------------------------------

// TESForm::SetDestroyed's flag; the engine sets it on a destructible reference whose health reaches 0.
constexpr std::uint32_t kDestroyedFlag = 1u << 23;
// DestructibleObjectStage::flags: the stage destroys the reference (DSTD "Destroy").
constexpr std::int8_t kStageDestroys = 0x4;

// With health off, a vehicle wrecked in a game played with it on can be driven again.
bool Destroyed(const RE::TESObjectREFR& ref) { return healthOn && (ref.GetFormFlags() & kDestroyedFlag) != 0; }

// A destructible reference's health is ExtraObjectHealth (type 0x55, its float at +0x18), as
// ExtraDataList::GetObjectHealth reads it (OG 0x96AF0, AE 1.11.240 0x28CFD0), not the items' ExtraHealth (0x25).
std::optional<float> ObjectHealth(const RE::TESObjectREFR& ref)
{
    const auto* extra = ref.extraList ? ref.extraList->GetByType(RE::EXTRA_DATA_TYPE::kObjectHealth) : nullptr;
    return extra ? std::optional(*reinterpret_cast<const float*>(reinterpret_cast<const std::byte*>(extra) + 0x18)) : std::nullopt;
}

// After the step, from Havok's own wheel state: a vehicle with half or more of its tyres inside the ground for
// kSinkSeconds has sunk (a hard landing, the ground loading under it), and their bump stops lift it out
// (CastStartsInside). Logged both ways, at most once in kSinkWarnSeconds (SinkWatch), naming the tyres.
void Sinking(Drive& d, const Built& b, float delta)
{
    const auto& wheels = d.config->wheels;
    std::size_t inside = 0;
    std::string which;
    for (std::size_t i = 0; i < wheels.size(); ++i) {
        const auto& info = b.objects->wheelsInfo[i];
        if (info.contactBodyId == havok::kInvalidBodyId || !CastStartsInside(info.currentSuspensionLength, wheels[i].suspensionLength, wheels[i].radius))
            continue;
        ++inside;
        const float side = wheels[i].trackOffset;
        which += std::format("{}{}{}", which.empty() ? "" : ", ", wheels[i].node, side < 0 ? " left" : side > 0 ? " right" : "");
    }
    const int change = d.sinking.Step(Sunk(inside, wheels.size()), delta);
    if (change > 0)
        spdlog::warn("vehicles: {} sank: {} of {} tyres ({}) start inside the ground; their bump stops push it out", d.config->editorId, inside,
            wheels.size(), which);
    else if (change < 0) spdlog::info("vehicles: {} is back on its wheels", d.config->editorId);
}

// A hard crash damages the vehicle the way a hit does (TESObjectREFR::DamageObject). `velocity` is the
// chassis' at the start of this frame, before the plugin's own pushes (boost, turning on the spot), and the last
// frame's was taken after them, so only what the physics step did counts. `cut`: the crash under way ends now, settled
// or not (ThrowOff).
void Crash(Drive& d, RE::TESObjectREFR& ref, Vec3 velocity, float delta, bool cut = false)
{
    if (!healthOn || !d.haveVelocity) return;
    const float change = cut ? d.crash.Cut(velocity) : d.crash.Step(d.lastVelocity, velocity, delta);
    const float damage = CrashDamage(change, d.config->health, !d.config->leanNode.empty());
    if (damage <= 0.0F || GodMode()) return;
    DamageUnresisted(ref, damage);
    const Vec3 from = d.crash.from, to = d.crash.to;
    spdlog::info("vehicles: {} crashed for {:.0f} damage ({:.0f} of {} left): {:.0f} km/h level {:+.1f} m/s up -> {:.0f} km/h {:+.1f} m/s up",
        d.config->editorId, damage, ObjectHealth(ref).value_or(-1.0F), d.config->health, Vec3{from.x, from.y, 0}.Length() * 3.6F, from.z,
        Vec3{to.x, to.y, 0}.Length() * 3.6F, to.z);
}

using StoreObjectDamageFn = void (*)(void*, float, RE::bhkNPCollisionObject*, RE::bhkNPCollisionObject*, RE::TESObjectREFR*, RE::TESObjectREFR*);
StoreObjectDamageFn originalStoreObjectDamage = nullptr;

// The engine's physics damage (GameIDs.h StoreObjectDamageHelper) takes about 100 off a destructible reference for
// each contact against anything of 100 kg or more (the ground too) that changes its speed by 7 m/s, whatever its
// health; a chassis bottoming out on a bump makes several at once. A vehicle's crashes are the plugin's (Crash), so
// the engine's skip it; what it hits still takes them. Runs where the engine handles contacts: configs is read-only.
void StoreObjectDamage(void* listener, float speed, RE::bhkNPCollisionObject* hit, RE::bhkNPCollisionObject* other, RE::TESObjectREFR* hitRef,
    RE::TESObjectREFR* otherRef)
{
    if (hitRef && ConfigOf(hitRef)) return;
    originalStoreObjectDamage(listener, speed, hit, other, hitRef, otherRef);
}

using DestructibleDamageFn = void (*)(RE::BGSDestructibleObjectForm*, RE::TESObjectREFR*, float, bool);
DestructibleDamageFn originalDestructibleDamage = nullptr;

// The projectile thread cannot walk the live NPC drives.
std::mutex ridersMutex;
std::vector<std::uint32_t> hostileHulls;
// The vehicle the player sits in or commands (0 none): the one god mode spares.
std::uint32_t playerHull = 0;
// The NPCs riding a whole vehicle of full `armor` (an enclosed hull). Bullets stop on the hull, but an explosion's
// damage reaches everyone in its radius, the hull's crew too; DoDamage drops theirs.
std::vector<std::uint32_t> shieldedCrew;
bool HostileHull(std::uint32_t id)
{
    const std::lock_guard lock(ridersMutex);
    return std::ranges::contains(hostileHulls, id);
}
bool PlayerHull(std::uint32_t id)
{
    const std::lock_guard lock(ridersMutex);
    return id == playerHull;
}

// The shields that have been hit, by vehicle, and the clock they charge on (Update: it stops with the game's menus).
std::mutex shieldsMutex;
std::unordered_map<std::uint32_t, shield::Shield> shields;
std::atomic<double> playSeconds{0};
// The damage is an exact amount for the hull (DamageUnresisted): a repair's, a fall's, a crash's.
thread_local bool pastShield = false;

float PastShield(std::uint32_t id, const shield::Spec& spec, float damage)
{
    if (spec.strength <= 0 || pastShield) return damage;
    const double now = playSeconds.load(std::memory_order_relaxed);
    const std::lock_guard lock(shieldsMutex);
    return shield::Absorb(shields.try_emplace(id, shield::Full(spec, now)).first->second, spec, damage, now);
}

std::optional<float> ShieldShare(std::uint32_t id, const shield::Spec& spec)
{
    if (spec.strength <= 0) return std::nullopt;
    const std::lock_guard lock(shieldsMutex);
    const auto found = shields.find(id);
    return found == shields.end() ? 1.0F : shield::Charge(found->second, spec, playSeconds.load(std::memory_order_relaxed)) / spec.strength;
}

// Every damage a destructible reference takes ends here (GameIDs.h DestructibleDamageObject). Durability and armor lessen all but
// the burning (selfDamage), whose time is its own. A base with several wrecks is damaged by its variant's data, picked by
// the reference's id. The engine saves a model swap as a form and the index of its destruction stage, so the swap is
// given the variant's form: a load then finds the variant's model. May run off the main thread.
void DestructibleDamage(RE::BGSDestructibleObjectForm* form, RE::TESObjectREFR* ref, float damage, bool selfDamage)
{
    if (const auto* config = ref ? ConfigOf(ref) : nullptr) {
        if ((config->airship && InvulnerableAirship()) || (GodMode() && PlayerHull(ref->GetFormID())) || (!selfDamage && ref->GetFormID() == sparedMech.load(std::memory_order_relaxed))) return;
        if (!selfDamage) {
            damage = PastShield(ref->GetFormID(), config->shield, damage * config->damageTaken / durability.load(std::memory_order_relaxed));
            if (config->shield.strength > 0 && damage <= 0) return;
        }
        if (const auto found = wreckVariants.find(ref->GetObjectReference()); found != wreckVariants.end()) {
            if (const auto pick = ref->GetFormID() % (found->second.size() + 1); pick > 0) {
                const auto& variant = found->second[pick - 1];
                originalDestructibleDamage(variant.destructible, ref, damage, selfDamage);
                // ExtraModelSwap (SetModelSwap: OG 0x95870, AE 1.11.240 0x28BBE0): the model at +0x18, its form at +0x20.
                if (auto* swap = ref->extraList ? ref->extraList->GetByType(RE::EXTRA_DATA_TYPE::kModelSwap) : nullptr)
                    *reinterpret_cast<RE::TESForm**>(reinterpret_cast<std::byte*>(swap) + 0x20) = variant.form;
                return;
            }
        }
    }
    originalDestructibleDamage(form, ref, damage, selfDamage);
}

// A blast's physical damage names the same resistance as a bullet's, so the blast's own call says it is one.
thread_local int inBlast = 0;
// The plugin's own damage (crashes, a rider's share, a repair's or a fall's exact amount) is no hit: DamageUnresisted.
thread_local bool unresisted = false;
// The blast whose targets, and the melee attacker whose swing, this thread is dealing damage for.
thread_local const RE::Explosion* blastNow = nullptr;
thread_local const RE::Actor* swinging = nullptr;

using ObjectHitFn = void* (*)(RE::Actor*, std::uintptr_t);
ObjectHitFn originalObjectHit = nullptr;
void* ObjectHit(RE::Actor* attacker, std::uintptr_t equipIndex)
{
    const auto* before = std::exchange(swinging, attacker);
    auto* hit = originalObjectHit(attacker, equipIndex);
    swinging = before;
    return hit;
}

using ProcessTargetsFn = void (*)(RE::Explosion*);
ProcessTargetsFn originalProcessTargets = nullptr;
void ProcessTargets(RE::Explosion* blast)
{
    ++inBlast;
    const auto* before = std::exchange(blastNow, blast);
    if (const auto* object = blast ? blast->GetObjectReference() : nullptr)
        if (const auto* base = object->As<RE::BGSExplosion>(); base && base->data.damage >= ballistics::kTrackBlastAlone) {
            auto* owner = blast->GetActorOwner();
            vats::Exploded(ToVec(blast->data.location), owner ? static_cast<RE::TESObjectREFR*>(owner)->GetHandle() : RE::ObjectRefHandle{});
        }
    originalProcessTargets(blast);
    blastNow = before;
    --inBlast;
}

DamageKind KindOf(const RE::ActorValueInfo* resistance)
{
    const auto* values = RE::ActorValue::GetSingleton();
    if (!resistance || !values) return DamageKind::kOther;
    if (resistance == values->damageResistance) return inBlast ? DamageKind::kExplosive : DamageKind::kBallistic;
    if (resistance == values->energyResistance || resistance == values->electricalResistance) return DamageKind::kEnergy;
    if (resistance == values->fireResistance) return DamageKind::kFire;
    if (resistance == values->radExposureResistance) return DamageKind::kRadiation;
    return DamageKind::kOther;
}

// GameIDs.h ResistDamageObject: the catalog's `resist` for the hit's kind, before DestructibleDamage's durability and mods.
using ResistDamageFn = void (*)(RE::BGSDestructibleObjectForm*, RE::TESObjectREFR*, const RE::ActorValueInfo*, float, bool);
ResistDamageFn originalResistDamage = nullptr;
void ResistDamage(RE::BGSDestructibleObjectForm* form, RE::TESObjectREFR* ref, const RE::ActorValueInfo* resistance, float damage, bool selfDamage)
{
    if (const auto* config = !selfDamage && !unresisted && ref ? ConfigOf(ref) : nullptr) {
        const auto kind = KindOf(resistance);
        // A shot's plate was found as it struck (armor::Judge).
        if (config->ballistics && ((blastNow && !armor::LetsBlast(*ref, *blastNow)) || (swinging && !blastNow && !armor::LetsSwing(*ref, *swinging, damage)))) damage = 0;
        else if (config->armorStopsBlasts && kind == DamageKind::kExplosive) damage = 0;
        else if (config->resist.always || resistances.load(std::memory_order_relaxed)) damage = Resisted(damage, kind, config->resist);
    }
    originalResistDamage(form, ref, resistance, damage, selfDamage);
}

// A wreck with no model of its own is charred: vanilla's CritFireCharFXS (a fire kill's), which settles at 40% for as
// long as it plays. The engine drops shader effects with the 3D, so ScanWrecks puts it back.
RE::TESEffectShader* CharShader()
{
    static auto* const shader = fusionframework::forms::LookupForm<RE::TESEffectShader>(0x145365, "Fallout4.esm");
    return shader;
}

// Calls `each` with every live char effect on `ref`.
template <class Each>
void ForCharEffects(RE::TESObjectREFR& ref, Each&& each)
{
    auto* lists = RE::ProcessLists::GetSingleton();
    if (!lists || !CharShader()) return;
    const auto handle = ref.GetHandle();
    lists->ForEachShaderEffect([&](RE::ShaderReferenceEffect* effect) {
        if (effect->effectData == CharShader() && effect->target == handle && !effect->finished) each(*effect);
        return RE::BSContainer::ForEachResult::kContinue;
    });
}

constexpr float kWreckScanSeconds = 1.0F, kWreckScanRadius = 20000.0F;
float wreckScan = 0;

const RE::NiAVObject* TopOf(const RE::NiAVObject* node);
std::unordered_map<std::uint32_t, MissingModel> missingModels;

// An attached cell can finish loading without giving a vehicle its model. Give normal streaming two
// full scans first. Never disable a live vehicle to reload it: a save can capture that disabled state.
void RecoverModels(RE::TES& tes, const std::vector<RE::ObjectRefHandle>& missing)
{
    decltype(missingModels) waiting;
    for (const auto& handle : missing) {
        const auto ref = handle.get();
        if (!ref || ref->IsDeleted() || ref->IsDisabled() || Destroyed(*ref)) continue;
        auto* cell = ref->GetParentCell();
        if (!cell || !cell->IsAttached() || repair::Precombined(*ref)) continue;
        const auto id = ref->GetFormID();
        const auto [entry, first] = waiting.try_emplace(id, missingModels[id]);
        if (!first) continue;
        auto& state = entry->second;
        // ModelLoader::IsReferenceQueued reads modelState == 1 on both runtimes.
        if (!state.Retry(ref->modelState == 1)) {
            if (state.scans == 10) spdlog::warn("vehicles: {:08X} still missing in attached cell {:08X} (state {}, requested {})",
                id, cell->GetFormID(), ref->modelState, state.requested);
            continue;
        }
        if (const auto* root = ref->Get3D()) {
            if (!tes.objRoot || TopOf(root) == TopOf(tes.objRoot)) continue;
            static REL::Relocation<void (*)(RE::TESObjectCELL*, RE::TESObjectREFR*, bool)> add{ids::CellAddReference};
            spdlog::warn("vehicles: reattaching detached model {:08X} in cell {:08X}", id, cell->GetFormID());
            add(cell, ref.get(), false);
        } else {
            static REL::Relocation<void**> loader{ids::ModelLoader};
            static REL::Relocation<unsigned (*)(RE::TES*, RE::TESObjectCELL*, const RE::NiPoint3*)> priority{ids::GetCellPriority};
            static REL::Relocation<void (*)(void*, RE::TESObjectREFR*, unsigned, bool)> queue{ids::QueueReference};
            if (!*loader) continue;
            spdlog::warn("vehicles: requesting missing model {:08X} in cell {:08X} (state {})", id, cell->GetFormID(), ref->modelState);
            queue(*loader, ref.get(), priority(&tes, cell, nullptr), false);
        }
    }
    missingModels.swap(waiting);
}

// Every second, the vehicles in range: a wreck nothing holds up comes down (TendWreck), one with no model of its own is
// charred again, and any vehicle left past the engine's upright limit (10 degrees) has its reference set level, or it can
// be neither aimed at nor got into (Upright).
// The engine copies a moving body's turn onto its reference (TESObjectREFR::TransChangeCallback: a motorcycle wrecked on
// its side), and Ground sets one on slopes of up to 22 degrees (a restored van). Only the reference turns;
// the 3D lies as it is until it is reloaded.
void TendWreck(RE::TESObjectREFR& ref);
void ScanWrecks(RE::PlayerCharacter& player, float delta)
{
    if ((wreckScan -= delta) > 0) return;
    wreckScan = kWreckScanSeconds;
    auto* tes = RE::TES::GetSingleton();
    if (!tes) return;
    static auto* settings = RE::GameSettingCollection::GetSingleton();
    static auto* uprightAngle = settings ? settings->GetSetting("fFurnitureUprightAngle") : nullptr;
    const float limit = uprightAngle ? uprightAngle->GetFloat() : 0.0F;
    std::vector<RE::ObjectRefHandle> bare, lying, vehicles, missing;
    const auto* scene = TopOf(tes->objRoot);
    tes->ForEachReferenceInRange(player.data.location, kWreckScanRadius, [&](RE::TESObjectREFR* ref) {
        if (ref) mods::ObserveCloth(*ref);
        if (!ConfigOf(ref)) return RE::BSContainer::ForEachResult::kContinue;
        auto* root = ref->Get3D();
        if (!ref->IsDeleted() && !ref->IsDisabled() && ref->data.location.GetDistance(player.data.location) < kExteriorCellUnits &&
            (!root || (scene && TopOf(root) != scene)))
            missing.push_back(ref->GetHandle());
        if (root) {
            vehicles.push_back(ref->GetHandle());
            const bool driven = drive && drive->handle == ref->GetHandle();
            if (!driven && !Upright(ref->data.angle.x, ref->data.angle.y, limit)) lying.push_back(ref->GetHandle());
            if (Destroyed(*ref) && CharShader() && !hulked.contains(ref->GetObjectReference())) {
                bool charred = false;
                ForCharEffects(*ref, [&](RE::ShaderReferenceEffect&) { charred = true; });
                if (!charred) bare.push_back(ref->GetHandle());
            }
        }
        return RE::BSContainer::ForEachResult::kContinue;
    });
    // QueueReference and AddReference must run outside the cell's reference lock.
    RecoverModels(*tes, missing);
    for (const auto& handle : vehicles)
        if (auto ref = handle.get()) TendWreck(*ref);
    for (const auto& handle : bare)
        if (auto ref = handle.get()) ref->ApplyEffectShader(CharShader(), -1.0F);
    for (const auto& handle : lying)
        if (auto ref = handle.get(); ref && ref->Get3D()) {
            ref->SetAngleOnReference({0, 0, Heading(FromNi(ref->Get3D()->world.rotate).c1)});
            spdlog::info("vehicles: {:08X} lay past the upright limit; its reference is set level so it can be aimed at", ref->GetFormID());
        }
}

// The engine's own destruction (DEST) for a catalog FURN, from its catalog health: weapons, explosions and melee
// then damage its references, the engine keeps their health (ExtraObjectHealth, saved with the game), burns them down,
// shows the model's damage stages and sets off the explosion at 0. A reference is flagged destructible when it is
// created or loaded (TESObjectREFR::InitItemImpl) if its base has stages, so this runs at data ready. On the game's
// heap: the engine frees a form's DEST with it. `wreck` (the catalog's STAT, not owned) is the destroying stage's
// replacement model: the engine swaps the reference's 3D to it (ExtraModelSwap, saved) as it does a vanilla car's hulk.
void MakeDestructible(RE::BGSDestructibleObjectForm& destructible, const Config& config, RE::BGSExplosion* explosion, RE::BGSModelMaterialSwap* wreck)
{
    // A mount keeps its rig. The engine saves the zero-health flag that holds it down until a Stimpak clears it.
    const bool creature = IsCreature(config);
    const auto table = DamageStages(config.health);
    auto** stages = RE::calloc<RE::DestructibleObjectStage*>(table.size());
    for (std::size_t i = 0; i < table.size(); ++i) {
        auto* stage = RE::calloc<RE::DestructibleObjectStage>(1);
        stage->healthPercentage = table[i].percent;
        stage->modelDamageStage = table[i].modelStage;
        stage->selfDamagePerSecond = creature ? 0 : table[i].burnPerSecond;
        if (table[i].destroys) {
            stage->flags = kStageDestroys;
            stage->explosion = creature ? nullptr : explosion;
            stage->replacementModel = creature ? nullptr : wreck;
        }
        stages[i] = stage;
    }
    auto* data = RE::calloc<RE::DestructibleObjectData>(1);
    data->health = config.health;
    data->numStages = static_cast<std::int8_t>(table.size());
    data->stagesArray = stages;
    if (destructible.data) spdlog::info("vehicles: {}'s own destruction data gives way to its catalog health", config.editorId);
    destructible.data = data;
}

// --- Audio / FX -----------------------------------------------------------------------------------------

const SoundForms* SoundOf(const Drive& d, const char* name)
{
    const auto it = d.assets->sounds.find(name);
    return it == d.assets->sounds.end() ? nullptr : &it->second;
}

void PlayOnce(const Drive& d, const char* name, RE::NiAVObject* at)
{
    if (const auto* sound = SoundOf(d, name)) StartSound(sound->start, at, Ridden(d));
}

// The engine ends the sounds that follow a 3D it replaces: stopped and forgotten, they start again on the new one.
void ForgetLoops(std::unordered_map<std::string, RE::BSSoundHandle>& loops)
{
    for (auto& [name, loop] : loops) loop.Stop();
    loops.clear();
}

void HoldVoice(const std::string& name, RE::BSSoundHandle& voice, const Assets& assets, const RE::NiAVObject& root)
{
    const auto* audio = RE::BSAudioManager::GetPlatformSingleton();
    const float distance = audio && audio->m_listener ? (ToVec(root.world.translate) - ToVec(audio->m_listener->m_listenerPosition)).Length() : 0.0F;
    const float share = gunfire::HoldSound(voice, assets.sounds.at(name).start, distance);
    spdlog::debug("vehicles: {} held at the listener: sound {}, playing {}, {:.0f} away, volume {:.2f}", name, voice.soundID, voice.IsPlaying(), distance, share);
}

void FollowVoice(const std::string& name, RE::BSSoundHandle& voice, const RE::NiAVObject& node)
{
    gunfire::FollowSound(voice, node);
    spdlog::debug("vehicles: {} follows its new 3D: sound {}, playing {}", name, voice.soundID, voice.IsPlaying());
}

void HoldLoops(std::unordered_map<std::string, RE::BSSoundHandle>& loops, const Assets& assets, const RE::NiAVObject& root)
{
    for (auto& [name, loop] : loops) HoldVoice(name, loop, assets, root);
}

// Before the vehicle leaves its world: everything it sounds plays on until UpdateAudio takes it over (FollowEngine), or
// StopEffects ends it.
void HoldEngine(Drive& d, const RE::NiAVObject& root)
{
    HoldLoops(d.loops, *d.assets, root);
    if (d.starting) HoldVoice("engine_start", d.starting->first, *d.assets, root);
    d.loopsHeld = true;
}

void FollowEngine(Drive& d, const Built& b, const RE::NiAVObject& root)
{
    for (auto& [name, loop] : d.loops) {
        const RE::NiAVObject* at = name == "lift" && b.liftArms ? b.liftArms.get() : &root;
        for (std::size_t i = 0; i < kTireSounds.size() && i < b.wheels.size(); ++i)
            if (name == kTireSounds[i]) at = b.wheels[i].node.get();
        FollowVoice(name, loop, *at);
    }
    if (d.starting) FollowVoice("engine_start", d.starting->first, root);
    d.loopsHeld = false;
}

// The loops of a ship that runs on with nobody at its helm, as the player leaves or takes it: `now` ridden or not, one
// hearing fades into the other.
void RehearLoops(std::unordered_map<std::string, RE::BSSoundHandle>& loops, bool& ridden, bool now, const Assets& assets, RE::NiAVObject* at)
{
    constexpr std::uint16_t kFadeMs = 400;
    if (std::exchange(ridden, now) == now) return;
    for (auto& [name, loop] : loops) {
        loop.FadeOutAndRelease(kFadeMs);
        loop = StartSound(assets.sounds.at(name).start, at, now, kFadeMs);
    }
}

// A looping VWWD sound: started when `on` turns true, stopped (and its stop sound played) when it turns false.
void Loop(Drive& d, const char* name, bool on, RE::NiAVObject* at, float pitch = 1.0F)
{
    const auto* sound = SoundOf(d, name);
    if (!sound) return;
    auto found = d.loops.find(name);
    if (on && found == d.loops.end()) found = d.loops.emplace(name, StartSound(sound->start, at, Ridden(d))).first;
    if (on) {
        if (pitch != 1.0F || std::string_view(name) == "motor" || std::string_view(name) == "idle") found->second.SetFrequency(pitch);
        return;
    }
    if (found == d.loops.end()) return;
    found->second.Stop();
    d.loops.erase(found);
    StartSound(sound->stop, at, Ridden(d));
}

// The saw blades (Saws): spun up while fire is held, guns or none, and cutting near full speed.
// What a held Ripper does over its base damage, as the Pip-Boy shows it: the player's Strength and melee perks (Big Leagues).
float RipperMult()
{
    static auto* ripper = fusionframework::forms::LookupForm<RE::TESObjectWEAP>(0x0FA2F6, "Fallout4.esm");
    if (!ripper || ripper->weaponData.attackDamage == 0) return 1.0F;
    const RE::BGSObjectInstanceT<RE::TESObjectWEAP> held{ripper, nullptr};
    return RE::CombatFormulas::GetWeaponDisplayDamage(held, nullptr, 1.0F) / ripper->weaponData.attackDamage;
}

void UpdateSaws(Drive& d, RE::Actor& driver, RE::TESObjectREFR& ref, float delta)
{
    const auto& saws = d.config->saws;
    if (saws.nodes.empty()) return;
    constexpr float kSpinUpSeconds = 0.4F, kCutsAt = 0.6F, kCutSeconds = 0.2F;
    const bool on = d.fireDown && d.powered && !d.mine;
    auto* root = ref.Get3D();
    Loop(d, "saws", on, root);
    d.sawSpeed = std::clamp(d.sawSpeed + (on ? delta : -delta) / kSpinUpSeconds, 0.0F, 1.0F);
    d.sawCut -= delta;
    if (d.sawSpeed <= 0) return Loop(d, "saws_cutting", false, root);
    std::vector<Vec3> hubs;
    for (const auto& name : saws.nodes)
        if (auto* node = Find(ref, name)) {
            node->local.rotate = ToNi(Compose(FromNi(node->local.rotate), RotateZ(-d.sawSpeed * saws.rpm / 60.0F * 2.0F * kPi * delta)));
            UpdateNode(node);
            hubs.push_back(ToVec(node->world.translate));
        }
    if (d.sawCut > 0) return;
    auto* lists = RE::ProcessLists::GetSingleton();
    bool cutting = false;
    const float hit = saws.damage * kCutSeconds * ramDamage * (driver.IsPlayerRef() ? RipperMult() : 1.0F);
    if (lists && d.sawSpeed >= kCutsAt)
        for (const auto& handle : lists->highActorHandles) {
            const auto actor = handle.get();
            if (!actor || actor.get() == &driver || actor->IsDead(false) || Rides(d, actor->GetHandle()) || NpcRides(actor->GetHandle())) continue;
            if (std::ranges::none_of(hubs, [&](Vec3 hub) { return SawCuts(hub, saws.radius, ToVec(actor->data.location)); })) continue;
            cutting = true;
            if (hit > 0) Harm(*actor, hit, driver);
        }
    d.sawCut = cutting ? kCutSeconds : 0.0F;
    Loop(d, "saws_cutting", cutting, root);
}

// Ends every loop with its stop sound (the motor's engine-off).
void StopLoops(Drive& d)
{
    auto ref = d.handle.get();
    std::vector<std::string> names;
    for (const auto& [name, handle] : d.loops) names.push_back(name);
    for (const auto& name : names) Loop(d, name.c_str(), false, ref ? ref->Get3D() : nullptr);
}

RE::ObjectRefHandle Place(RE::TESBoundObject* base, RE::TESObjectREFR& near, Vec3 at, RE::NiPoint3 angles, bool persistent)
{
    auto* cell = near.GetParentCell();
    auto* data = RE::TESDataHandler::GetSingleton();
    if (!base || !cell || !data) return {};
    RE::NEW_REFR_DATA create;
    create.location = ToNi(at);
    create.direction = angles;
    create.object = base;
    create.forcePersist = persistent;
    if (cell->IsInterior()) create.interior = cell;
    else create.world = cell->worldSpace;
    return data->CreateReferenceAtLocation(create);
}

void Remove(RE::ObjectRefHandle handle)
{
    if (auto ref = handle.get()) {
        ref->Disable();
        ref->SetDelete(true);
    }
}

// --- Headlights -----------------------------------------------------------------------------------------
//
// Each lit vehicle's light, by the vehicle's FormID: the FormID of its catalog LIGH placed at the middle of its lamps
// (0 until the next driven frame places it). Driven or parked, a vehicle stays lit until its lights are switched
// off, its core runs dry while driven, or it is wrecked or gone. Kept in the co-save.
std::unordered_map<std::uint32_t, std::uint32_t> lit;
// The co-save handler may run off the main thread.
std::recursive_mutex lightsLock;
constexpr std::uint32_t kLightsRecord = 'LITE';

bool Lit(const RE::TESObjectREFR& vehicle)
{
    const std::scoped_lock guard(lightsLock);
    return lit.contains(vehicle.GetFormID());
}

void RemoveLight(std::uint32_t light)
{
    if (auto* ref = light ? RE::TESForm::GetFormByID<RE::TESObjectREFR>(light) : nullptr) {
        ref->Disable();
        ref->SetDelete(true);
    }
}

// The shapes under `node` (the lens shapes cut out of the model) take `emit`, on this vehicle's 3D alone:
// each lighting property's constructor allocates its own emit colour (kOwnEmit), and a clone copies the values into its
// own (CopyMembers). The deferred prepass, though, records the colour into the pass's command buffer when it builds the
// pass and replays that, never reading it again, so a later write would never show. It records one only for a property
// with kOwnEmit (BSDFPrePassShader::CreateCommandBuffer), so a lens gives the flag up and keeps the same colour, which
// nothing else points at (the engine no longer frees its 12 bytes when the model unloads). SetFlag dirties the passes;
// they are rebuilt without a command buffer, and the prepass reads the colour every draw from then on
// (BSDFPrePassShader::SetupGeometry). A material swap (a paint job) writes its BGSM's emittance through the same
// pointer (BSShaderData::SetupDataLightingShader), so it stays on this vehicle. A property on external emittance
// shares a colour with its source and is left alone. Returns the shapes written.
int Glow(RE::TESObjectREFR& vehicle, const char* node, Emit emit)
{
    using Flag = RE::BSShaderProperty::EShaderPropertyFlag;
    auto* root = vehicle.Get3D();
    auto* lenses = root ? root->GetObjectByName(RE::BSFixedString(node)) : nullptr;
    if (!lenses) return 0;
    int written = 0;
    RE::BSVisit::TraverseScenegraphGeometries(lenses, [&](RE::BSGeometry* geometry) {
        auto* shader = netimmerse_cast<RE::BSLightingShaderProperty*>(geometry->properties[1].get());
        if (shader && shader->emitColor && shader->flags.none(Flag::kExternalEmittance)) {
            shader->SetFlag(Flag::kOwnEmit, false);
            *shader->emitColor = RE::NiColor(emit.colour.x, emit.colour.y, emit.colour.z);
            shader->emitColorScale = emit.scale;
            ++written;
        }
        return RE::BSVisitControl::kContinue;
    });
    return written;
}

// An airship's spotlights: add-on lights of its model, so they fly with it whoever or whatever does. Culling their nodes
// hides the beams only; a light is put out by its dimmer, read from each newly loaded 3D, where it is on.
struct Spotlights {
    RE::NiPointer<RE::NiAVObject> root;
    std::vector<std::pair<RE::NiPointer<RE::NiLight>, float>> lights;
    // What turns with each searchlight about its post (a vertical line through `pivot`, in their parent's frame).
    struct Swept {
        RE::NiPointer<RE::NiAVObject> node;
        RE::NiTransform rest;
        Vec3 pivot;
        std::size_t lamp = 0;
    };
    std::vector<Swept> swept;
    bool sweptFound = false, atRest = true;
};

// The lamp's yoke and head make_prydwen.py puts on each searchlight's post, numbered as `airship.spotlights`.
void Sweep(Spotlights& found, RE::NiAVObject& root, const Airship& a, bool on)
{
    if (!std::exchange(found.sweptFound, true))
        for (std::size_t lamp = 0; lamp < a.spotlights.size(); ++lamp) {
            auto* yoke = root.GetObjectByName(RE::BSFixedString(std::format("LampSwivel{}", lamp)));
            for (auto* node : {root.GetObjectByName(RE::BSFixedString(a.spotlights[lamp])), yoke,
                     root.GetObjectByName(RE::BSFixedString(std::format("LampHead{}", lamp)))})
                if (node) found.swept.push_back({RE::NiPointer<RE::NiAVObject>{node}, node->local, ToVec((yoke ? yoke : node)->local.translate), lamp});
        }
    const bool sweeping = on && searchlightSweep;
    if (!sweeping && std::exchange(found.atRest, true)) return;
    found.atRest = !sweeping;
    const double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    for (auto& [node, rest, pivot, lamp] : found.swept) {
        const auto turn = AxisRotation({0, 0, 1}, sweeping ? airship::SpotlightSweep(now, lamp) : 0.0F);
        const Vec3 from = ToVec(rest.translate);
        const Vec3 off{from.x - pivot.x, from.y - pivot.y, 0};
        node->local.rotate = ToNi(Compose(turn, FromNi(rest.rotate)));
        node->local.translate = ToNi(Vec3{pivot.x, pivot.y, from.z} + turn.Apply(off));
        UpdateNode(node.get());
    }
}
std::unordered_map<std::uint32_t, Spotlights> spotlights;

void ShowSpotlights(RE::TESObjectREFR& vehicle, bool on)
{
    const auto* config = ConfigOf(&vehicle);
    auto* root = vehicle.Get3D();
    if (!config || !config->airship || config->airship->spotlights.empty()) return;
    if (!root) {
        spotlights.erase(vehicle.GetFormID());
        return;
    }
    auto& found = spotlights[vehicle.GetFormID()];
    if (found.root.get() != root) found = {};
    found.root.reset(root);
    const bool first = found.lights.empty();
    const auto collect = [&](auto& self, RE::NiAVObject* object) -> void {
        if (auto* light = netimmerse_cast<RE::NiLight*>(object)) found.lights.emplace_back(light, light->dimmer);
        if (auto* node = object->IsNode())
            for (auto& child : node->children)
                if (child) self(self, child.get());
    };
    for (const auto& name : config->airship->spotlights) {
        auto* node = root->GetObjectByName(RE::BSFixedString(name));
        if (!node) continue;
        if (first) collect(collect, node);
        node->SetAppCulled(!on);
    }
    for (auto& [light, dimmer] : found.lights) light->dimmer = on ? dimmer : 0.0F;
    Sweep(found, *root, *config->airship, on);
    if (first && !found.lights.empty()) spdlog::info("vehicles: {} has {} spotlight lights", config->editorId, found.lights.size());
}

int ShowLenses(RE::TESObjectREFR& vehicle, bool on)
{
    ShowSpotlights(vehicle, on);
    return Glow(vehicle, kLensNode, LensEmit(on));
}

// A loaded vehicle's lenses as its lights are (its 3D is built dark).
void EnsureLamps(RE::TESObjectREFR& vehicle, const Config& config)
{
    if (!config.fx.lamps.at.empty() || config.airship) ShowLenses(vehicle, Lit(vehicle));
}

int PutOut(RE::TESObjectREFR& vehicle)
{
    const std::scoped_lock guard(lightsLock);
    if (const auto found = lit.find(vehicle.GetFormID()); found != lit.end()) {
        RemoveLight(found->second);
        lit.erase(found);
    }
    return ShowLenses(vehicle, false);
}

// A vehicle that leaves its world stays lit. Its light is a reference of its own, which would stay behind: MoveHeadlight
// places it again there.
void LeaveLight(const RE::TESObjectREFR& vehicle)
{
    const std::scoped_lock guard(lightsLock);
    if (const auto found = lit.find(vehicle.GetFormID()); found != lit.end()) RemoveLight(std::exchange(found->second, 0));
}

// A spot light shines along its node's +X (NiSpotLight::UpdateWorldData; the shadow camera,
// BSShadowFrustumLight::UpdateCamerasI, copies the light's world rotation and looks down +X). A placed LIGH hangs its
// light under its root unturned (TESObjectLIGH::GenDynamic), so the root is BeamBasis: +X forward and dipped toward
// the road. Its angle says the same, level, on level ground, for the 3D the engine builds from it after a load.
void MoveHeadlight(RE::TESObjectREFR& ref, const Config& config, const Assets& forms, const Basis& chassis, Vec3 origin)
{
    const std::scoped_lock guard(lightsLock);
    const auto found = lit.find(ref.GetFormID());
    if (found == lit.end() || !forms.headlight) return;
    const Vec3 lamps = LampsCentre(config.fx.lamps);
    Vec3 at = origin + chassis.Apply(lamps);
    Basis axes = chassis;
    if (auto* root = config.fx.lamps.node.empty() ? nullptr : ref.Get3D())
        if (auto* node = root->GetObjectByName(RE::BSFixedString(config.fx.lamps.node))) {
            at = ToVec(node->world.translate);
            axes = FromNi(node->world.rotate);
        }
    const float heading = Heading(axes.c1) - kPi / 2.0F;
    auto* light = found->second ? RE::TESForm::GetFormByID<RE::TESObjectREFR>(found->second) : nullptr;
    if (!light) {
        if (auto placed = Place(forms.headlight, ref, at, {0, 0, heading}).get()) found->second = placed->GetFormID();
        return;
    }
    // Placed in the cell it was switched on in, it follows the vehicle into each cell it reaches, or it unloads with the
    // cell it left.
    const bool recell = ExteriorCell(ToVec(light->data.location)) != ExteriorCell(at);
    light->SetLocationOnReference(ToNi(at));
    light->SetAngleOnReference({0, 0, heading});
    if (const auto* cell = light->GetParentCell(); recell && cell && cell->IsExterior()) UpdateParentCell(light);
    if (auto* node = light->Get3D()) {
        const auto* ligh = forms.headlight->As<RE::TESObjectLIGH>();
        node->local.translate = ToNi(at);
        // A boat's lamp is that high over the water, not over its keel; a hover car's, over the ground under it.
        const float height = lamps.z - (config.boat ? config.boat->draft : 0.0F) + (config.hover ? config.hover->height : 0.0F);
        node->local.rotate = ToNi(BeamBasis(axes, BeamDip(height, ligh ? static_cast<float>(ligh->data.radius) : 0.0F)));
        UpdateNode(node);
    }
}

void SetHeadlights(Drive& d, bool on, RE::NiAVObject* root)
{
    const std::scoped_lock guard(lightsLock);
    auto ref = d.handle.get();
    if (!ref || on == Lit(*ref)) return;
    PlayOnce(d, on ? "headlight_on" : "headlight_off", root);
    if (on) lit.emplace(ref->GetFormID(), 0);
    const int lenses = on ? ShowLenses(*ref, true) : PutOut(*ref);
    spdlog::info("vehicles: {} headlights {}, {} lens shapes written", d.config->editorId, on ? "on" : "off", lenses);
}

// Every frame: a lit vehicle that is wrecked or gone goes dark; the others keep their lenses lit (a 3D loaded or rebuilt
// since is dark).
void KeepLights()
{
    const std::scoped_lock guard(lightsLock);
    // An unloaded airship's 3D is held by its entry alone: an unlit ship is never shown again to drop it.
    std::erase_if(spotlights, [](const auto& entry) { return entry.second.root && entry.second.root->refCount == 1; });
    for (auto it = lit.begin(); it != lit.end();) {
        auto* vehicle = RE::TESForm::GetFormByID<RE::TESObjectREFR>(it->first);
        // An unloaded temporary vehicle may be gone from the form table for now (ScanTrailers' rule), its light with it.
        if (!vehicle || (!vehicle->IsDeleted() && !Destroyed(*vehicle))) {
            if (vehicle) ShowLenses(*vehicle, true);
            ++it;
            continue;
        }
        RemoveLight(it->second);
        ShowLenses(*vehicle, false);
        it = lit.erase(it);
    }
}

void SaveLights(const F4SE::SerializationInterface* serial)
{
    const std::scoped_lock guard(lightsLock);
    if (!serial->OpenRecord(kLightsRecord, 1)) return;
    for (const auto& [vehicle, light] : lit) {
        serial->WriteRecordData(vehicle);
        serial->WriteRecordData(light);
    }
}

bool LoadLights(const F4SE::SerializationInterface* serial, std::uint32_t type, std::uint32_t version, std::uint32_t length)
{
    const std::scoped_lock guard(lightsLock);
    if (type != kLightsRecord) return false;
    if (version != 1) return true;
    std::uint32_t vehicle = 0, light = 0;
    for (std::uint32_t read = 0; read + 8 <= length; read += 8) {
        if (serial->ReadRecordData(vehicle) != 4 || serial->ReadRecordData(light) != 4) break;
        // A vehicle from a plugin no longer loaded is dropped; a light that did not resolve is placed again.
        if (const auto resolved = serial->ResolveFormID(vehicle)) lit[*resolved] = serial->ResolveFormID(light).value_or(0);
    }
    return true;
}

void RevertLights()
{
    const std::scoped_lock guard(lightsLock);
    lit.clear();
    spotlights.clear();
}

// --- Trailer --------------------------------------------------------------------------------------------
//
// A truck's trailer (Config::trailer) is an activator placed straight behind it, and its linked ref by
// B21_Veh_TrailerLink. Driven, it is a Havok vehicle of its own with no drive, on a ball joint from its kingpin to the
// truck's fifth wheel: it swings behind on turns, is pushed back when the truck reverses and brakes with it. The two
// chassis share the camera's collision group, so they never collide. Parked, both are keyframed.
//
// The trailer is placed by ScanTrailers, not on the object-loaded event alone: Set3DVerySimple sends that event only
// for a reference that tracks load events (TESObjectREFR::TracksLoadEvents: a script or an alias), so a freshly spawned
// truck (placeatme) never gets it; only a cell attach or a game load does.

// A trailer whose kingpin is farther than this from the hitch when the drive hitches it is hitched straight behind.
constexpr float kHitchSlack = 60.0F;
// Trucks this near the player get their trailer checked: the loaded cells (uGridsToLoad 5) reach about 2.5 cells out.
constexpr float kTrailerScanRadius = 12288.0F;
constexpr float kTrailerScanSeconds = 1.0F;

// Some catalog vehicle or mod has a trailer (ReadVehicleData): without, nothing is scanned.
bool trailerTrucks = false;
float trailerScan = 0;
// Each truck's trailer seen this session, by the truck's FormID: a deleted truck takes its trailer with it. Trucks whose
// trailer could not be placed are logged once.
std::unordered_map<std::uint32_t, RE::ObjectRefHandle> trailers;
std::unordered_set<std::uint32_t> trailerFailed;

RE::BGSKeyword* TrailerLink()
{
    static auto* link = fusionframework::forms::LookupForm<RE::BGSKeyword>(0x000853, "B21_Vehicles.esp");
    return link;
}

RE::TESObjectREFR* TrailerOf(RE::TESObjectREFR& truck)
{
    auto* trailer = TrailerLink() ? truck.GetLinkedRef(TrailerLink()) : nullptr;
    return trailer && !trailer->IsDeleted() ? trailer : nullptr;
}

// The same interior, or the same worldspace.
bool SamePlace(const RE::TESObjectCELL& a, const RE::TESObjectCELL& b)
{
    return a.IsInterior() ? &a == &b : !b.IsInterior() && a.worldSpace == b.worldSpace;
}

// A truck gets its trailer the first time it is seen (or after the trailer was deleted). One moved apart from it, or
// left in another worldspace or interior, is replaced by a new one straight behind (the trailer keeps no state, and a
// new reference in the truck's cell loads at once where a moved unloaded one might not). SetLinkedRef records the link
// in the save, so the trailer is found again after a load. `why` names the caller in the log; `fate` (FateOf) whether
// one is placed, kept as it is or removed.
void EnsureTrailer(RE::TESObjectREFR& truck, const Config& config, const char* why, TrailerFate fate = TrailerFate::kPlace)
{
    if (!config.trailer) return;
    if (HasTrailerRamp(config)) TrackFlatbed(truck.GetFormID());
    if (!TrailerLink()) {
        static bool logged = false;
        if (!std::exchange(logged, true)) spdlog::error("vehicles: B21_Vehicles.esp|000853 (B21_Veh_TrailerLink) is not a loaded KYWD; no truck gets a trailer");
        return;
    }
    const auto& t = *config.trailer;
    const auto id = truck.GetFormID();
    auto* cell = truck.GetParentCell();
    if (!cell) return;
    const Vec3 origin = ToVec(truck.data.location);
    const float heading = truck.data.angle.z;
    if (fate == TrailerFate::kRemove) {
        if (auto* cart = TrailerOf(truck)) {
            spdlog::info("vehicles: {} {:08X}: no dog rides or follows; its cart {:08X} goes ({})", config.editorId, id, cart->GetFormID(), why);
            Remove(cart->GetHandle());
        }
        trailers.erase(id);
        return;
    }
    if (auto* trailer = TrailerOf(truck)) {
        if (trailers.insert_or_assign(id, trailer->GetHandle()).second)
            spdlog::info("vehicles: {} {:08X} has trailer {:08X} ({}, {})", config.editorId, id, trailer->GetFormID(), why, trailer->Get3D() ? "loaded" : "not loaded");
        auto* trailerCell = trailer->GetParentCell();
        // Left in a cell that has since unloaded (a recalled truck's), it has no cell: it is elsewhere.
        const bool samePlace = trailerCell && SamePlace(*cell, *trailerCell);
        const float gap = samePlace ? HitchGap(origin, heading, ToVec(trailer->data.location), trailer->data.angle.z, t) : 0.0F;
        // The trailer of a hitch mod since taken off or changed.
        const bool own = trailer->GetObjectReference() == fusionframework::forms::LookupForm<RE::TESForm>(t.form.local, t.form.plugin);
        if (own && ((samePlace && gap <= kTrailerAdrift) || fate == TrailerFate::kKeep)) return;
        // Kept while its load cannot move: removing it would lose what is left.
        if (!MoveInventory(*trailer, truck)) return;
        if (samePlace) spdlog::info("vehicles: {} {:08X}: trailer {:08X} is {:.0f} from the hitch, replaced ({})", config.editorId, id, trailer->GetFormID(), gap, why);
        else spdlog::info("vehicles: {} {:08X}: trailer {:08X} is in another cell or worldspace, replaced ({})", config.editorId, id, trailer->GetFormID(), why);
        Remove(trailer->GetHandle());
    }
    if (fate == TrailerFate::kKeep) return;
    auto* base = fusionframework::forms::LookupForm<RE::TESObjectACTI>(t.form.local, t.form.plugin);
    RE::NiPointer<RE::TESObjectREFR> placed;
    const auto parked = ParkedPose(origin, heading, t);
    if (base) placed = Place(base, truck, parked.origin, ToNi(RefAngles(parked.rotation))).get();
    if (!placed) {
        if (trailerFailed.insert(id).second)
            spdlog::warn("vehicles: {} {:08X}: no trailer placed ({}): {}|{:06X} {}", config.editorId, id, why, t.form.plugin, t.form.local,
                base ? "could not be placed" : "is not a loaded ACTI");
        return;
    }
    truck.SetLinkedRef(placed.get(), TrailerLink());
    trailers.insert_or_assign(id, placed->GetHandle());
    spdlog::info("vehicles: {} {:08X} gets trailer {:08X} ({}){}", config.editorId, id, placed->GetFormID(), why,
        TrailerOf(truck) == placed.get() ? "" : ", but the link did not take");
}

bool DogFollows(RE::PlayerCharacter& player);

// Once a second: every loaded truck near the player that nobody drives gets its trailer (EnsureTrailer), a parked
// bike keeps its dog cart while a dog follows the player, and a deleted truck's trailer is removed.
void ScanTrailers(RE::PlayerCharacter& player, float delta)
{
    if (!trailerTrucks || (trailerScan -= delta) > 0) return;
    trailerScan = kTrailerScanSeconds;
    auto* tes = RE::TES::GetSingleton();
    if (!tes) return;
    std::vector<RE::ObjectRefHandle> trucks;
    tes->ForEachReferenceInRange(player.data.location, kTrailerScanRadius, [&](RE::TESObjectREFR* ref) {
        const auto* config = ref && !ref->IsDisabled() && !ref->IsDeleted() ? ConfigOf(ref) : nullptr;
        // A placement preview has its Havok detached: no body.
        auto* collision = config && config->trailer ? Chassis(ref->Get3D()) : nullptr;
        if (collision && collision->GetBody() && !(drive && drive->handle == ref->GetHandle())) trucks.push_back(ref->GetHandle());
        return RE::BSContainer::ForEachResult::kContinue;
    });
    // Placing references inside the walk would change the cells' lists under it.
    const bool dog = dogCart && DogFollows(player);
    for (const auto& handle : trucks)
        if (auto truck = handle.get()) EnsureTrailer(*truck, *ConfigOf(truck.get()), "scan", FateOf(*ConfigOf(truck.get())->trailer, false, dog));
    for (auto it = trailers.begin(); it != trailers.end();) {
        // An unloaded temporary truck may be gone from the form table for now: only a deleted one counts.
        auto* truck = RE::TESForm::GetFormByID<RE::TESObjectREFR>(it->first);
        if (!truck || !truck->IsDeleted()) {
            ++it;
            continue;
        }
        if (auto trailer = it->second.get()) spdlog::info("vehicles: truck {:08X} was deleted; its trailer {:08X} goes too", it->first, trailer->GetFormID());
        Remove(it->second);
        it = trailers.erase(it);
    }
}

// The ball joint, each pivot in its own body's frame (Havok units): the fifth wheel on the truck, the kingpin on the
// trailer.
void Join(Drive& d, const Built& truck)
{
    using Construct = void* (*)(void*);
    using Create = std::uint32_t* (*)(RE::hknpBSWorld*, std::uint32_t*, const ConstraintCinfo*);
    static REL::Relocation<Construct> construct{ids::BallAndSocketConstruct};
    static REL::Relocation<Create> create{ids::WorldCreateConstraint};
    const auto& t = *d.config->trailer;
    d.joint = std::make_unique<BallJoint>();
    auto* data = d.joint->data.data();
    construct(data);
    // memSizeAndRefCount: a zero size half keeps Havok from counting references to it or freeing it (HavokVehicle.h's way).
    const std::uint32_t unowned = 1;
    std::memcpy(data + 8, &unowned, sizeof(unowned));
    const auto pivot = [&](std::size_t at, Vec3 p) {
        const std::array<float, 4> v{p.x * kGameToHavok, p.y * kGameToHavok, p.z * kGameToHavok, 0.0F};
        std::memcpy(data + at, v.data(), sizeof(v));
    };
    pivot(48, t.hitch);
    pivot(64, t.kingpin);
    const ConstraintCinfo cinfo{data, truck.body, d.trailer->body};
    truck.np->m_worldLock.lock_write();
    create(truck.np, &d.jointId, &cinfo);
    truck.np->m_worldLock.unlock_write();
    if (d.jointId == 0x7FFF'FFFF) spdlog::error("vehicles: the trailer's ball joint was not created; it rolls free of the truck");
}

// The joint comes off before either body goes; then the trailer is parked where it is.
void Unhitch(Drive& d)
{
    if (!d.trailer) return;
    auto& b = *d.trailer;
    if (d.jointId != 0x7FFF'FFFF) {
        using Destroy = void (*)(RE::hknpBSWorld*, const std::uint32_t*, std::int32_t);
        static REL::Relocation<Destroy> destroy{ids::WorldDestroyConstraints};
        b.np->m_worldLock.lock_write();
        destroy(b.np, &d.jointId, 1);
        b.np->m_worldLock.unlock_write();
        d.jointId = 0x7FFF'FFFF;
    }
    d.joint.reset();
    UnbuildVehicle(b);
    if (auto trailer = d.trailerHandle.get(); trailer && d.brakeLit) Glow(*trailer, kBrakeLensNode, BrakeEmit(false));
    if (auto trailer = d.trailerHandle.get(); trailer && trailer->Get3D() && d.savedTrailerGroup != 0xFFFF'FFFF)
        RE::bhkWorld::SetCollisionGroup(trailer->Get3D(), d.savedTrailerGroup, true, true);
    d.savedTrailerGroup = 0xFFFF'FFFF;
    d.trailer.reset();
    spdlog::info("vehicles: trailer unhitched");
}

// Builds the trailer's vehicle and hitches it, turned as it was parked (straight behind if it is not at the hitch).
void Hitch(Drive& d, const Built& truck, RE::TESObjectREFR& trailer, const Basis& chassis, Vec3 origin)
{
    const auto& t = *d.config->trailer;
    auto* root = trailer.Get3D();
    auto* cell = trailer.GetParentCell();
    if (!root || !cell || cell->GetbhkWorld() != truck.world.get()) {
        if (!std::exchange(d.trailerWaitLogged, true))
            spdlog::info("vehicles: trailer {:08X} is not loaded in the truck's world yet ({}); hitched once it is", trailer.GetFormID(),
                !root ? "no 3D" : !cell ? "no cell" : "another physics world");
        return;
    }
    const Pose parked{FromNi(root->world.rotate), ToVec(root->world.translate)};
    const float gap = (parked.origin + parked.rotation.Apply(t.kingpin) - (origin + chassis.Apply(t.hitch))).Length();
    const float articulation = gap <= kHitchSlack ? Articulation(chassis, parked.rotation) : 0.0F;
    if (auto* collision = Chassis(root); collision && collision->GetBody()) {
        d.savedTrailerGroup = collision->GetBody()->m_collisionFilterInfo >> 16;
        RE::bhkWorld::SetCollisionGroup(root, kCameraGroup, true, true);
    }
    auto built = BuildVehicle(t.vehicle, trailer, d.trailerUnbuildable);
    if (!built) {
        if (d.savedTrailerGroup != 0xFFFF'FFFF) RE::bhkWorld::SetCollisionGroup(root, std::exchange(d.savedTrailerGroup, 0xFFFF'FFFF), true, true);
        return;
    }
    // Its 3D, the body, can stand off what its reference records (the last drive's frame, a slope): positions follow it.
    built->refOrigin = parked.origin;
    const auto pose = HitchedPose({chassis, origin}, t, articulation);
    SetBodyPose(*built, pose.rotation, pose.origin);
    d.trailer = std::move(built);
    d.trailerGrid = ExteriorCell(ToVec(trailer.data.location));
    Join(d, truck);
    spdlog::info("vehicles: trailer {:08X} hitched (joint {:X}) at {:.0f} degrees, kingpin {:.0f} from the hitch", trailer.GetFormID(), d.jointId,
        articulation / kDegToRad, gap);
}

// The driven vehicle's tail lamps and its trailer's. Set every frame while lit: a 3D loaded since is built dark.
void ShowBrakeLamps(Drive& d, RE::TESObjectREFR& vehicle, bool on)
{
    const bool was = std::exchange(d.brakeLit, on);
    if (!on && !was) return;
    int lenses = Glow(vehicle, kBrakeLensNode, BrakeEmit(on));
    if (const auto trailer = d.trailer ? d.trailerHandle.get() : nullptr) lenses += Glow(*trailer, kBrakeLensNode, BrakeEmit(on));
    if (on != was) spdlog::info("vehicles: {} brake lamps {}, {} lens shapes written", d.config->editorId, on ? "on" : "off", lenses);
}

// Keeps the hitched trailer within its fold limit (FoldRate), turning it about the kingpin, where the joint holds it.
void HoldFold(const Drive& d, const Built& truck, const Basis& chassis)
{
    const auto& b = *d.trailer;
    const auto& t = *d.config->trailer;
    if (t.foldDeg <= 0 || d.jointId == 0x7FFF'FFFF) return;
    const auto spinOf = [](const havok::Motion& m) {
        return QuatRotate({m.orientation.x, m.orientation.y, m.orientation.z}, m.orientation.w, {m.angularVelocity.x, m.angularVelocity.y, m.angularVelocity.z});
    };
    const auto& motion = *MotionOf(b.np, BodyOf(b));
    const auto frame = FrameOf(BodyOf(b));
    const Vec3 spin = spinOf(motion);
    // Articulation grows clockwise, a spin about up counterclockwise.
    const float rate = Dot(spinOf(*MotionOf(truck.np, BodyOf(truck))) - spin, chassis.c2);
    const float kept = FoldRate(Articulation(chassis, frame.rotation), rate, t.foldDeg * kDegToRad);
    if (kept == rate) return;
    const Vec3 turn = chassis.c2 * (rate - kept);
    const Vec3 com{motion.centerOfMassAndMassFactor.x, motion.centerOfMassAndMassFactor.y, motion.centerOfMassAndMassFactor.z};
    const Vec3 v = Vec3{motion.linearVelocity.x, motion.linearVelocity.y, motion.linearVelocity.z} +
                   Cross(turn, com - (frame.translation + frame.rotation.Apply(t.kingpin * kGameToHavok)));
    const Vec3 turned = spin + turn;
    b.np->SetBodyVelocity(BodyId(b.body), RE::hkVector4f{v.x, v.y, v.z, 0}, RE::hkVector4f{turned.x, turned.y, turned.z, 0});
}

// Each driven frame of a truck with a trailer: hitched once the trailer is loaded beside it, then braked with it (it
// takes the truck's pedal and handbrake, and has no drive), its reference kept where it is.
void Tow(Drive& d, const Built& truck, RE::TESObjectREFR& truckRef, const Basis& chassis, Vec3 origin)
{
    if (!d.config->trailer) return;
    // A dog that follows got on with the player (BoardPassengers): a cart nobody rides in goes.
    if (!std::exchange(d.trailerChecked, true))
        EnsureTrailer(truckRef, *d.config, "drive", FateOf(*d.config->trailer, std::ranges::contains(d.passengers, true, &Drive::Passenger::cart), false));
    auto* trailer = TrailerOf(truckRef);
    if (d.trailer && (!trailer || trailer->GetHandle() != d.trailerHandle || trailer->Get3D() != d.trailer->collision->sceneObject)) Unhitch(d);
    if (!trailer) return;
    if (!d.trailer && !d.trailerUnbuildable) {
        d.trailerHandle = trailer->GetHandle();
        Hitch(d, truck, *trailer, chassis, origin);
    }
    if (!d.trailer) return;
    auto& b = *d.trailer;
    const auto& t = *d.config->trailer;
    b.objects->status.positionX = 0;
    b.objects->status.positionY = truck.objects->status.positionY;
    b.objects->status.handbrakeButtonPressed = truck.objects->status.handbrakeButtonPressed;
    const auto& body = BodyOf(b);
    const auto frame = FrameOf(body);
    // It crosses cells as the truck does, and is left behind by its body as the truck is: a cart seen standing where the
    // bike crossed, its body still on the joint.
    if (auto* root = trailer->Get3D()) RejoinBody(b, t.vehicle, *root, frame.rotation, b.refOrigin + (frame.translation - b.bodyOrigin) * kHavokToGame);
    b.objects->wheelCollide.wheelCollisionFilterInfo = WheelFilter(body.m_collisionFilterInfo);
    b.objects->aerodynamics.extraGravityws = havok::V(ExtraGravity(t.vehicle.physics.extraGravity, frame.rotation, OnWheels(b)));
    b.np->ActivateBody(BodyId(b.body));
    HoldFold(d, truck, chassis);
    // Recorded hitched to the truck as its reference records it (level, below), so a load puts it back on the fifth wheel.
    const auto parked = ParkedPose(origin, Heading(chassis.c1), t, Articulation(chassis, frame.rotation));
    trailer->SetLocationOnReference(ToNi(parked.origin));
    trailer->SetAngleOnReference(ToNi(RefAngles(parked.rotation)));
    FollowCells(*trailer, d.trailerGrid, parked.origin);
    UpdateWheels(b, frame.rotation, t.vehicle);
}

// Applies a converted boost effect at `node`: an art object stays until finished, an explosion or other bound
// object is placed once, an effect shader plays on the rover.
// `at`: where a placed effect (an explosion or a static) goes instead of the node's origin.
void Effect(Drive& d, RE::TESObjectREFR& ref, RE::TESForm* form, RE::NiAVObject* node, float seconds, std::optional<Vec3> at = std::nullopt)
{
    if (!form || !node) return;
    if (auto* art = form->As<RE::BGSArtObject>()) {
        // Only open-ended effects are remembered (to finish them); timed ones end and free themselves.
        if (auto* effect = ref.ApplyArtObject(art, seconds, nullptr, false, false, node); effect && seconds < 0) d.boostEffects.push_back(effect);
    } else if (auto* shader = form->As<RE::TESEffectShader>())
        ref.ApplyEffectShader(shader, seconds < 0 ? 1.0F : seconds);
    else if (auto* base = form->As<RE::TESBoundObject>()) {
        const auto placed = Place(base, ref, at.value_or(ToVec(node->world.translate)), {});
        if (!form->As<RE::BGSExplosion>()) d.dust.emplace_back(placed, 1.5F);
    }
}

void ThrusterEffects(Drive& d, RE::TESObjectREFR& ref, bool vertical, float seconds)
{
    auto* root = ref.Get3D();
    if (!root) return;
    for (const auto& name : d.config->fx.thrusters) {
        if ((name.find("Vertical") != std::string::npos) != vertical) continue;
        Effect(d, ref, vertical ? d.assets->verticalBoost : d.assets->boost, root->GetObjectByName(RE::BSFixedString(name)), seconds);
    }
    if (!vertical) return;
    const auto trailer = d.trailer ? d.trailerHandle.get() : nullptr;
    auto* towed = trailer ? trailer->Get3D() : nullptr;
    for (const auto& name : d.config->fx.verticalThrusters) {
        Effect(d, ref, d.assets->verticalBoost, root->GetObjectByName(RE::BSFixedString(name)), seconds);
        // A jet of the same name on its trailer (mods::OnTrailer).
        if (towed) Effect(d, *trailer, d.assets->verticalBoost, towed->GetObjectByName(RE::BSFixedString(name)), seconds);
    }
}

// Finishes the open-ended effects still alive (matched against the live list, never dereferenced blind).
void EndEffects(std::vector<RE::ModelReferenceEffect*>& effects)
{
    auto* lists = RE::ProcessLists::GetSingleton();
    if (lists && !effects.empty()) {
        lists->ForEachModelEffect([&](RE::ModelReferenceEffect* effect) {
            if (std::ranges::find(effects, effect) != effects.end()) effect->finished = true;
            return RE::BSContainer::ForEachResult::kContinue;
        });
    }
    effects.clear();
}

// An exhaust pipe's node in this 3D; one given by its place gets a node of ours, once a 3D.
RE::NiAVObject* PipeNode(const Config& config, const ExhaustPipe& pipe, std::size_t index, RE::NiAVObject& root)
{
    const RE::BSFixedString name(pipe.node.empty() ? std::format("B21Veh_Exhaust{}", index) : pipe.node);
    auto* found = root.GetObjectByName(name);
    if (found || !pipe.node.empty()) return found;
    auto* lean = config.leanNode.empty() ? nullptr : root.GetObjectByName(RE::BSFixedString(config.leanNode));
    auto* parent = lean && lean->IsNode() ? lean->IsNode() : root.IsNode();
    if (!parent) return nullptr;
    RE::NiPointer<RE::NiNode> node(new RE::NiNode(0));
    node->name = name;
    node->local.translate = ToNi(pipe.at);
    node->local.rotate = ToNi(LookAt({}, {0, 0, 1}, pipe.along));
    parent->AttachChild(node.get(), true);
    UpdateNode(node.get());
    return node.get();
}

// The exhausts smoke while the engine runs (fx.exhaust). Its particles stay behind in the world.
void ExhaustSmoke(Drive& d, RE::TESObjectREFR& ref)
{
    if (!d.assets->exhaust) return;
    if (!EngineRuns(d)) return StopExhaust(d);
    auto* root = ref.Get3D();
    if (!root) return;
    if (d.exhaustEffects.empty()) {
        for (std::size_t i = 0; i < d.config->fx.exhausts.size(); ++i)
            if (auto* node = PipeNode(*d.config, d.config->fx.exhausts[i], i, *root))
                if (auto* effect = ref.ApplyArtObject(d.assets->exhaust, -1.0F, nullptr, false, false, node)) d.exhaustEffects.emplace_back(effect);
    }
    static const RE::BSFixedString name("AddOnNode84");
    for (const auto& effect : d.exhaustEffects)
        if (auto* art = effect->artObject3D.get())
            if (auto* emitter = art->GetObjectByName(name)) StackSmoke(*emitter, 1.0F, d.exhaustLoad, true);
}

std::string_view MaterialAt(Vec3 at)
{
    using Fn = std::uint32_t (*)(RE::TES*, const RE::NiPoint3&);
    static REL::Relocation<Fn> material{ids::TESGetMaterialType};
    auto* tes = RE::TES::GetSingleton();
    const auto found = tes ? materialNames.find(material(tes, ToNi(at))) : materialNames.end();
    return found == materialNames.end() ? std::string_view{} : found->second;
}

// A creature's sound `name`. A foot (`foot_...`) that lands at `at` has `foot_water` in water and `<name>_hard` on stone, wood or
// metal, where the catalog has them.
const SoundForms* CreatureSound(const Assets& assets, RE::TESObjectCELL* cell, const std::string& name, Vec3 at)
{
    const auto named = [&](const std::string& key) {
        const auto it = assets.sounds.find(key);
        return it == assets.sounds.end() ? nullptr : &it->second;
    };
    if (!name.starts_with("foot_")) return named(name);
    constexpr float kWet = 4.0F;
    if (const auto* splash = named("foot_water"); splash && cell && cell->GetbhkWorld())
        if (const auto water = WaterSurface(*cell, at, 200.0F); water && *water > at.z + kWet) return splash;
    if (const auto* hard = named(name + "_hard"))
        if (const auto material = MaterialAt(at); !material.empty() && skid::SurfaceOf(material) == skid::Surface::kHard) return hard;
    return named(name);
}

bool OnLandscape(const Built& b, std::uint32_t body)
{
    const auto& bodies = b.np->m_bodyManager.m_bodies;
    if (body >= static_cast<std::uint32_t>(bodies.size())) return false;
    const auto layer = static_cast<RE::COL_LAYER>(bodies[body].m_collisionFilterInfo & 0x7F);
    return layer == RE::COL_LAYER::kTerrain || layer == RE::COL_LAYER::kGround;
}

std::string_view WheelMaterialAt(const Built& b, std::uint32_t body, Vec3 at)
{
    return skid::WheelMaterial(MaterialAt(at), OnLandscape(b, body));
}

Vec3 GamePoint(const Built& b, const havok::Vector4& p) { return b.refOrigin + (Vec3{p.x, p.y, p.z} - b.bodyOrigin) * kHavokToGame; }

void WheelDust(Drive& d, RE::TESObjectREFR& ref, const Built& b, float speedKmh, float delta)
{
    for (auto& [handle, left] : d.dust) left -= delta;
    std::erase_if(d.dust, [](auto& entry) {
        if (entry.second > 0) return false;
        Remove(entry.first);
        return true;
    });
    if (!groundDustOn || groundEffects <= 0 || d.assets->dust.empty() || speedKmh < 15.0F) return;
    constexpr std::size_t kMaxDust = 12;
    const auto layout = garage::Drive(ref);
    for (std::size_t i = 0; i < b.wheels.size() && d.dust.size() < kMaxDust; ++i) {
        const auto& info = b.objects->wheelsInfo[i];
        if (!OnLandscape(b, info.contactBodyId) || info.currentSuspensionLength >= b.objects->suspensionParams[i].length - 1e-3F) {
            d.dustTimer[i] = std::max(d.dustTimer[i], groundfx::kLooseSeconds);
            continue;
        }
        // A wheel that only rolls throws no roost.
        if (DriveShare(*d.config, i, speedKmh, layout) <= 0.0F || (d.dustTimer[i] -= delta) > 0) continue;
        d.dustTimer[i] = 0.3F / (groundfx::kDustRate * groundEffects);
        const Vec3 contact = GamePoint(b, info.contactPosition);
        const auto material = skid::WheelMaterial(MaterialAt(contact), true);
        if (skid::SurfaceOf(material) != skid::Surface::kSoft) continue;
        for (const auto& [pattern, form] : d.assets->dust) {
            if (!GlobMatch(pattern, material)) continue;
            Effect(d, ref, form, b.wheels[i].node.get(), 1.0F, contact);
            break;
        }
    }
}

// A lane's ground under its grounded wheels this frame: the mean of their mark points (under each wheel's centre on its
// contact's plane, so a linear cast's edge contact and a ray's give the same line) and the hardest skid among them. The
// wheels of a track are far apart, and their mean is under a crest: it goes onto the ground of the wheel nearest it.
marks::Contact LaneContact(const Built& b, const skid::Lane& lane)
{
    marks::Contact out;
    Vec3 at, normal;
    float down = 0;
    struct Ground { Vec3 point, normal; std::uint32_t body; };
    std::vector<Ground> grounds;
    for (const auto i : lane.wheels) {
        const auto& w = b.objects->wheelsInfo[i];
        if (w.contactBodyId == havok::kInvalidBodyId || w.currentSuspensionLength >= b.objects->suspensionParams[i].length - 1e-3F) continue;
        const auto& dir = w.suspensionDirectionWs;
        const Vec3 suspension{dir.x, dir.y, dir.z};
        const Vec3 centre = GamePoint(b, w.hardPointWs) + suspension * (w.currentSuspensionLength * kHavokToGame);
        const Vec3 n{w.contactNormal.x, w.contactNormal.y, w.contactNormal.z};
        grounds.push_back({skid::GroundUnder(centre, suspension, GamePoint(b, w.contactPosition), n, skid::kLift), n, w.contactBodyId});
        at = at + grounds.back().point;
        normal = normal + n;
        down += 1.0F;
        out.intensity = std::max(out.intensity, skid::Intensity(w.skidEnergyDensity, w.forwardSlipVelocity, w.sideSlipVelocity));
    }
    out.down = down > 0;
    if (out.down) {
        out.at = at * (1.0F / down);
        out.normal = skid::Normalized(normal, kUp);
        const auto& [ground, n, body] = *std::ranges::min_element(grounds, {}, [&](const auto& g) { return (g.point - out.at).Length(); });
        out.body = body;
        if (n.z > 0.1F) out.at.z = ground.z - (n.x * (out.at.x - ground.x) + n.y * (out.at.y - ground.y)) / n.z;
    }
    return out;
}

std::vector<marks::Contact> LaneContacts(const Built& b)
{
    std::vector<marks::Contact> contacts;
    for (const auto& lane : b.lanes) contacts.push_back(LaneContact(b, lane));
    return contacts;
}

// Damage and ground effects share kMaxLive across all vehicles.
bool SpawnParticle(RE::TESObjectCELL* cell, groundfx::Model model, Vec3 normal, Vec3 at, float scale)
{
    using Clock = std::chrono::steady_clock;
    using Spawn = void* (*)(RE::TESObjectCELL*, float, const char*, const RE::NiPoint3&, const RE::NiPoint3&, float, std::uint32_t, RE::NiAVObject*);
    static REL::Relocation<Spawn> spawn{ids::TempEffectParticleSpawn};
    static std::vector<Clock::time_point> live;
    const auto now = Clock::now();
    std::erase_if(live, [&](auto until) { return until <= now; });
    if (!cell || live.size() >= groundfx::kMaxLive) return false;
    spawn(cell, model.lifetime, model.path, ToNi(normal), ToNi(at), scale, 7, nullptr);
    live.push_back(now + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<float>(groundfx::kLiveSeconds)));
    return true;
}

bool SpawnGroundFx(RE::TESObjectCELL* cell, groundfx::Kind kind, const marks::Contact& contact, float scale)
{
    const auto model = groundfx::ModelOf(kind);
    return model && SpawnParticle(cell, *model, contact.normal, contact.at, scale);
}

// Dust from a lane on loose ground, now and then a spark from a track on hard ground (GroundFxRules.h).
void GroundFx(RE::TESObjectREFR& ref, const marks::Contact& contact, Drive::LaneSkid& lane, bool tracked, float speedKmh, float delta)
{
    const auto kind = groundfx::KindOf(lane.material, tracked);
    if (kind == groundfx::Kind::kSparks) {
        static std::minstd_rand random{std::random_device{}()};
        if (tankSparksOn && std::uniform_real_distribution<float>(0.0F, 1.0F)(random) < groundfx::SparkChance(speedKmh, delta, groundEffects))
            SpawnGroundFx(ref.GetParentCell(), kind, contact, 1.0F);
        return;
    }
    if (kind == groundfx::Kind::kNone || !groundDustOn || lane.puff > 0.0F) return;
    const auto puff = groundfx::DustPuff(speedKmh, contact.intensity, groundEffects);
    if (puff && SpawnGroundFx(ref.GetParentCell(), kind, contact, puff->scale)) lane.puff = puff->interval;
}

bool NearPlayer(const RE::TESObjectREFR& ref)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    return player && (ToVec(player->data.location) - ToVec(ref.data.location)).Length() <= groundfx::kMaxDistance;
}

float WetRoads(const RE::TESObjectCELL* cell)
{
    const auto* sky = RE::Sky::GetSingleton();
    if (!sky || !cell || !cell->IsExterior()) return 0;
    const auto wet = [](const RE::TESWeather* weather) {
        using Flags = RE::TESWeather::WeatherDataFlags;
        constexpr auto precipitation = std::to_underlying(Flags::kRainy) | std::to_underlying(Flags::kSnow);
        return weather && (weather->weatherData[std::to_underlying(RE::TESWeather::WeatherData::kFlags)] & precipitation) ? 1.0F : 0.0F;
    };
    return sky->lastWeather ? std::lerp(wet(sky->lastWeather), wet(sky->currentWeather), std::clamp(sky->currentWeatherPct, 0.0F, 1.0F))
                            : wet(sky->currentWeather);
}

// Skids (SkidRules.h): each lane's tyre marks (its print where it only rolls), a squeal while a wheel skids on hard ground (louder and higher the harder)
// and dirt thrown from a wheel skidding on soft ground; a hitched trailer's lanes mark too. Dust and sparks (GroundFx) ride on
// the same lane contacts and materials.
void Skid(Drive& d, RE::TESObjectREFR& ref, const Built& b, float speedKmh, float delta)
{
    if (d.config->boat || d.config->hover) return;
    auto contacts = LaneContacts(b);
    d.laneSkids.resize(contacts.size());
    const bool road = drive && &d == &*drive && skid::RoadWheels(*d.config);
    const bool surfaces = road && handling.surfaces;
    const float wet = surfaces ? WetRoads(ref.GetParentCell()) : 0;
    const bool skidEffects = !road || handling.skidding || d.drift.amount > 0;
    const bool groundFx = (groundDustOn || tankSparksOn) && groundEffects > 0.0F && d.assets->dust.empty() && NearPlayer(ref);
    float squeal = 0;
    for (std::size_t i = 0; i < contacts.size(); ++i) {
        auto& contact = contacts[i];
        auto& lane = d.laneSkids[i];
        lane.lookup -= delta;
        lane.dirt -= delta;
        if (!contact.down) {
            lane.looseSeconds = 0;
            lane.body = havok::kInvalidBodyId;
            continue;
        }
        if (lane.lookup <= 0.0F || lane.body != contact.body) {
            lane.material = WheelMaterialAt(b, contact.body, contact.at);
            lane.body = contact.body;
            lane.lookup = skid::kDirtSeconds;
        }
        contact.surface = d.waterZ && *d.waterZ > contact.at.z ? skid::Surface::kWater : skid::SurfaceOf(lane.material);
        if (surfaces) {
            // Driving resets each tyre from its catalog before this pass. Use the same ground as its mark.
            const float grip = skid::SurfaceGrip(contact.surface, lane.material, wet);
            for (const auto index : b.lanes[i].wheels) {
                auto& tyre = b.objects->wheelParams[index];
                tyre.friction *= grip;
                tyre.viscosityFriction *= grip;
                tyre.maxFriction *= grip;
            }
        }
        if (!skidEffects) contact.intensity = 0;
        const auto first = b.lanes[i].wheels.front();
        const auto& wheel = d.config->wheels[first];
        if (d.burnout.revs > 0 && wheel.axle == d.burnout.axle && wheel.driven) {
            const float spin = skid::Intensity(1, d.burnout.Slip(d.config->physics), 0);
            contact.intensity = std::max(contact.intensity, spin);
            if (groundDustOn && groundEffects > 0 && contact.surface == skid::Surface::kHard && spin > 0.5F && lane.puff <= 0 &&
                SpawnGroundFx(ref.GetParentCell(), groundfx::Kind::kTyreSmoke, contact, 0.35F + 0.55F * d.burnout.revs))
                lane.puff = groundfx::kFastSeconds / groundEffects;
        }
        lane.puff -= delta;
        const bool dustReady = groundfx::DustReady(lane.looseSeconds, contact.surface == skid::Surface::kSoft, delta);
        if (groundFx && (dustReady || contact.surface == skid::Surface::kHard))
            GroundFx(ref, contact, lane, !d.config->tracks.empty(), speedKmh, delta);
        if (contact.intensity < skid::kAudible) continue;
        if (contact.surface == skid::Surface::kHard) squeal = std::max(squeal, contact.intensity);
        if (!groundDustOn || groundEffects <= 0 || !dustReady || lane.dirt > 0.0F) continue;
        lane.dirt = skid::kDirtSeconds / (groundfx::kDustRate * groundEffects);
        auto* dirt = d.assets->skidDirt;
        for (const auto& [pattern, form] : d.assets->dust)
            if (GlobMatch(pattern, lane.material)) {
                dirt = form;
                break;
            }
        Effect(d, ref, dirt, b.wheels[b.lanes[i].wheels.front()].node.get(), 1.0F);
    }
    if (marks::Enabled() && skid::Marks(*d.config)) marks::Lay(ref.GetFormID(), ref.GetParentCell(), b.lanes, contacts, !d.config->tracks.empty());
    d.squealLeft = squeal >= skid::kAudible ? skid::kSquealSeconds : std::max(0.0F, d.squealLeft - delta);
    const bool squealing = d.squealLeft > 0.0F;
    Loop(d, "skid", squealing, ref.Get3D(), skid::SquealPitch(squeal));
    if (const auto loop = d.loops.find("skid"); squealing && loop != d.loops.end()) loop->second.SetStaticAttenuation(skid::SquealAttenuation(squeal));
    if (!d.trailer || !d.config->trailer || !marks::Enabled() || !skid::Marks(d.config->trailer->vehicle)) return;
    auto trailer = d.trailerHandle.get();
    if (!trailer) return;
    auto towed = LaneContacts(*d.trailer);
    for (auto& contact : towed)
        if (contact.down)
            contact.surface = d.waterZ && *d.waterZ > contact.at.z ? skid::Surface::kWater : skid::SurfaceOf(WheelMaterialAt(*d.trailer, contact.body, contact.at));
    marks::Lay(trailer->GetFormID(), trailer->GetParentCell(), d.trailer->lanes, towed, false);
}

void StopStart(Drive& d)
{
    if (d.starting) d.starting->first.Stop();
    d.starting.reset();
    d.started = false;
    d.distress = {};
}

void UpdateAudio(Drive& d, RE::TESObjectREFR& ref, const Built& b, float speedKmh, float alongKmh, float delta)
{
    auto* root = ref.Get3D();
    const bool reloaded = std::exchange(d.loopsAt, root) != root;
    if (d.loopsHeld) FollowEngine(d, b, *root);
    else if (reloaded) ForgetLoops(d.loops);
    const auto& instance = b.objects->instance;
    // Coming alive (getting in, or a fresh core), an engine with an engine_start sound plays it before its loops.
    const auto start = d.config->sounds.find("engine_start");
    const bool hasStart = start != d.config->sounds.end();
    const float loopsAfter = hasStart ? LoopsAfter(start->second.loopsAfter) : 0.0F;
    const bool spinsUp = hasStart && !start->second.loopsAfter;
    if (!EngineRuns(d)) StopStart(d);
    else if (const auto* sound = SoundOf(d, "engine_start"); !sound) d.started = true;
    else {
        // The handle stays (StopStart stops a start whose loops came in under it), and its seconds count on for
        // LoopsFadeIn.
        if (!d.starting) d.starting.emplace(StartSound(sound->start, root, Ridden(d)), 0.0F);
        else d.starting->second += delta;
        if (!d.started) d.started = !EngineStarting(d.starting->second, loopsAfter);
    }
    if (!Ridden(d)) d.distress.Check(ref, *d.config);
    if (const auto burst = d.distress.Step(ref, *d.config, d.started && !Dived(d), delta))
        SpawnParticle(ref.GetParentCell(), burst->model, kUp, burst->at, burst->scale);
    const auto& physics = d.config->physics;
    // The rider's boots walk the bike back (WalksBack): its engine idles.
    const bool walked = d.walkShare > 0.1F;
    const float y = b.objects->status.positionY;
    const float pedal = walked ? 0.0F : std::max(0.0F, instance.isReversing ? y : -y);
    if (d.assets->exhaust) d.exhaustLoad = Approach(d.exhaustLoad, pedal, delta * kCrossPerSecond);
    const float rpm = walked ? physics.minRpm : std::max(instance.rpm, d.burnout.revs * physics.maxRpm);
    d.revs += std::clamp(rpm - d.revs, -kRevsPerSecond * delta, kRevsPerSecond * delta);
    const auto motor = d.config->sounds.find("motor");
    const bool crossing = d.config->sounds.contains("idle") && motor != d.config->sounds.end();
    if (crossing) {
        // By the motor's rtpc: a ground engine's rpm and pedal (Havok's positionY: negative ahead; braking is none), an
        // aircraft's throttle (its pedal only brakes).
        const bool byRpm = motor->second.rtpc == "rpm";
        const float target = EngineCross(EngineShare(d.revs, speedKmh, physics, byRpm ? "rpm" : motor->second.rtpc, d.throttle), byRpm ? pedal : 0.0F);
        d.cross += std::clamp(target - d.cross, -kCrossPerSecond * delta, kCrossPerSecond * delta);
    }
    const float fadeIn = hasStart && d.starting ? LoopsFadeIn(d.starting->second - loopsAfter) : 1.0F;
    const float spin = !spinsUp ? 1.0F
                       : d.config->rotor ? EngineSpinPitch(d.throttle)
                                         : EngineSpinPitch(d.starting ? d.starting->second / kStartSpinSeconds : 1.0F);
    // The motor, a recorded engine's idle, a propeller's flight note, an aircraft's jet roar and a tank's tracks: pitched
    // by what their `rtpc` names (over their `pitch`). An idle and a motor cross (CrossGains); a loop with `throttle_db`
    // is as loud as it says; either comes in under the start's tail. Any other keeps its SNDR's static attenuation.
    for (const char* name : {"motor", "idle", "flight", "jet", "tracks", "tracks_slow", "vacuum"}) {
        const auto sound = d.config->sounds.find(name);
        if (sound == d.config->sounds.end()) continue;
        const std::string_view which = name;
        const bool engine = which == "idle" || which == "motor";
        const float pitch = EnginePitch(d.revs, speedKmh, physics, sound->second.rtpc, d.throttle, sound->second.pitch.value_or(kEnginePitch)) * spin;
        Loop(d, name, d.started && (which != "vacuum" || d.vacuuming), root, engine ? pitch * d.distress.pitch : pitch);
        const auto loop = d.loops.find(name);
        const bool crossed = crossing && engine;
        if (loop == d.loops.end() || (!crossed && !sound->second.throttleDb)) continue;
        const int db = GainAttenuation(fadeIn * (crossed ? CrossGains(d.cross)[which == "motor"] : 1.0F)) +
                       (sound->second.throttleDb ? ThrottleAttenuation(*sound->second.throttleDb,
                                                       EngineShare(d.revs, speedKmh, physics, sound->second.rtpc, d.throttle))
                                                 : 0);
        loop->second.SetStaticAttenuation(static_cast<std::uint16_t>(std::min(db, 0xFFFF)));
    }
    if (const Boat* boat = SailingAs(d)) {
        // By the boat's own top speed, not EngineShare's physics one; silent once the hull leaves the water.
        const float share = WaterShare(speedKmh, *boat);
        const bool rowed = d.config->rider.oars || d.config->rider.paddle || d.config->rider.pedals;
        const float effort = d.config->rider.pedals ? std::abs(d.propellerThrottle) : d.rowing.effort;
        const float gain = (rowed ? RowedWaterGain(effort) : UnderWayWaterGain(share)) * WaterGainHere(root, *d.config);
        for (const char* name : {"water_idle", "water"}) {
            const auto sound = d.config->sounds.find(name);
            if (sound == d.config->sounds.end()) continue;
            Loop(d, name, d.wet && gain > 0.0F, root, sound->second.pitch ? (*sound->second.pitch)[0] + ((*sound->second.pitch)[1] - (*sound->second.pitch)[0]) * share : 1.0F);
            const auto loop = d.loops.find(name);
            if (loop == d.loops.end()) continue;
            const int db = GainAttenuation(gain) + (sound->second.throttleDb ? ThrottleAttenuation(*sound->second.throttleDb, share) : 0);
            loop->second.SetStaticAttenuation(static_cast<std::uint16_t>(std::min(db, 0xFFFF)));
        }
        if (d.wet && (d.creakWait -= delta) <= 0.0F) {
            static std::minstd_rand random{std::random_device{}()};
            PlayOnce(d, "creak", root);
            d.creakWait = std::uniform_real_distribution<float>(6.0F, 15.0F)(random);
        }
    }
    for (std::size_t i = 0; i < kTireSounds.size() && i < b.wheels.size(); ++i) {
        const bool grounded = b.objects->wheelsInfo[i].currentSuspensionLength < b.objects->suspensionParams[i].length - 1e-3F;
        Loop(d, kTireSounds[i], grounded && speedKmh > 3.0F, b.wheels[i].node.get());
    }
    // A vehicle without a vertical boost sound (the REV-8) plays its boost loop for both.
    const bool ownVertical = d.config->sounds.contains("vertical_boost");
    Loop(d, "boost", d.boosting || (d.verticalBoosting && !ownVertical), root);
    if (ownVertical) Loop(d, "vertical_boost", d.verticalBoosting, root);
    Loop(d, "reverse", d.powered && BackingUp(instance.isReversing, b.objects->status.positionY, alongKmh), root);
    if (b.liftArms) Loop(d, "lift", d.lift.Moving(), b.liftArms.get());
    if (d.config->propeller.steady && !b.propellers.empty()) Loop(d, "drum", EngineRuns(d), b.propellers.front().first.get());
}

// How the driven vehicle is heard, for a report of one ear or silence: its loops that play, and where it is from the listener.
void LogHearing(Drive& d, const RE::NiAVObject& root)
{
    const auto* audio = RE::BSAudioManager::GetPlatformSingleton();
    if (!spdlog::should_log(spdlog::level::debug) || !audio || !audio->m_listener) return;
    const auto& listener = *audio->m_listener;
    const Vec3 to = ToVec(root.world.translate) - ToVec(listener.m_listenerPosition);
    const Vec3 front = ToVec(listener.m_frontOrientation), top = ToVec(listener.m_topOrientation);
    const auto playing = std::ranges::count_if(d.loops, [](const auto& loop) { return loop.second.IsPlaying(); });
    if (d.launchSound && d.weaponIndex < d.power.size() && d.power[d.weaponIndex].sinceShot >= 0.25F) {
        spdlog::debug("vehicles: missile launch sound playing: {}", d.launchSound->IsPlaying());
        d.launchSound.reset();
    }
    spdlog::debug("vehicles: heard in both ears, {} of {} loops playing, {} speakers, {:.0f} from the listener ({:.0f} ahead, {:.0f} right, {:.0f} up)", playing,
        d.loops.size(), audio->m_outputChannels, to.Length(), Dot(to, front), Dot(to, Cross(front, top)), Dot(to, top));
}

// A honk is heard by the AI as a shot is: the player's detection event at the vehicle, worth the game setting of the
// [Vehicles] sHornAlert level (AIProcess::SetActorsDetectionEvent, the path of ObjectReference.CreateDetectionEvent
// and of every impact and explosion).
void HornAlert(RE::TESObjectREFR& vehicle)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* settings = RE::GameSettingCollection::GetSingleton();
    const char* name = HornAlertSetting(hornAlert);
    const auto* level = name && settings ? settings->GetSetting(name) : nullptr;
    if (!player || !player->currentProcess || !level) return;
    using Fn = void (*)(RE::AIProcess*, RE::Actor*, const RE::NiPoint3&, std::int32_t, RE::TESObjectREFR*);
    static REL::Relocation<Fn> setEvent{RE::ID::AIProcess::SetActorsDetectionEvent};
    setEvent(player->currentProcess, player, vehicle.data.location, level->GetInt(), &vehicle);
}

// Havok shifted in the last step: the nose dips while its clutch delay holds the torque back, and a vehicle with a
// `gear_change` sound plays it pulling up through the gears (GearSound: not over kerbs, which drop a gear or two and
// climb back).
void Shift(Drive& d, Built& b, const Basis& chassis, float positionY, float speedKmh, float delta, RE::NiAVObject* root)
{
    const auto gear = b.objects->instance.currentGear;
    const auto from = std::exchange(b.gear, gear);
    if (from != gear) spdlog::debug("vehicles: gear {} to {}", from + 1, gear + 1);
    if (d.gearSound.Heard(from, gear, positionY, speedKmh, delta)) PlayOnce(d, "gear_change", root);
    if (!ShiftFelt(from, gear, speedKmh)) return;
    const auto& motion = *MotionOf(b.np, BodyOf(b));
    const auto& q = motion.orientation;
    // setBodyAngularVelocity takes world axes; hknpMotion keeps its own.
    const Vec3 spin = QuatRotate({q.x, q.y, q.z}, q.w, {motion.angularVelocity.x, motion.angularVelocity.y, motion.angularVelocity.z}) -
                      chassis.c0 * kShiftPitch;
    b.np->SetBodyAngularVelocity(BodyId(b.body), RE::hkVector4f{spin.x, spin.y, spin.z, 0});
}

// `keepEngine`: all but the engine and the other loops, which HoldEngine has.
void StopEffects(Drive& d, bool keepEngine)
{
    if (!keepEngine) {
        StopStart(d);
        StopLoops(d);
        if (std::exchange(d.loopsHeld, false)) spdlog::debug("vehicles: held sounds stopped, {} left", d.loops.size());
    }
    if (auto ref = d.handle.get(); ref && d.config->airship) FlightSounds(d.flight, *d.config, *ref, ref->Get3D(), 0.0F, false);
    StopFireLoop(d);
    for (auto& gunner : d.gunners) StopFireLoop(gunner);
    RemoveFlashes(d, std::numeric_limits<float>::infinity());
    for (auto& [_, recoil] : d.recoils) recoil.sinceShot = kRecoilKick + kRecoilReturn;
    if (auto ref = d.handle.get()) PoseRecoils(d, *ref, 0.0F);
    ShutHatches(d);
    EndEffects(d.boostEffects);
    d.boostShown = false;
    for (auto& [handle, left] : d.dust) Remove(handle);
    d.dust.clear();
}

// --- Passengers -----------------------------------------------------------------------------------------

void SetRestrained(RE::Actor& actor, bool on)
{
    using Fn = void (*)(RE::Actor*, bool);
    static REL::Relocation<Fn> restrain{ids::ActorSetRestrained};
    restrain(&actor, on);
}

// Restrained is a life state, as knocked down is: one who is down is held once they are up.
void RestrainRider(RE::Actor& actor)
{
    if (RE::ACTOR_LIFE_STATE(actor.lifeState) == RE::ACTOR_LIFE_STATE::kAlive) SetRestrained(actor, true);
}

RE::NiPointer<RE::Actor> ActorOf(const RE::ObjectRefHandle& handle)
{
    const auto ref = handle.get();
    return RE::NiPointer<RE::Actor>(ref ? ref->As<RE::Actor>() : nullptr);
}

// The first passenger says the converted bark for `event` (Starfield's VehiclePassenger* topic subtypes) when its
// cooldowns allow.
void Bark(Drive& d, const std::string& event)
{
    const auto topic = d.assets->barks.find(event);
    const auto passenger = d.passengers.empty() ? nullptr : ActorOf(d.passengers.front().actor);
    if (topic == d.assets->barks.end() || !passenger || passenger->IsDead(false) || !d.barks.Take(event, d.clock)) return;
    using Fn = void (*)(RE::TESObjectREFR*, RE::TESTopic*, RE::TESTopicInfo*, RE::Actor*, RE::TESObjectREFR*, bool);
    static REL::Relocation<Fn> say{ids::SayTopic};
    say(passenger.get(), topic->second, nullptr, nullptr, RE::PlayerCharacter::GetSingleton(), false);
}

// The heading the rider faces and the chase view is behind: a plane's is smoothed (plane::ViewHeading, stepped in Seat).
float RiderHeading(const Drive& d, const Basis& chassis)
{
    return d.config->plane && d.lastChassisHeading ? *d.lastChassisHeading : Heading(chassis.c1);
}

// First-person geometry is drawn with a field of view of its own (the console's `fov` sets the two apart): only with
// the world's do the hands show on what they are put on.
void MatchArmsFov(Drive& d)
{
    auto* camera = RE::PlayerCamera::GetSingleton();
    if (!camera || PipboyUp()) return;
    if (!d.savedArmsFov) d.savedArmsFov = camera->firstPersonFOV;
    camera->firstPersonFOV = camera->worldFOV;
}

bool Rides(const Drive& d, const RE::ObjectRefHandle& handle)
{
    const auto is = [&](const auto& rider) { return rider.actor == handle; };
    return std::ranges::any_of(d.passengers, is) || std::ranges::any_of(d.gunners, is);
}

// The passengers and the gunners.
std::vector<RE::NiPointer<RE::Actor>> CompanionsAboard(const Drive& d)
{
    std::vector<RE::NiPointer<RE::Actor>> out;
    const auto add = [&](const auto& rider) {
        if (auto actor = ActorOf(rider.actor)) out.push_back(std::move(actor));
    };
    std::ranges::for_each(d.passengers, add);
    std::ranges::for_each(d.gunners, add);
    return out;
}

// Told to wait: FollowersScript's command, or B21_Teams' own for its light slots.
bool Waits(RE::Actor& actor)
{
    static auto* state = fusionframework::forms::LookupForm<RE::ActorValueInfo>(0x000344, "Fallout4.esm");
    static auto* wait = fusionframework::forms::LookupForm<RE::TESGlobal>(0x02A107, "Fallout4.esm");
    static auto* teamWaiting = fusionframework::forms::LookupForm<RE::ActorValueInfo>(0x000803, "B21_Teams.esp");
    return (state && wait && actor.GetActorValue(*state) == wait->value) || (teamWaiting && actor.GetActorValue(*teamWaiting) == 1.0F);
}

const B21Teams_Api* Teams()
{
    static const auto* teams = fusionframework::api::Find<B21Teams_Api>(kB21TeamsApi);
    return teams;
}

// The current companions (CurrentCompanionFaction) near the player who are not aboard yet or told to wait, then the rest of B21_Teams'
// team when it is installed. `anywhere`: not only those near, but all the game still runs.
std::vector<RE::Actor*> FindCompanions(const Drive& d, RE::PlayerCharacter& player, bool anywhere = false)
{
    static auto* faction = fusionframework::forms::LookupForm<RE::TESFaction>(0x023C01, "Fallout4.esm");
    auto* lists = RE::ProcessLists::GetSingleton();
    const auto* teams = Teams();
    std::vector<RE::Actor*> companions, members;
    if (!faction || !lists) return {};
    constexpr float kRange = 3000.0F;
    const auto look = [&](const RE::BSTArray<RE::ActorHandle>& handles) {
        for (const auto& handle : handles) {
            const auto actor = handle.get();
            if (!actor || actor.get() == &player || actor->IsDead(true) || (!anywhere && !actor->Get3D()) || Rides(d, actor->GetHandle()) || Waits(*actor)) continue;
            if (!anywhere && (ToVec(actor->data.location) - ToVec(player.data.location)).Length() > kRange) continue;
            if (actor->IsInFaction(faction)) companions.push_back(actor.get());
            else if (FUSIONFRAMEWORK_API_HAS(teams, isMember) && teams->isMember(actor->GetFormID())) members.push_back(actor.get());
        }
    };
    look(lists->highActorHandles);
    if (anywhere)
        for (const auto* handles : {&lists->middleHighActorHandles, &lists->middleLowActorHandles, &lists->lowActorHandles}) look(*handles);
    companions.insert(companions.end(), members.begin(), members.end());
    return companions;
}

bool IsDog(const RE::Actor& actor)
{
    static auto* dog = fusionframework::forms::LookupForm<RE::BGSKeyword>(0x021AD0, "Fallout4.esm");
    return actor.race && actor.race->HasKeyword(dog);
}

// A dog companion is near the player and not told to wait: a parked bike keeps its dog cart.
bool DogFollows(RE::PlayerCharacter& player)
{
    static const Drive nobody;
    return std::ranges::any_of(FindCompanions(nobody, player), [](const RE::Actor* actor) { return IsDog(*actor); });
}

// The trailer behind the driven vehicle: its 3D as this frame draws it, else (not placed or loaded yet) where it hitches.
Pose CartPose(const Drive& d, RE::TESObjectREFR* bike, const Basis& chassis, Vec3 origin)
{
    auto* cart = bike ? TrailerOf(*bike) : nullptr;
    if (auto* root = cart ? cart->Get3D() : nullptr) return {FromNi(root->world.rotate), ToVec(root->world.translate)};
    return HitchedPose({chassis, origin}, *d.config->trailer, 0.0F);
}

void StopIdle(RE::Actor& actor)
{
    using Fn = void (*)(RE::AIProcess*, RE::Actor*, bool, bool);
    static REL::Relocation<Fn> stop{ids::StopCurrentIdle};
    if (actor.currentProcess) stop(actor.currentProcess, &actor, true, false);
}

// What may have a companion off their seat or out of their idle, for the log.
std::string StateOf(RE::Actor& actor)
{
    auto* process = actor.currentProcess;
    const auto* idle = process && process->middleHigh ? process->middleHigh->currentIdle : nullptr;
    const auto* package = process ? process->currentPackage.package : nullptr;
    const auto* scene = actor.GetCurrentScene();
    return std::format("sit state {}, life state {}, idle {:08X}, package {:08X}, scene {:08X}, weapon {}, {}", std::to_underlying(actor.DoGetSitSleepState()),
        static_cast<std::uint32_t>(actor.lifeState), idle ? idle->GetFormID() : 0, package ? package->GetFormID() : 0, scene ? scene->GetFormID() : 0,
        actor.GetWeaponMagicDrawn() ? "drawn" : "away", actor.IsInCombat() ? "in combat" : "no combat");
}

bool PlayIdle(RE::Actor& actor, RE::TESIdleForm* idle)
{
    auto* process = actor.currentProcess;
    if (!idle || !process || !process->middleHigh) return false;
    using Fn = bool (*)(RE::AIProcess*, RE::Actor&, RE::DEFAULT_OBJECT, RE::TESIdleForm*, bool, RE::TESObjectREFR*);
    static REL::Relocation<Fn> play{ids::SetupSpecialIdle};
    return play(process, actor, RE::DEFAULT_OBJECT::kActionIdle, idle, true, nullptr);
}

// Both seats use dyn_ActivationLoop. The graph keeps its old clip until IdleStop, even with currentIdle empty.
void StopSeatIdle(RE::Actor& actor)
{
    if (!PlayIdle(actor, fusionframework::forms::LookupForm<RE::TESIdleForm>(0x0E9855, "Fallout4.esm"))) StopIdle(actor);
}

// The graph is given this long to leave a clip before the next is asked for.
constexpr float kIdleStopSeconds = 0.4F;

// Something else (a hit, a line of dialogue) may end the idle: it is asked for again until it takes.
void KeepIdle(RE::Actor& passenger, RE::TESIdleForm* idle, float& wait, float delta)
{
    constexpr float kRetrySeconds = 1.0F;
    wait -= delta;
    auto* process = passenger.currentProcess;
    if (!idle || wait > 0 || !process || !process->middleHigh || process->middleHigh->currentIdle == idle) return;
    const auto before = StateOf(passenger);
    // A fight has them draw their weapon, as a door gunner's (CarryGunners).
    if (passenger.GetWeaponMagicDrawn()) passenger.DrawWeaponMagicHands(false);
    const bool played = PlayIdle(passenger, idle);
    spdlog::info("vehicles: {:08X} rides in idle {:08X}: {} (was: {})", passenger.GetFormID(), idle->GetFormID(), played, before);
    wait = kRetrySeconds;
}

using pose::kMaxRiders;

// The companions near the player teleport to the trailer's seats (PlaceOnTrailer), the vehicle's, then the back (RideOf), and ride
// there, restrained. `aloft`: none is left to fall, so one with no seat rides out of sight.
void BoardPassengers(Drive& d, RE::PlayerCharacter& player, bool aloft)
{
    if (!passengers) return;
    static auto* person = fusionframework::forms::LookupForm<RE::BGSKeyword>(0x013794, "Fallout4.esm");
    static auto* dogSit = fusionframework::forms::LookupForm<RE::TESIdleForm>(0x000991, "B21_Vehicles.esp");
    static auto* sit = fusionframework::forms::LookupForm<RE::TESIdleForm>(0x000990, "B21_Vehicles.esp");
    // A dog sits behind its origin and on the cushion; a person's origin is the floor under it.
    constexpr Vec3 kDogOnCushion{0, 35, 24};
    const auto& seats = d.config->seats;
    const auto& cart = d.config->trailer;
    const auto before = d.passengers.size();
    std::size_t taken = 0;
    auto companions = FindCompanions(d, player);
    std::erase_if(companions, [](RE::Actor* actor) { return TeamDrives(*actor); });
    const auto dogSeat = DogSeat(*d.config);
    if (dogSeat) std::ranges::stable_partition(companions, [](const RE::Actor* actor) { return IsDog(*actor); });
    for (auto* companion : companions) {
        if (d.passengers.size() + d.gunners.size() >= kMaxRiders) break;
        const bool powerArmor = RE::PowerArmor::ActorInPowerArmor(*companion);
        const bool isPerson = companion->race && companion->race->HasKeyword(person) && !powerArmor;
        const bool isDog = IsDog(*companion);
        // With the cart off a dog runs along: a bike's own second seat is a person's.
        if (isDog && cart && cart->dog && !dogCart) continue;
        Drive::Passenger towed{companion->GetHandle()};
        if (isDog && cart && cart->dog && !std::ranges::contains(d.passengers, true, &Drive::Passenger::cart)) {
            towed.cart = true;
            towed.seat = *cart->dog;
            towed.idle = dogSit;
        } else if (cart) {
            const auto full = [&](std::size_t i) { return std::ranges::any_of(d.passengers, [i](const Drive::Passenger& p) { return p.cart && p.place == i; }); };
            if (const auto place = PlaceOnTrailer(*cart, isPerson || isDog, full)) {
                const auto& seat = cart->seats[*place];
                towed.cart = true;
                towed.place = *place;
                towed.seat = seat.at + (isDog && !seat.stand ? kDogOnCushion : Vec3{});
                if (!seat.stand) towed.idle = isDog ? dogSit : sit;
            }
        }
        if (towed.cart) {
            companion->DrawWeaponMagicHands(false);
            RestrainRider(*companion);
            towed.savedGroup = SetRiderGroup(*companion, kCameraGroup);
            spdlog::info("vehicles: {:08X} rides on the trailer", companion->GetFormID());
            d.passengers.push_back(towed);
            continue;
        }
        while (std::ranges::contains(d.passengers, taken + 1, &Drive::Passenger::ride)) ++taken;
        const auto full = [&](std::size_t i) { return std::ranges::contains(d.passengers, i, &Drive::Passenger::ride); };
        auto ride = isDog && dogSeat && !full(*dogSeat) ? dogSeat : RideOf(*d.config, taken, isPerson || isDog, full, powerArmor);
        if (!ride && aloft) ride = kInBack;
        // One who only stands may find no place where a person or a dog still would.
        if (!ride) continue;
        if (d.config->rider.sidecar && (isDog ? ride != dogSeat : !isPerson)) continue;
        Drive::Passenger rider{companion->GetHandle(), d.seat, true};
        rider.ride = *ride;
        if (*ride != kInBack) {
            const auto& seat = seats[*ride];
            // The seats' offsets are metres in chassis space; the driver's is where the furniture put the player.
            rider.seat = d.seat + (seat.offset - seats[0].offset) * kHavokToGame;
            rider.hidden = d.config->hideDriver && !seat.stand;
            rider.facingDeg = seat.facingDeg;
            if (isDog) {
                rider.idle = dogSit;
                rider.facingDeg = seat.dogFacingDeg.value_or(seat.facingDeg);
                if (seat.dog) rider.seat = *seat.dog;
                else if (!seat.stand) rider.seat = rider.seat + SeatFacing({}, rider.facingDeg).Apply(kDogOnCushion);
                // Dogmeat's rear paws reach 1.36 units below the origin in SitIdle.
                if (seat.floor) rider.seat.z = std::max(rider.seat.z, *seat.floor + 1.5F);
            } else if (!seat.stand && !seat.cargoFloor && powerArmor) {
                rider.powerBench = true;
            } else if (!seat.stand && isPerson) {
                rider.idle = sit;
                if (rider.idle && seat.cargoFloor) rider.seat.z -= kSitHeight;
                rider.pillion = rider.idle && seat.feet;
                if (rider.idle && !rider.pillion) {
                    rider.footrest = seat.footrest;
                    rider.floor = seat.floor;
                }
                rider.steers = rider.idle && seat.tiller;
            }
        }
        companion->DrawWeaponMagicHands(false);
        RestrainRider(*companion);
        rider.savedGroup = SetRiderGroup(*companion, kCameraGroup);
        spdlog::info("vehicles: {:08X} rides in {}", companion->GetFormID(), *ride == kInBack ? "the back" : std::format("seat {}", *ride));
        d.passengers.push_back(rider);
    }
    if (d.passengers.size() > before) Bark(d, "enter_vehicle");
}

// Their gun is out of sight again, and the arm their idle's (a pillion's goes back to the driver's waist).
void PutGunAway(Drive::Passenger& rider, RE::Actor& actor)
{
    rider.gunHold = 0;
    if (!std::exchange(rider.gunUp, false)) return;
    ridegun::Release(actor);
    if (!rider.Posed()) pose::Clear(rider.PoseSlot());
}

// They can move again, where they are.
void ReleasePassenger(Drive::Passenger& rider, RE::Actor& actor)
{
    PutGunAway(rider, actor);
    if (rider.deck) ridegun::Carry(actor, false);
    if (rider.idle) StopIdle(actor);
    if (rider.idle && IsDog(actor)) actor.SetGraphVariableBool("bFreezeRotationUpdate", false);
    if (rider.Posed()) pose::Clear(rider.PoseSlot());
    SetRestrained(actor, false);
    SetRiderGroup(actor, rider.savedGroup);
    if (auto* body = actor.Get3D(); body && rider.hidden) body->SetAppCulled(false);
}

// Nothing but CarryPassengers should move someone who rides: a companion elsewhere than it last set them is being
// walked, warped or pushed by the engine or another mod. Said at most every ten seconds each.
void LogDrift(const Drive& d, Drive::Passenger& rider, RE::Actor& actor, float delta)
{
    constexpr float kDrift = 20.0F, kAgainSeconds = 10.0F;
    rider.logWait -= delta;
    if (!rider.placed || rider.logWait > 0) return;
    const Vec3 off = ToVec(actor.data.location) - *rider.placed;
    if (off.Length() < kDrift) return;
    rider.logWait = kAgainSeconds;
    spdlog::warn("vehicles: {:08X} was moved {:.0f} {:.0f} {:.0f} off their seat on {} in a frame ({})", actor.GetFormID(), off.x, off.y, off.z,
        d.config->editorId, StateOf(actor));
}

// The middle of a body, where a gunner aims.
Vec3 BodyMiddle(const RE::Actor& actor)
{
    const auto* body = actor.Get3D();
    return body && body->worldBound.fRadius > 0 ? ToVec(body->worldBound.center) : ToVec(actor.data.location) + kUp * 60.0F;
}

// The player's nearest enemy within `range` of `from` whom `reaches` (given the middle of their body) takes, with nothing
// solid between.
template <class Reaches>
RE::ObjectRefHandle NearestEnemy(RE::PlayerCharacter& player, RE::TESObjectREFR& ref, Vec3 from, float range, Reaches reaches)
{
    auto* lists = RE::ProcessLists::GetSingleton();
    if (!lists) return {};
    std::vector<std::pair<float, RE::NiPointer<RE::Actor>>> enemies;
    for (const auto& handle : lists->highActorHandles) {
        const auto actor = handle.get();
        if (!actor || actor.get() == &player || actor->IsDead(false) || actor->IsDisabled() || !actor->Get3D()) continue;
        const Vec3 at = BodyMiddle(*actor);
        if (const float off = (at - from).Length(); off <= range && reaches(at) && actor->GetHostileToActor(&player)) enemies.emplace_back(off, actor);
    }
    std::ranges::sort(enemies, {}, [](const auto& enemy) { return enemy.first; });
    for (const auto& [_, enemy] : enemies)
        if (!gunfire::Pick(ref.GetParentCell(), from, BodyMiddle(*enemy), false)) return enemy->GetHandle();
    return {};
}

// [Vehicles] bCompanionShooting.
bool passengerGuns = false;

// A person on a seat that lets them shoot (seats[].gun, seats[].rifle) raises the gun in their right hand at the player's enemies
// while the player is in combat, and fires in bursts, as a raider from the saddle (RiderGunUp): only within the seat's
// arc, clear of everyone else aboard (`others`: their origins, chassis frame). `at` their origin, `on` the chassis as
// drawn, `faces` the seat's facing. While it is up: where it aims, from `at`, for the pose; `fires` the trigger, for
// ridegun::Trigger once the pose is on the skeleton. Someone holding nothing the seat has an arc for only rides.
// `crewTarget`: they are an NPC's crew, and shoot at that alone, if there is one.
std::optional<Vec3> PassengerGun(const Drive& d, Drive::Passenger& rider, RE::Actor& actor, RE::PlayerCharacter& player, RE::TESObjectREFR& ref, const Basis& on,
    const Basis& faces, Vec3 at, std::span<const Vec3> others, float delta, bool& fires, const std::optional<Vec3>* crewTarget)
{
    fires = false;
    // On a deck they face whom they shoot at; the shoulder is a standing one's.
    static const Seat kOnFoot{.gun = SeatGun{-70, 70}, .rifle = SeatGun{-70, 70}, .rise = 30};
    const auto* seat = rider.deck ? (rider.deck->walking ? nullptr : &kOnFoot)
        : rider.cart || rider.hidden || !rider.idle || rider.ride >= d.config->seats.size() || IsDog(actor) ? nullptr : &d.config->seats[rider.ride];
    const auto kind = (passengerGuns || crewTarget) && seat && (seat->gun || seat->rifle) ? ridegun::Carried(actor) : longgun::Kind::kNone;
    const auto* arc = seat ? passengergun::ArcFor(*seat, kind) : nullptr;
    if (!arc) {
        rider.sees = false;
        if (crewTarget && *crewTarget && (**crewTarget - at).Length() < passengergun::kRange) ArmRider(rider.armWait, actor, delta);
        PutGunAway(rider, actor);
        return std::nullopt;
    }
    const auto& limits = kind == longgun::Kind::kLong ? longgun::kReach : ridegun::kArmReach;
    const Vec3 shoulder = at + faces.Apply(passengergun::kShoulder + kUp * seat->rise);
    const Vec3 local = rider.seat + on.ApplyInverse(shoulder - at);
    const auto aimAt = [&](Vec3 middle) -> std::optional<Aim> {
        if (!passengergun::ClearOfRiders(local, rider.seat + on.ApplyInverse(middle - at), others)) return std::nullopt;
        return passengergun::AimInSeat(faces.ApplyInverse(middle - shoulder), *arc, limits);
    };
    if ((rider.lookIn -= delta) <= 0) {
        rider.lookIn = gunner::kLookSeconds;
        if (crewTarget) {
            const auto& middle = *crewTarget;
            // Their own crew is ClearOfRiders' to miss, so the lane is checked for others from past the hull.
            constexpr float kPastHull = 400.0F;
            rider.sees = middle && (*middle - shoulder).Length() < passengergun::kRange && aimAt(*middle) &&
                !gunfire::Pick(ref.GetParentCell(), shoulder, *middle, false) &&
                !AllyInFire(actor, false, shoulder + Unit(*middle - shoulder) * kPastHull, *middle);
        } else rider.target = player.IsInCombat() && !Waits(actor)
            ? NearestEnemy(player, ref, shoulder, passengergun::kRange, [&](Vec3 middle) { return aimAt(middle).has_value(); })
            : RE::ObjectRefHandle{};
    }
    std::optional<Aim> wanted;
    float reach = 1000.0F;
    if (const auto enemy = ActorOf(rider.target); enemy && !enemy->IsDead(false)) {
        wanted = aimAt(BodyMiddle(*enemy));
        reach = (BodyMiddle(*enemy) - at).Length();
    }
    if (crewTarget && *crewTarget && rider.sees) {
        wanted = aimAt(**crewTarget);
        reach = (**crewTarget - at).Length();
    }
    const float settle = crewTarget ? npcdrive::kRaiderAimSeconds : npcdrive::kAimSeconds;
    if (wanted) {
        rider.aim = rider.gunUp ? gunner::Step(rider.aim, *wanted, delta) : GunAim{*wanted, {}};
        rider.gunHold = ridegun::kHoldSeconds;
    } else {
        rider.gunHold -= delta;
        rider.burst = -settle;
    }
    if (rider.gunHold <= 0) {
        PutGunAway(rider, actor);
        return std::nullopt;
    }
    if (actor.GetWeaponMagicDrawn()) actor.DrawWeaponMagicHands(false);
    const auto raised = ridegun::Raise(actor, shoulder + AimDirection(faces, rider.aim.at) * reach, at, faces.c1, faces.c0, delta, true);
    if (!raised) {
        PutGunAway(rider, actor);
        return std::nullopt;
    }
    if (!std::exchange(rider.gunUp, true)) {
        rider.burst = -settle;
        rider.raised = 0;
    }
    rider.raised = std::min({rider.raised + delta / longgun::kRaiseSeconds, rider.gunHold / longgun::kRaiseSeconds, 1.0F});
    fires = wanted && gunner::OnTarget(rider.aim.at, *wanted) && npcdrive::TriggerHeld(rider.burst, rider.deck ? rider.npcSlot - pose::kNpcSlot : rider.ride, delta, crewTarget != nullptr);
    return *raised - at;
}

// They walk their deck or stop to shoot at `target` (world), each on the clip for it.
void WalkDeck(Drive& d, Drive::Passenger& rider, RE::Actor& actor, const Basis& chassis, Vec3 origin, std::optional<Vec3> target, float delta)
{
    auto& walker = *rider.deck;
    static std::minstd_rand random{std::random_device{}()};
    std::uniform_real_distribution<float> roll{0.0F, 1.0F};
    std::vector<const deckwalk::Walker*> others;
    for (const auto& other : d.passengers)
        if (&other != &rider && other.deck && other.deck->path == walker.path) others.push_back(&*other.deck);
    const auto* process = actor.currentProcess ? actor.currentProcess->middleHigh : nullptr;
    const bool longGun = ridegun::Carried(actor) == longgun::Kind::kLong;
    const bool stepping = walker.walking && process && rider.idle && process->currentIdle == rider.idle && rider.idle == DeckIdle(longGun, true);
    const auto& path = d.config->boat->walks[walker.path];
    deckwalk::Walk(walker, path, others, target ? std::optional(chassis.ApplyInverse(*target - origin)) : std::nullopt, stepping, roll(random), roll(random), delta);
    rider.seat = deckwalk::AlongPath(path, walker.at).at;
    rider.facingDeg = walker.facing / kDegToRad;
    auto* next = DeckIdle(longGun, walker.walking);
    if (rider.idle == next) return;
    if (rider.idle) {
        StopSeatIdle(actor);
        rider.idleWait = kIdleStopSeconds;
    }
    rider.idle = next;
}

void CarryPassengers(Drive& d, RE::PlayerCharacter& player, RE::TESObjectREFR& ref, const Basis& chassis, Vec3 origin, float delta,
    const std::optional<Vec3>* crewTarget = nullptr)
{
    std::erase_if(d.passengers, [](Drive::Passenger& rider) {
        const auto actor = ActorOf(rider.actor);
        if (actor && !actor->IsDead(true)) return false;
        if (actor) ReleasePassenger(rider, *actor);
        return true;
    });
    const auto cart = std::ranges::contains(d.passengers, true, &Drive::Passenger::cart) ? std::optional(CartPose(d, &ref, chassis, origin)) : std::nullopt;
    // A two-wheeler's lean is drawn, not the chassis' (Seat): its riders go over with it, as the driver does (Place).
    const Basis leaned = Compose(chassis, AxisRotation(kForward, d.bodyLean));
    float tillerTurn = 0;
    auto* tilled = d.built && d.built->tiller ? &*d.built : nullptr;
    if (tilled) {
        // With nobody at it the rudder lies amidships. A right turn swings the blade to starboard, the tiller to port.
        constexpr float kTillerSeconds = 0.6F;
        const auto helm = std::ranges::find_if(d.passengers, &Drive::Passenger::steers);
        d.tiller = EasedSteer(d.tiller, helm != d.passengers.end() ? boat::ControlsOf(Steered(d)).rudder : 0.0F, delta, kTillerSeconds);
        tillerTurn = d.tiller * std::ranges::find_if(d.config->seats, [](const Seat& s) { return s.tiller.has_value(); })->tiller->deg * kDegToRad;
        tilled->tiller->local.rotate = ToNi(RotateZ(tillerTurn));
        UpdateNode(tilled->tiller.get());
    }
    for (auto& rider : d.passengers) {
        const auto actor = ActorOf(rider.actor);
        if (rider.deck) WalkDeck(d, rider, *actor, chassis, origin, crewTarget ? *crewTarget : std::nullopt, delta);
        const auto& on = rider.cart ? cart->rotation : leaned;
        const Basis faces = SeatFacing(on, rider.facingDeg);
        const float heading = Heading(faces.c1);
        LogDrift(d, rider, *actor, delta);
        if (Ridden(d)) KeepRiderGroup(*actor, rider.savedGroup);
        RestrainRider(*actor);
        Vec3 at = (rider.cart ? cart->origin : origin) + on.Apply(rider.seat);
        // A submarine's, out of sight, stay over the water it dives under: only the player is kept from swimming (Sealed).
        if (Dived(d) && d.waterZ) at.z = std::max(at.z, *d.waterZ + 100.0F);
        actor->SetPosition(ToNi(at), true);
        rider.placed = at;
        actor->SetHeading(heading);
        HoldRider(*actor);
        KeepIdle(*actor, rider.idle, rider.idleWait, delta);
        // The vehicle's turning is the rider's: ActorTurnDeltaChannel queues TurnLeft / TurnRight from it unless this is
        // set, and Dogmeat's graph leaves a sit for a turn in place on them (a person's furniture loop takes no turn).
        if (rider.idle && IsDog(*actor)) actor->SetGraphVariableBool("bFreezeRotationUpdate", true);
        // A pillion's skeleton is turned by their pose, so their 3D only faces the way it goes.
        std::vector<Vec3> others{RiderSeat(d)};
        for (const auto& other : d.passengers)
            if (&other != &rider && !other.cart && !other.hidden) others.push_back(other.seat);
        for (const auto& gunner : d.gunners) others.push_back(gunner.spot);
        bool fires = false;
        const auto aim = PassengerGun(d, rider, *actor, player, ref, on, faces, at, others, delta, fires, crewTarget);
        if (rider.powerBench) {
            pose::Set(*actor, pose::PowerBenchPose(faces), rider.PoseSlot());
        } else if (rider.pillion) {
            auto asked = pose::PillionPose(on, rider.seat, d.seat, *d.config->seats[rider.ride].feet, d.sway);
            asked.aim = aim;
            asked.raised = rider.raised;
            pose::Set(*actor, asked, rider.PoseSlot());
        } else if (aim || rider.Posed()) {
            auto asked = pose::SeatPose(on, faces, rider.seat, rider.footrest, aim, rider.floor);
            asked.raised = rider.raised;
            asked.rise = aim && !rider.deck ? d.config->seats[rider.ride].rise : 0.0F;
            if (rider.steers && tilled && !aim) pose::HoldTiller(asked, on, rider.seat, tilled->tillerPivot, tillerTurn, *d.config->seats[rider.ride].tiller);
            pose::Set(*actor, asked, rider.PoseSlot());
        }
        // SetPosition moves only the 3D root's local: the skeleton the frame draws follows it now (Seat, below). A
        // restrained actor's 3D does not take its heading.
        if (auto* body = actor->Get3D()) {
            body->local.rotate = ToNi((rider.idle && !rider.pillion) || rider.powerBench ? faces : Stood(heading, 0));
            if (rider.hidden) body->SetAppCulled(true);
            UpdateNode(body);
        }
        // The gun is in the posed hands now, so its shot leaves this frame's muzzle.
        if (aim) ridegun::Trigger(*actor, fires);
        else if (rider.deck) ridegun::Carry(*actor, true);
    }
}

// --- Door gunners (GunnerRules.h) -----------------------------------------------------------------------

// Companions with a person's skeleton (ActorTypeNPC: ghouls and Nick Valentine too) near the vehicle teleport to its door
// guns and man them, the lead companion first.
void BoardGunners(Drive& d, RE::PlayerCharacter& player)
{
    if (!passengers || d.config->gunners.empty()) return;
    static auto* person = fusionframework::forms::LookupForm<RE::BGSKeyword>(0x013794, "Fallout4.esm");
    auto candidates = FindCompanions(d, player);
    // The NPC's own race: in power armor the actor's is PowerArmorRace.
    std::erase_if(candidates, [](RE::Actor* actor) {
        const auto* npc = actor->GetNPC();
        return !npc || !npc->formRace || !npc->formRace->HasKeyword(person) || TeamDrives(*actor);
    });
    for (std::size_t i = 0, next = 0; i < std::min(d.config->gunners.size(), pose::kMaxGunners) && next < candidates.size(); ++i) {
        if (!d.assets->doorGuns[i].form || std::ranges::contains(d.gunners, i, &Drive::Gunner::index)) continue;
        auto* actor = candidates[next++];
        Drive::Gunner gunner{i, actor->GetHandle()};
        // An NPC in power armor keeps its own race, and the stance clip on its power armor graph knocked the helmet and
        // torso plates off the frame: power armor is posed only, as the player's is.
        if (actor->race && actor->race->HasKeyword(person) && !RE::PowerArmor::ActorInPowerArmor(*actor)) gunner.idle = GunnerStance();
        actor->DrawWeaponMagicHands(false);
        RestrainRider(*actor);
        gunner.savedGroup = SetRiderGroup(*actor, kCameraGroup);
        spdlog::info("vehicles: {:08X} mans door gun {}", actor->GetFormID(), i);
        d.gunners.push_back(std::move(gunner));
    }
}

// The gunner's hands come off the gun and they can move again.
void ReleaseGunner(Drive::Gunner& gunner, RE::Actor* actor)
{
    StopFireLoop(gunner);
    pose::Clear(gunner.poseSlot);
    if (!actor) return;
    if (gunner.stowedWeapon && actor->GetWeaponMagicDrawn()) gunner.stowedWeapon->SetAppCulled(false);
    if (auto* body = gunner.relieved ? actor->Get3D() : nullptr) body->SetAppCulled(false);
    if (gunner.idle && !actor->IsDead(true)) StopSeatIdle(*actor);
    SetRestrained(*actor, false);
    SetRiderGroup(*actor, gunner.savedGroup);
}

// The nearest enemy of the player in the gun's arc and range with nothing solid between.
RE::ObjectRefHandle FindTarget(const DoorGun& gun, RE::PlayerCharacter& player, RE::TESObjectREFR& ref, const Basis& door, Vec3 muzzle)
{
    return NearestEnemy(player, ref, muzzle, gun.range, [&](Vec3 at) { return gunner::AimInArc(door.ApplyInverse(at - muzzle), gun.weapon.arc).has_value(); });
}

// A deck mortar shares the mech's toss. The station's arc limits what the crew can see, not the raised pose.
Vec3 MortarRelease(const Gun& gun, Vec3 from, Vec3 target)
{
    const auto* projectile = ProjectileOf(gun);
    return mech::HurlVelocity(from, target, projectile ? projectile->data.gravity * plane::kWorldGravity : plane::kWorldGravity);
}

// Bomb bays and mortars supply their own release. Other stations fire down the barrel, a companion's shots strayed a little.
void FireDoorGun(Drive& d, Drive::Gunner& g, const Gun& gun, RE::Actor& actor, RE::TESObjectREFR& ref, RE::NiAVObject& muzzle, const Basis& aimed,
    std::optional<Vec3> release = std::nullopt)
{
    const float interval = std::max(0.1F, gun.form->weaponData.attackDelaySec);
    auto* projectile = ProjectileOf(gun);
    const bool players = actor.IsPlayerRef();
    if (!projectile || !g.power.TryFire(gun.config, interval, players && GodMode())) return;
    static std::minstd_rand random{std::random_device{}()};
    const float spread = players ? 0.0F : gunner::kSpread;
    std::uniform_real_distribution<float> stray(-spread, spread);
    const float speed = release ? release->Length() : 0.0F;
    const Vec3 direction = release ? *release * (1.0F / speed) : AimDirection(aimed, {stray(random), stray(random)});
    const Vec3 origin = ToVec(muzzle.world.translate) + direction * (gun.config.lob ? 0.0F : 30.0F);
    gunfire::Launch(*gun.form, *projectile, actor, ref.GetParentCell(), origin, direction, release ? std::optional(speed) : std::nullopt);
    Flash(d, *projectile, muzzle);
    FireSound(g, gun.fireSound ? gun.fireSound : gun.form->weaponData.attackSound, muzzle, ToNi(origin), Ridden(d));
    ShowStreams(g, ref, gun);
}

struct DoorGunNodes {
    RE::NiAVObject *yaw, *tilt, *muzzle;
    explicit operator bool() const { return yaw && tilt && muzzle; }
};

DoorGunNodes NodesOf(RE::TESObjectREFR& ref, const DoorGun& config)
{
    return {Find(ref, config.yaw), Find(ref, config.tilt), Find(ref, config.weapon.muzzles[0].node)};
}

// What a gun is bolted to, as this frame draws it: the vehicle at `pose`, or its trailer. None while that is not loaded.
struct GunMount {
    RE::TESObjectREFR* ref;
    Pose pose;
};

std::optional<GunMount> MountOf(const DoorGun& gun, RE::TESObjectREFR& ref, const Pose& pose)
{
    if (!gun.onTrailer) return GunMount{&ref, pose};
    auto* trailer = TrailerOf(ref);
    auto* root = trailer ? trailer->Get3D() : nullptr;
    if (!root) return std::nullopt;
    return GunMount{trailer, {FromNi(root->world.rotate), ToVec(root->world.translate)}};
}

// The way a gun faces, right of the vehicle's own.
float Facing(const DoorGun& gun, RE::TESObjectREFR& ref)
{
    const auto* root = ref.Get3D();
    const auto mount = root ? MountOf(gun, ref, {FromNi(root->world.rotate), {}}) : std::nullopt;
    return gun.facingDeg * kDegToRad + (mount && gun.onTrailer ? Heading(mount->pose.rotation.c1) - Heading(FromNi(root->world.rotate).c1) : 0.0F);
}

// The gun turns toward `target`, and whoever mans it goes round behind it. Returns the barrel's axes.
Basis TurnDoorGun(Drive::Gunner& g, const DoorGun& config, const DoorGunNodes& nodes, const Pose& mount, const Basis& chassis, Vec3 origin, Aim target, float delta)
{
    g.aim = gunner::Step(g.aim, target, delta);
    const Basis turned = Compose(Compose(mount.rotation, gunner::Door(config)), RotateZ(-g.aim.at.yaw)), aimed = Compose(turned, RotateX(g.aim.at.pitch));
    Turn(*nodes.yaw, turned);
    Turn(*nodes.tilt, aimed);
    const Vec3 grips = ToVec(nodes.tilt->world.translate) + aimed.Apply((config.grips[0] + config.grips[1]) * 0.5F);
    const Vec3 stands = gunner::Stand(config, mount.rotation.ApplyInverse(grips - mount.origin), g.aim.at.yaw);
    g.spot = config.onTrailer ? chassis.ApplyInverse(mount.origin + mount.rotation.Apply(stands) - origin) : stands;
    return aimed;
}

// While `fires`: its shots, their loop and the barrel's spin.
void RunDoorGun(Drive& d, Drive::Gunner& g, RE::Actor& actor, RE::TESObjectREFR& ref, RE::NiAVObject& muzzle, const Basis& aimed, bool fires, float delta,
    std::optional<Vec3> release = std::nullopt)
{
    const auto& gun = d.assets->doorGuns[g.index];
    if (fires) FireDoorGun(d, g, gun, actor, ref, muzzle, aimed, release);
    const bool firing = FireLoopOn(fires, g.power.sinceShot, std::max(0.1F, gun.form->weaponData.attackDelaySec));
    if (!firing) StopFireLoop(g);
    if (auto* barrel = firing ? Find(ref, d.config->gunners[g.index].barrel) : nullptr) {
        g.spin = std::remainder(g.spin + gunner::kSpinPerSecond * delta, 2.0F * kPi);
        barrel->local.rotate = ToNi(RotateY(g.spin));
        UpdateNode(barrel);
    }
}

Vec3 Carried(const Drive& d, Vec3 seat);
Basis Carriage(const Drive& d);

// Each gunner's gun turns on its target and fires; they stand behind it, hands on its grips.
// `ours`: of a companion's vehicle, who look for the player's enemies themselves as those aboard the player's do.
void CarryGunners(Drive& d, RE::PlayerCharacter& player, RE::TESObjectREFR& ref, const Basis& chassis, Vec3 origin, float delta,
    std::optional<Vec3> crewTarget = {}, bool ours = false)
{
    const bool companions = Ridden(d);
    ours |= companions;
    std::erase_if(d.gunners, [companions](Drive::Gunner& g) {
        const auto held = g.actor.get();
        auto* actor = held ? held->As<RE::Actor>() : nullptr;
        if (actor && !actor->IsDead(true) && (companions || (!actor->IsDeleted() && !actor->IsDisabled() && actor->Get3D()))) return false;
        ReleaseGunner(g, actor);
        return true;
    });
    for (auto& g : d.gunners) {
        const auto& config = d.config->gunners[g.index];
        const auto held = g.actor.get();
        auto& actor = *held->As<RE::Actor>();
        if (companions) KeepRiderGroup(actor, g.savedGroup);
        RestrainRider(actor);
        const bool driving = d.copilot == g.actor;
        const bool relieved = driving ? d.config->hideDriver : d.mine && d.mine->index == g.index;
        const bool hidden = relieved || (!driving && config.hidden);
        if (auto* body = actor.Get3D()) {
            if (hidden || g.relieved) body->SetAppCulled(hidden);
            g.relieved = hidden;
            // A restrained gunner can stay drawn through both seat idles even after the holster request.
            static const RE::BSFixedString weaponBone{"WEAPON"};
            if (auto* weapon = body->GetObjectByName(weaponBone); weapon && !weapon->GetAppCulled()) {
                weapon->SetAppCulled(true);
                g.stowedWeapon.reset(weapon);
            }
        }
        if (driving) {
            const float heading = RiderHeading(d, chassis) + d.seatHeading + d.cabYaw;
            actor.SetPosition(ToNi(origin + chassis.Apply(Carried(d, d.seat))), true);
            actor.SetHeading(heading);
            HoldRider(actor);
            if (g.idle) KeepIdle(actor, DriverSit(), g.idleWait, delta);
            if (auto* body = actor.Get3D()) body->local.rotate = ToNi(Stood(heading, 0));
            continue;
        }
        if (relieved) {
            actor.SetPosition(ToNi(origin + chassis.Apply(d.mine->spot)), true);
            HoldRider(actor);
            continue;
        }
        const auto mount = MountOf(config, ref, {chassis, origin});
        const auto nodes = mount ? NodesOf(*mount->ref, config) : DoorGunNodes{};
        if (!nodes) continue;

        const Basis door = Compose(mount->pose.rotation, gunner::Door(config));
        const Vec3 from = ToVec(nodes.muzzle->world.translate);
        if ((g.lookIn -= delta) <= 0) {
            g.lookIn = gunner::kLookSeconds;
            if (ours) g.target = FindTarget(config, player, ref, door, from);
            // The fight around them has them draw their own weapon, which the hands on the grips would hold.
            if (actor.GetWeaponMagicDrawn()) actor.DrawWeaponMagicHands(false);
        }
        std::optional<Aim> wanted;
        std::optional<Vec3> release;
        Vec3 at{};
        if (!ours) {
            if (crewTarget && (*crewTarget - from).Length() <= config.range) {
                at = *crewTarget;
                wanted = gunner::AimInArc(door.ApplyInverse(at - from), config.weapon.arc);
                if (wanted && gunfire::Pick(ref.GetParentCell(), from, at, false)) wanted.reset();
            }
        } else if (const auto target = g.target.get())
            if (const auto* enemy = target->As<RE::Actor>(); enemy && !enemy->IsDead(false)) {
                at = BodyMiddle(*enemy);
                wanted = gunner::AimInArc(door.ApplyInverse(at - from), config.weapon.arc);
                if (wanted && config.weapon.drop) {
                    const auto* projectile = ProjectileOf(d.assets->doorGuns[g.index]);
                    const Vec3 ship = d.haveVelocity ? d.lastVelocity * kHavokToGame : Vec3{};
                    const float gravity = projectile ? projectile->data.gravity * plane::kWorldGravity : plane::kWorldGravity;
                    release = gunner::BombRelease(from, ship, ToVec(enemy->data.location), gravity);
                }
            }
        if (wanted && config.weapon.lob) {
            release = MortarRelease(d.assets->doorGuns[g.index], from, at);
            wanted = AimAngles(door.ApplyInverse(*release));
        }
        const Aim idle{0, config.weapon.lob ? 35.0F * kDegToRad : 0};
        const Basis aimed = TurnDoorGun(g, config, nodes, mount->pose, chassis, origin, wanted.value_or(idle), delta);
        g.power.Step(delta, config.weapon);
        // A bomb bay's chute follows the target as a sight; it lets go only once a bomb from here can land on them.
        bool fires = wanted && gunner::OnTarget(g.aim.at, *wanted) && (!config.weapon.drop || release);
        if (!companions && d.config->boat) {
            if (!wanted) g.burst = -npcdrive::kRaiderAimSeconds;
            else fires = npcdrive::InBurst(g.burst, g.index, delta, true) && fires;
        }
        RunDoorGun(d, g, actor, *mount->ref, *nodes.muzzle, aimed, fires, delta, release);

        const Vec3 stands = origin + chassis.Apply(g.spot);
        const float heading = Heading(Compose(door, RotateZ(-g.aim.at.yaw)).c1);
        actor.SetPosition(ToNi(stands), true);
        actor.SetHeading(heading);
        HoldRider(actor);
        KeepIdle(actor, g.idle, g.idleWait, delta);
        pose::Set(actor, pose::GunnerPose(config, door, g.aim.at, ToVec(nodes.tilt->world.translate) - stands, Stood(heading, 0)), g.poseSlot);
        // A restrained actor's 3D does not take its heading.
        if (auto* body = actor.Get3D()) {
            body->local.rotate = ToNi(Stood(heading, 0));
            UpdateNode(body);
        }
    }
}

// --- The player at a mounted gun (DoorGun::player) ------------------------------------------------------

// Whether the player can man gun `i`: none of it shot off or taken off, its weapon loaded.
bool GunFree(const Drive& d, RE::TESObjectREFR& ref, std::size_t i)
{
    if (i >= d.config->gunners.size() || i >= d.assets->doorGuns.size()) return false;
    const auto& config = d.config->gunners[i];
    if (!config.player || !d.assets->doorGuns[i].form) return false;
    const auto mount = MountOf(config, ref, {});
    const auto nodes = mount ? NodesOf(*mount->ref, config) : DoorGunNodes{};
    if (!nodes) return false;
    // A lost part stays in the 3D, not drawn.
    const auto* root = mount->ref->Get3D();
    for (const RE::NiAVObject* node = nodes.muzzle; node && node != root; node = node->parent)
        if (node->GetAppCulled()) return false;
    return true;
}

// The gun follows the player's look as far as its arc goes and fires on the trigger; the reticle marks its line.
void UpdateOwnGun(Drive& d, RE::PlayerCharacter& player, RE::TESObjectREFR& ref, const Basis& chassis, float delta)
{
    PoseRecoils(d, ref, delta);
    RemoveFlashes(d, delta);
    auto& g = *d.mine;
    const auto& config = d.config->gunners[g.index];
    const auto& gun = d.assets->doorGuns[g.index];
    if (auto* rounds = RoundsOf(gun)) ammo::Reload(ref, *gun.form, gun.slot, *rounds, gun.config, g.power, delta);
    else g.power.Step(delta, gun.config);
    const Vec3 origin = ToVec(ref.Get3D()->world.translate);
    const auto mount = MountOf(config, ref, {chassis, origin});
    const auto nodes = mount ? NodesOf(*mount->ref, config) : DoorGunNodes{};
    if (!nodes) return d.aimPoint.reset();
    const Vec3 muzzle = ToVec(nodes.muzzle->world.translate);
    // SightPoint measures from the camera. The Constitution's chase camera alone can be a station's full range away.
    const float sight = config.weapon.lob ? config.range + (gunfire::CameraPoint(0) - muzzle).Length() : kAimRange;
    Vec3 target = gunfire::SightPoint(ref.GetParentCell(), muzzle, sight, false);
    if (config.weapon.lob && (target - muzzle).Length() > config.range) target = muzzle + Unit(target - muzzle) * config.range;
    const Basis door = Compose(mount->pose.rotation, gunner::Door(config));
    const Aim wanted = AimAngles(door.ApplyInverse(target - muzzle)), held = HullGunAim(wanted, config.weapon.arc);
    const bool reaches = held.yaw == wanted.yaw && held.pitch == wanted.pitch;
    if (config.weapon.lob) {
        const Vec3 release = MortarRelease(gun, muzzle, target);
        const Aim raised{held.yaw, AimAngles(door.ApplyInverse(release)).pitch};
        const Basis aimed = TurnDoorGun(g, config, nodes, mount->pose, chassis, origin, raised, delta);
        RunDoorGun(d, g, player, *mount->ref, *nodes.muzzle, aimed, d.fireDown && reaches && gunner::OnTarget(g.aim.at, raised), delta, release);
        d.aimPoint = reaches ? std::optional(target) : std::nullopt;
        return;
    }
    const Basis aimed = TurnDoorGun(g, config, nodes, mount->pose, chassis, origin, held, delta);
    if (config.firstPersonEye) {
        const Vec3 eye = ToVec(nodes.tilt->world.translate) + aimed.Apply(*config.firstPersonEye);
        g.spot = chassis.ApplyInverse(eye - origin) - kUp * gunner::kEye;
    }
    RunDoorGun(d, g, player, *mount->ref, *nodes.muzzle, aimed, d.fireDown, delta);
    const Vec3 from = ToVec(nodes.muzzle->world.translate);
    const float range = reaches ? (target - from).Length() : kAimRange * gunfire::Pick(ref.GetParentCell(), from, from + aimed.c1 * kAimRange, false).value_or(1.0F);
    d.aimPoint = from + aimed.c1 * range;
}

// The player behind their gun as Place stood them, hands on its grips.
void PoseAtGun(Drive& d, RE::PlayerCharacter& player, RE::TESObjectREFR& ref, const Basis& drawn, Vec3 origin)
{
    const auto& g = *d.mine;
    const auto& config = d.config->gunners[g.index];
    if (config.hidden) return pose::Clear();
    const auto mount = MountOf(config, ref, {drawn, origin});
    const auto nodes = mount ? NodesOf(*mount->ref, config) : DoorGunNodes{};
    if (!nodes) return pose::Clear();
    const bool first = FirstPerson();
    // As PoseRider's: the engine pitches the first-person arms with the look, and FirstUpdate turns the view by headTurn.
    const Basis level = Stood(RiderHeading(d, drawn) + d.headingOffset, first ? player.data.angle.x : 0.0F);
    const Vec3 stands = origin + drawn.Apply(d.seatOnRoot);
    auto asked = pose::GunnerPose(config, Compose(mount->pose.rotation, gunner::Door(config)), g.aim.at, ToVec(nodes.tilt->world.translate) - stands,
        first && cameraMode != CameraMode::kFreeCam ? Compose(d.headTurn, level) : level);
    if (first) {
        MatchArmsFov(d);
        asked.firstPerson = true;
        asked.chest = (asked.hands[0] + asked.hands[1]) * 0.5F - drawn.c2 * kChestDrop;
    }
    pose::Set(player, asked);
}

// The player's hands off their gun, which a companion it was taken from has again as it is left.
void DropGun(Drive& d, bool keepView)
{
    if (!d.mine) return;
    if (!keepView && std::exchange(d.gunReturnThird, false) && FirstPerson()) SetCamera(RE::CameraState::k3rdPerson);
    d.alignGunView = false;
    StopFireLoop(*d.mine);
    if (const auto companion = std::ranges::find(d.gunners, d.mine->index, &Drive::Gunner::index); companion != d.gunners.end()) companion->aim = d.mine->aim;
    d.mine.reset();
    d.aimPoint.reset();
    pose::Clear();
}

bool CanTakeWheel(const Drive::Gunner& g)
{
    const auto actor = ActorOf(g.actor);
    return actor && !actor->IsDead(true) && !actor->IsDeleted() && !actor->IsDisabled() && actor->Get3D();
}

// From the driver's seat to gun `to`, from gun to gun, or (none) back to the driver's seat: whatever was held is let go,
// and the view starts over, the way the gun or the seat faces.
void SwitchSeat(Drive& d, RE::PlayerCharacter& player, RE::TESObjectREFR& ref, std::optional<std::size_t> to, float heading)
{
    const auto previousPilot = d.copilot;
    const bool holding = d.mine && (d.copilot || d.config->soloGunner);
    d.copilot = {};
    if (to) {
        // BoardGunners assigns human companions before passenger seating. Take the one being relieved first.
        for (auto& g : d.gunners) {
            if (!CanTakeWheel(g) || (d.copilot && g.index != *to)) continue;
            d.copilot = g.actor;
            if (g.index == *to) break;
        }
        if ((d.copilot || d.config->soloGunner) && !holding) {
            const Vec3 v = d.lastVelocity;
            const float speed = std::copysign(std::hypot(v.x, v.y), Dot(v, RotateZ(-heading).c1));
            // A rotor in level flight already carries the next physics step's gravity compensation in v.z.
            const bool level = !Airborne(d) || (d.config->rotor && d.climb == d.descend);
            d.course = {heading, speed, level ? 0.0F : v.z, d.throttle};
            if (d.config->airship) d.course = {heading, d.flight.air.speed, d.flight.air.climb};
        }
    }
    for (auto& g : d.gunners) {
        const bool wasDriving = g.actor == previousPilot;
        const bool driving = g.actor == d.copilot;
        if (wasDriving == driving) continue;
        pose::Clear(g.poseSlot);
        if (auto actor = ActorOf(g.actor); actor && g.idle && !actor->IsDead(true)) {
            StopSeatIdle(*actor);
            g.idleWait = kIdleStopSeconds;
        }
        if (driving) {
            StopFireLoop(g);
            spdlog::info("vehicles: {:08X} takes the controls at {:.1f} m/s, climb {:.1f} m/s", ActorOf(g.actor)->GetFormID(), d.course.speed, d.course.climb);
        }
    }
    const bool stationView = to && d.config->gunners[*to].firstPersonEye.has_value();
    DropGun(d, stationView);
    if (stationView && !FirstPerson()) {
        d.gunReturnThird = true;
        d.alignGunView = true;
        ShowFirstPerson(d);
    }
    d.keys = {};
    d.climb = d.descend = d.rudderLeft = d.rudderRight = d.boost = d.boostHeld = d.verticalBoost = d.hopHeld = false;
    d.lift.Press(false);
    d.unstuck.Press(false);
    d.fireDown = d.broadsideAsked = false;
    SetAiming(d, false);
    StopFireLoop(d);
    float pitch = d.config->firstPersonPitch * kDegToRad;
    d.headingOffset = d.seatHeading;
    if (to) {
        ShutHatches(d);
        d.ripple.reset();
        trajectory::Hide();
        d.gunHold = 0;
        d.gunAim.reset();
        ridegun::Release(player);
        d.keys.handbrake = (!d.copilot && !d.config->soloGunner) || std::abs(d.course.speed) < 0.5F;
        d.stopping = d.config->airship && !d.landing && (!d.copilot || d.stopping);
        auto& mine = d.mine.emplace(Drive::Gunner{*to});
        if (const auto companion = std::ranges::find(d.gunners, *to, &Drive::Gunner::index); companion != d.gunners.end()) {
            StopFireLoop(*companion);
            mine.aim = companion->aim;
        }
        if (const auto& gun = d.assets->doorGuns[*to]; RoundsOf(gun)) ammo::Restore(ref, *gun.form, gun.slot, gun.config, mine.power);
        d.headingOffset = Facing(d.config->gunners[*to], ref);
        pitch = d.config->gunners[*to].firstPersonPitch * kDegToRad;
    }
    // Power armor's skeleton has no such clips: posed only.
    static auto* person = fusionframework::forms::LookupForm<RE::BGSKeyword>(0x013794, "Fallout4.esm");
    if (to ? player.race && player.race->HasKeyword(person) : d.idle != nullptr) {
        auto* next = to ? GunnerStance() : DriverSit();
        if (d.idle && d.idle != next) {
            StopSeatIdle(player);
            d.idleWait = kIdleStopSeconds;
        }
        d.idle = next;
    }
    player.SetHeading(heading + d.headingOffset);
    player.data.angle.x = 0;
    if (auto* look = LookOfSeat()) *look = {0, pitch};
    d.chase = false;
    spdlog::info("vehicles: {}: the player takes {}", d.config->editorId, to ? std::format("gun {}", *to) : "the driver's seat");
}

// The switch key, and the way back to the driver's seat when the gun is shot off or taken off.
void StepGunSeat(Drive& d, RE::PlayerCharacter& player, RE::TESObjectREFR& ref, float heading, float speedKmh, float delta)
{
    if (!d.mine && !HasPlayerGun(*d.config)) return;
    if (d.gunKey.Step(delta, kGunSeatHoldSeconds)) {
        d.gunAsked = true;
        // Its release switches no view.
        d.pov.zoomed = true;
    }
    const bool asked = std::exchange(d.gunAsked, false);
    if (d.mine && (!GunFree(d, ref, d.mine->index) || (d.copilot && !std::ranges::any_of(d.gunners,
            [&](const auto& g) { return g.actor == d.copilot && CanTakeWheel(g); }))))
        return SwitchSeat(d, player, ref, std::nullopt, heading);
    if (!asked) return;
    std::vector<bool> free;
    for (std::size_t i = 0; i < d.config->gunners.size(); ++i) free.push_back(GunFree(d, ref, i));
    const auto to = gunner::NextSeat(free, d.mine ? std::optional(d.mine->index) : std::nullopt);
    if (!to && !d.mine) return;
    if (d.config->plane && !d.config->soloGunner && !d.mine && (Airborne(d) || speedKmh > kExitMaxSpeedKmh) && !std::ranges::any_of(d.gunners, CanTakeWheel))
        return Notify(i18n::Text("Land and stop before you take the gun.").c_str());
    SwitchSeat(d, player, ref, to, heading);
}

// `count` places to stand round `beside`: each the next clear spot of two rings with ground under it, else `beside`.
std::vector<Vec3> SpotsRound(RE::TESObjectCELL* cell, Vec3 beside, std::size_t count)
{
    constexpr int kRing = 8;
    constexpr float kWaistUp = 60.0F, kDown = 160.0F;
    const Vec3 waist = beside + kUp * kWaistUp;
    std::vector<Vec3> out;
    for (int i = 0; cell && i < 2 * kRing && out.size() < count; ++i) {
        const Vec3 spot = waist + RotateZ(2.0F * kPi * static_cast<float>(i % kRing) / kRing).Apply(kForward * (i < kRing ? 80.0F : 150.0F));
        if (gunfire::Pick(cell, waist, spot)) continue;
        if (const auto ground = gunfire::Pick(cell, spot, spot - kUp * kDown)) out.push_back(spot - kUp * (kDown * *ground));
    }
    out.resize(count, beside);
    return out;
}

// Everyone gets out, round `beside`, else beside their own seats, and is free again.
void UnloadCompanions(Drive& d, RE::TESObjectREFR* ref, std::optional<Vec3> beside)
{
    const auto aboard = CompanionsAboard(d);
    auto* root = ref ? ref->Get3D() : nullptr;
    const auto step = [&](RE::Actor& actor, Vec3 seat, bool right) {
        if (beside || !root) return;
        const auto probes = ExitProbes(seat, kExitSide);
        actor.SetPosition(ToNi(ToVec(ref->data.location) + FromNi(root->world.rotate).Apply(right ? probes[0] : probes[1])), true);
    };
    // A door gunner steps out through the door; on an airship's railing that is overboard, so they step in.
    const bool inboard = d.config->airship.has_value();
    for (auto& g : d.gunners) {
        const auto actor = ActorOf(g.actor);
        ReleaseGunner(g, actor.get());
        if (actor) step(*actor, g.spot, (g.spot.x >= 0) != inboard);
    }
    auto* cart = ref && d.config->trailer ? TrailerOf(*ref) : nullptr;
    for (auto& rider : d.passengers) {
        const auto actor = ActorOf(rider.actor);
        if (!actor) continue;
        ReleasePassenger(rider, *actor);
        if (auto* box = rider.cart && cart && !beside ? cart->Get3D() : nullptr)
            actor->SetPosition(ToNi(ToVec(box->world.translate) + FromNi(box->world.rotate).Apply(ExitProbes(rider.seat, kExitSide)[0])), true);
        else step(*actor, rider.seat, rider.seat.x >= d.seat.x);
    }
    d.gunners.clear();
    d.passengers.clear();
    if (!beside || !ref) return;
    const auto spots = SpotsRound(ref->GetParentCell(), *beside, aboard.size());
    for (std::size_t i = 0; i < aboard.size(); ++i) aboard[i]->SetPosition(ToNi(spots[i]), true);
}

// GameScript::MoveObjectTo, Papyrus MoveTo's body (GameIDs.h): `cell` an interior, else null with `world`.
void MoveObjectTo(RE::TESObjectREFR& ref, RE::TESObjectCELL* cell, RE::TESWorldSpace* world, Vec3 at, const RE::NiPoint3& angle)
{
    using Fn = void (*)(RE::TESObjectREFR&, const RE::ObjectRefHandle&, RE::TESObjectCELL*, RE::TESWorldSpace*, const RE::NiPoint3&, const RE::NiPoint3&);
    static REL::Relocation<Fn> move{ids::MoveObjectTo};
    move(ref, RE::ObjectRefHandle{}, cell, world, ToNi(at), angle);
}

// B21_Teams' members, and `also`, farther than `reach` from the player, loaded or not, warp to them. Teams' parallel
// teammates follow by their own mods' rules.
bool BringTeam(RE::PlayerCharacter& player, std::vector<std::uint32_t> also = {}, float reach = 2000.0F)
{
    const auto* teams = Teams();
    auto* cell = player.GetParentCell();
    if (!passengers || !cell) return false;
    if (FUSIONFRAMEWORK_API_HAS(teams, members) && teams->enabled()) {
        std::vector<B21Teams_Member> members(teams->members(nullptr, 0));
        members.resize(std::min<std::size_t>(members.size(), teams->members(members.data(), static_cast<std::uint32_t>(members.size()))));
        for (const auto& member : members)
            if (member.role != B21Teams_Parallel && std::ranges::find(also, member.formID) == also.end()) also.push_back(member.formID);
    }
    std::vector<RE::Actor*> behind;
    for (const auto id : also) {
        auto* actor = RE::TESForm::GetFormByID<RE::Actor>(id);
        // A member driving their own vehicle pulls up and gets off by itself (NpcDrive.inl).
        if (!actor || actor->IsDead(false) || actor->IsDisabled() || Waits(*actor) || actor->GetCurrentScene() || NpcRides(actor->GetHandle())) continue;
        const auto* other = actor->GetParentCell();
        const bool sameSpace = other && (cell->IsInterior() ? other == cell : !other->IsInterior() && other->worldSpace == cell->worldSpace);
        if (!sameSpace || (ToVec(actor->data.location) - ToVec(player.data.location)).Length() > reach) behind.push_back(actor);
    }
    const bool inside = cell->IsInterior();
    const auto spots = SpotsRound(cell, ToVec(player.data.location), behind.size());
    for (std::size_t i = 0; i < behind.size(); ++i) {
        spdlog::info("vehicles: {:08X} was left behind; brought along", behind[i]->GetFormID());
        MoveObjectTo(*behind[i], inside ? cell : nullptr, inside ? nullptr : cell->worldSpace, spots[i], {0, 0, player.data.angle.z});
    }
    return !behind.empty();
}

// --- Riders' damage ---------------------------------------------------------------------------------------

using DoDamageFn = bool (*)(RE::Actor*, float, RE::Actor*);
DoDamageFn originalDoDamage = nullptr;
// What DoDamage shields, written by Shield each frame: the vehicle (form id; 0 none), the companions riding in it and
// its armor. DoDamage runs wherever the engine deals damage; a frame-old value shields one hit more or less.
std::atomic<std::uint32_t> shieldedVehicle{0};
std::array<std::atomic<std::uint32_t>, kMaxRiders> shieldedRiders{};
std::atomic<float> shieldArmor{1.0F};

// Main thread: the vehicle's share of a rider's damage.
void DamageVehicle(std::uint32_t id, float damage, bool hit = false)
{
    auto* ref = RE::TESForm::GetFormByID<RE::TESObjectREFR>(id);
    if (!ref || ref->IsDeleted() || ref->IsDead(false) || Destroyed(*ref)) return;
    DamageUnresisted(*ref, damage, hit);
}

// The player, or a companion riding with them, while Shield publishes a vehicle.
bool RidesShielded(const RE::Actor* actor)
{
    return shieldedVehicle.load(std::memory_order_relaxed) && actor &&
           (actor == RE::PlayerCharacter::GetSingleton() ||
               std::ranges::any_of(shieldedRiders, [id = actor->GetFormID()](const auto& rider) { return rider.load(std::memory_order_relaxed) == id; }));
}

// Actor::DoDamage (GameIDs.h): a rider's damage is split with the vehicle (SplitRiderDamage).
bool DoDamage(RE::Actor* actor, float damage, RE::Actor* source)
{
    const auto vehicle = shieldedVehicle.load(std::memory_order_relaxed);
    if (vehicle && vehicle == sparedMech.load(std::memory_order_relaxed) && actor && actor == RE::PlayerCharacter::GetSingleton()) return false;
    if (damage > 0.0F && RidesShielded(actor)) {
        // shortcut: an explosion also damages the vehicle directly, so its blast counts twice on the vehicle; tell
        // explosion hits apart (DoHitMe's HitData) if wrecks come too soon under fire.
        const auto split = SplitRiderDamage(damage, shieldArmor.load(std::memory_order_relaxed), source != nullptr);
        // What reaches the riders of a vehicle with an armor model has no plate to be weighed against, so its hull takes none of it.
        if (split.vehicle > 0.0F)
            F4SE::GetTaskInterface()->AddTask([vehicle, share = split.vehicle] {
                const auto* config = ConfigOf(RE::TESForm::GetFormByID<RE::TESObjectREFR>(vehicle));
                if (config && !config->ballistics) DamageVehicle(vehicle, share, true);
            });
        damage = split.rider;
    } else if (damage > 0.0F && actor && actor != RE::PlayerCharacter::GetSingleton()) {
        // The vehicle takes the blast itself, so its crew's share is not put on it too (one more hit per rider).
        const std::lock_guard lock(ridersMutex);
        if (std::ranges::contains(shieldedCrew, actor->GetFormID())) damage = 0.0F;
    }
    return originalDoDamage(actor, damage, source);
}

using ModActorValueFn = void (*)(RE::Actor*, RE::ACTOR_VALUE_MODIFIER, const RE::ActorValueInfo*, float, RE::Actor*);
ModActorValueFn originalModActorValue = nullptr;

// Whether DoDamage keeps all of the actor's damage from them. A rider who gets a share of it (an open seat) is hurt in full here.
bool Unharmed(const RE::Actor* actor)
{
    if (RidesShielded(actor))
        return SplitRiderDamage(1.0F, shieldArmor.load(std::memory_order_relaxed), false).rider <= 0.0F ||
               (actor == RE::PlayerCharacter::GetSingleton() && shieldedVehicle.load(std::memory_order_relaxed) == sparedMech.load(std::memory_order_relaxed));
    const std::lock_guard lock(ridersMutex);
    return actor && std::ranges::contains(shieldedCrew, actor->GetFormID());
}

// Actor::ModActorValue (GameIDs.h): a hit cripples limbs by its own damage, whatever DoDamage left of the health's.
void ModActorValue(RE::Actor* actor, RE::ACTOR_VALUE_MODIFIER modifier, const RE::ActorValueInfo* value, float delta, RE::Actor* source)
{
    if (delta < 0.0F && modifier == RE::ACTOR_VALUE_MODIFIER::kDamage && value &&
        fusionframework::actorvalues::Type(*value) == RE::ActorValue::AVType::kCondition && Unharmed(actor)) return;
    originalModActorValue(actor, modifier, value, delta, source);
}

// Main thread, each frame: what DoDamage shields now. Nothing on foot, in a wreck (its riders get out and take the
// blast) or with the setting off.
void Shield(RE::PlayerCharacter& player)
{
    std::uint32_t vehicle = 0;
    std::array<std::uint32_t, kMaxRiders> riders{};
    float armor = 1.0F;
    if (originalDoDamage) {
        if (const auto seated = SeatedVehicle(player); seated && !Destroyed(*seated)) {
            vehicle = seated->GetFormID();
            armor = ConfigOf(seated.get())->armor;
            const auto aboard = drive ? CompanionsAboard(*drive) : std::vector<RE::NiPointer<RE::Actor>>{};
            for (std::size_t i = 0; i < std::min(aboard.size(), riders.size()); ++i) riders[i] = aboard[i]->GetFormID();
        }
    }
    shieldArmor.store(armor, std::memory_order_relaxed);
    for (std::size_t i = 0; i < riders.size(); ++i) shieldedRiders[i].store(riders[i], std::memory_order_relaxed);
    shieldedVehicle.store(vehicle, std::memory_order_relaxed);
}

// --- Sight through the hull -----------------------------------------------------------------------------

// The AI's line-of-sight picks (Actor::CalculateLOS for detection and aim, CombatUtilities::CalculateExactLOS for
// combat LOS, cover and attack spots) keep their closest hit through SpecificItemCollector, and a hit on anything but
// the target blocks. The chassis is L_ANIMSTATIC, which L_LOS collides with, and it encloses its riders, so no enemy
// would see them or attack. Those picks see through the chassis the player sits in, as through its windows.
// A shooter then holds its fire unless CombatUtilities::CalculateProjectileLOS, which keeps its closest hit through
// ProjectileLOSCollector, reaches the target: those picks see through it too. The shots still land on the hull.
constexpr std::uint32_t kNoBody = 0x7FFF'FFFF;
std::atomic<std::uint32_t> seeThroughBody{kNoBody};
// The hulls of crews other mods placed (SeeIntoCrews).
std::array<std::atomic<std::uint32_t>, 4> guestBodies{kNoBody, kNoBody, kNoBody, kNoBody};
void SeeIntoCrews();
bool SeenThrough(const RE::hknpCollisionResult& hit)
{
    const auto body = hit.hitBodyInfo.bodyId.m_value;
    return body == seeThroughBody.load(std::memory_order_relaxed) ||
        std::ranges::any_of(guestBodies, [body](const auto& guest) { return guest.load(std::memory_order_relaxed) == body; });
}
using AddHitFn = void (*)(RE::hknpClosestHitCollector*, const RE::hknpCollisionResult&);
AddHitFn originalAddHit = nullptr, originalProjectileAddHit = nullptr;

// On the AI's job threads.
void AddHit(RE::hknpClosestHitCollector* collector, const RE::hknpCollisionResult& hit)
{
    if (!SeenThrough(hit)) originalAddHit(collector, hit);
}

void ProjectileAddHit(RE::hknpClosestHitCollector* collector, const RE::hknpCollisionResult& hit)
{
    if (!SeenThrough(hit)) originalProjectileAddHit(collector, hit);
}

// Main thread, each frame.
void SeeThrough(RE::PlayerCharacter& player)
{
    const auto seated = SeatedVehicle(player);
    auto* collision = seated ? Chassis(seated->Get3D()) : nullptr;
    const auto* body = collision ? collision->GetBody() : nullptr;
    seeThroughBody.store(body ? body->m_id.m_value : kNoBody, std::memory_order_relaxed);
    SeeIntoCrews();
}

// --- Melee at the hull ----------------------------------------------------------------------------------

// A melee attacker swings when CombatUtilities::CalculateMeleeDistanceSquared puts its target within reach
// (CombatBehaviorContextMelee::CheckAttack / CheckAttackRange) and hits whoever GetFacingTarget finds within it, both
// measured to the target's own place; CheckAttack then wants CalculateMovementLOS clear from torso to torso, and
// CombatBehaviorCheckUnreachableTarget the same ray. A rider sits inside the hull, out of reach, and that ray ends in
// the hull, so no melee enemy would swing at one. For a rider the reach goes to the hull nearest the attacker
// (NearestOnHull), and a ray stopped by the rider's own vehicle reaches them. The hit lands on the rider, and DoDamage
// gives the vehicle its armor share.
struct Hull {
    // The player, then the companions.
    std::array<const RE::TESObjectREFR*, 1 + kMaxRiders> riders{};
    const RE::TESObjectREFR* vehicle = nullptr;
    Basis chassis;
    Vec3 origin;
    Box box;
};
std::mutex hullLock;
Hull hull;

// On the AI's job threads: the hull `target` rides in.
std::optional<Hull> HullOf(const RE::TESObjectREFR* target)
{
    std::scoped_lock lock(hullLock);
    if (!target || !hull.vehicle || std::ranges::find(hull.riders, target) == hull.riders.end()) return std::nullopt;
    return hull;
}

using MeleeDistanceFn = float (*)(RE::Actor*, const RE::NiPoint3&, RE::Actor*, const RE::NiPoint3&);
MeleeDistanceFn originalMeleeDistance = nullptr;

float MeleeDistance(RE::Actor* attacker, const RE::NiPoint3& at, RE::Actor* target, const RE::NiPoint3& targetAt)
{
    const auto h = HullOf(target);
    if (!h) return originalMeleeDistance(attacker, at, target, targetAt);
    // CheckAttack asks for anticipated places: the hull goes where the rider is expected.
    const Vec3 origin = h->origin + ToVec(targetAt) - ToVec(target->data.location);
    return originalMeleeDistance(attacker, at, target, ToNi(NearestOnHull(h->box, h->chassis, origin, ToVec(at))));
}

using MovementLosFn = bool (*)(RE::Actor*, const RE::TESObjectREFR*, const RE::NiPoint3&, const RE::NiPoint3&, RE::NiPoint3*,
    RE::TESObjectREFR**, float*);
MovementLosFn originalMovementLos = nullptr;

bool MovementLos(RE::Actor* actor, const RE::TESObjectREFR* target, const RE::NiPoint3& from, const RE::NiPoint3& to, RE::NiPoint3* hitAt,
    RE::TESObjectREFR** hitRef, float* fraction)
{
    RE::TESObjectREFR* hit = nullptr;
    auto** hitOut = hitRef ? hitRef : &hit;
    if (originalMovementLos(actor, target, from, to, hitAt, hitOut, fraction)) return true;
    const auto h = HullOf(target);
    return h && *hitOut == h->vehicle;
}

// Main thread, each frame.
void PublishHull(RE::PlayerCharacter& player)
{
    Hull next;
    const auto seated = SeatedVehicle(player);
    if (auto* root = seated && !Destroyed(*seated) ? seated->Get3D() : nullptr) {
        const auto aboard = drive ? CompanionsAboard(*drive) : std::vector<RE::NiPointer<RE::Actor>>{};
        next = {{&player}, seated.get(), FromNi(root->world.rotate), ToVec(root->world.translate), BoundsOf(*seated->GetObjectReference())};
        for (std::size_t i = 0; i < std::min(aboard.size(), next.riders.size() - 1); ++i) next.riders[i + 1] = aboard[i].get();
    }
    std::scoped_lock lock(hullLock);
    hull = next;
}

// --- Riders stay seated ---------------------------------------------------------------------------------

// A hit stands a sitting actor up (Actor::AttackedBy: StopInteractingQuick unless InCanUseForCombatFurniture, which also
// wants the actor's interacting state), a knockdown or paralysis ragdolls them out (DoKnockExplosion and KnockParalyze,
// after Actor::CanKnockDown), and a stagger runs its action on their graph (Actor::Stagger). The riders of a vehicle
// that is not a wreck (PublishHull) count as in combat furniture, cannot be knocked down and do not stagger; their
// damage still splits through DoDamage. Getting out, a wreck and a flood go through StopInteractingQuick themselves.
using InCombatFurnitureFn = bool (*)(const RE::Actor*);
InCombatFurnitureFn originalInCombatFurniture = nullptr;
bool InCombatFurniture(const RE::Actor* actor) { return HullOf(actor) || originalInCombatFurniture(actor); }

using CanKnockDownFn = bool (*)(RE::Actor*, bool);
CanKnockDownFn originalCanKnockDown = nullptr;
bool CanKnockDown(RE::Actor* actor, bool allowDead) { return !HullOf(actor) && originalCanKnockDown(actor, allowDead); }

bool Stagger(RE::Actor& actor, std::int32_t, RE::BGSAction*, const RE::HitData*) { return !HullOf(&actor); }

void IdleBark(Drive& d, float speedKmh, float delta)
{
    d.clock += delta;
    d.stoppedFor = speedKmh < 1.0F ? d.stoppedFor + delta : 0.0F;
    // shortcut: 20 s parked with the engine running reads as Starfield's NonMovingIdle trigger (its timer is unread).
    if (d.stoppedFor > 20.0F) {
        d.stoppedFor = 0;
        Bark(d, "non_moving_idle");
    }
}

struct DeathSink : RE::BSTEventSink<RE::TESDeathEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::TESDeathEvent& event, RE::BSTEventSource<RE::TESDeathEvent>*) override
    {
        if (!drive || drive->standing || !event.dead || !event.actorDying || event.actorKiller.get() != RE::PlayerCharacter::GetSingleton())
            return RE::BSEventNotifyControl::kContinue;
        Bark(*drive, drive->struck.contains(event.actorDying->GetFormID()) ? "kill_with_collision" : "kill_with_weapon");
        return RE::BSEventNotifyControl::kContinue;
    }
};

// --- Unarmed swings on a vehicle ------------------------------------------------------------------------

std::uint32_t UnarmedWeaponOf(RE::Actor& actor)
{
    using Fn = RE::BGSObjectInstanceT<RE::TESObjectWEAP>* (*)(RE::Actor*, RE::BGSObjectInstanceT<RE::TESObjectWEAP>*);
    static REL::Relocation<Fn> unarmed{ids::GetUnarmedWeapon};
    RE::BGSObjectInstanceT<RE::TESObjectWEAP> weapon{nullptr, nullptr};
    unarmed(&actor, &weapon);
    return weapon.object ? weapon.object->GetFormID() : 0;
}

// Main thread: the damage the engine works out for the attacker's unarmed swing, as Actor::ObjectHit does for an armed
// one (no weapon: InitializeHitData takes the attacker's unarmed one).
// shortcut: health damage only; an unarmed weapon's typed damage (a creature's poison) is left out, add
// HitData::ApplyTypedDamageToDestructibleRef if it should wear vehicles down too.
float UnarmedSwingDamage(RE::Actor& attacker)
{
    // AE inlines HitData's constructor: zeroed, equip index -1, then ClearData, as OG's.
    alignas(RE::HitData) std::array<std::byte, sizeof(RE::HitData)> storage{};
    auto* hit = reinterpret_cast<RE::HitData*>(storage.data());
    hit->equipIndex.index = 0xFFFF'FFFF;
    using InitializeFn = void (*)(RE::HitData*, RE::Actor*, RE::Actor*, const RE::BGSObjectInstanceT<RE::TESObjectWEAP>&, RE::BGSEquipIndex, bool);
    static REL::Relocation<void (*)(RE::HitData*)> clear{ids::HitDataClearData}, destroy{ids::HitDataDestructor};
    static REL::Relocation<InitializeFn> initialize{ids::InitializeHitData};
    clear(hit);
    const RE::BGSObjectInstanceT<RE::TESObjectWEAP> noWeapon{nullptr, nullptr};
    initialize(hit, &attacker, nullptr, noWeapon, RE::BGSEquipIndex{0}, true);
    const float damage = hit->healthDamage;
    destroy(hit);
    return damage;
}

// The player hit `target`, which may ride in a raider column (RaiderColumn.inl).
void HitColumn(std::uint32_t target);

// Actor::ObjectHit damages the object a melee swing lands on, but not with a fist or a creature's attack (the race's
// unarmed weapon, GetUnarmedWeapon in GameIDs.h); its TESHitEvent still names it. A vehicle takes those swings too, so
// a parked one is beaten up like any armed swing does.
struct HitSink : RE::BSTEventSink<RE::TESHitEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::TESHitEvent& event, RE::BSTEventSource<RE::TESHitEvent>*) override
    {
        const auto* vehicle = event.target.get();
        auto* attacker = event.cause ? event.cause->As<RE::Actor>() : nullptr;
        if (vehicle && attacker && attacker->IsPlayerRef()) HitColumn(vehicle->GetFormID());
        if (!healthOn || !attacker || !vehicle || !ConfigOf(vehicle)) return RE::BSEventNotifyControl::kContinue;
        // A hull hit has no actor HitData. The later destructible damage no longer names the shooter.
        if (healthbar::ConfirmHullHit(HostileHull(vehicle->GetFormID()), attacker->IsPlayerRef(), Destroyed(*vehicle),
                event.sourceFormID != 0, event.projectileFormID != 0)) {
            spdlog::debug("vehicles: player hit hull {:08X}", vehicle->GetFormID());
            healthbar::VehicleHit();
        }
        // ObjectHit's event carries no hit data and no projectile.
        if (event.sourceFormID && !event.usesHitData && !event.projectileFormID)
            F4SE::GetTaskInterface()->AddTask([attackerId = attacker->GetFormID(), vehicleId = vehicle->GetFormID(), weapon = event.sourceFormID] {
                auto* attacker = RE::TESForm::GetFormByID<RE::Actor>(attackerId);
                const auto* vehicle = RE::TESForm::GetFormByID<RE::TESObjectREFR>(vehicleId);
                if (!attacker || !vehicle || weapon != UnarmedWeaponOf(*attacker)) return;
                if (const float damage = UnarmedSwingDamage(*attacker); armor::LetsSwing(*vehicle, *attacker, damage)) DamageVehicle(vehicleId, damage, true);
            });
        return RE::BSEventNotifyControl::kContinue;
    }
};

// --- Restrictions ---------------------------------------------------------------------------------------

// Released by Reset: a load applies the saved layers by index, so one kept across it can be a loaded script's.
RE::BSTSmartPointer<RE::BSInputEnableLayer> restrictLayer;

// While driving: no VATS or favorites (an input-enable layer, as Papyrus InputEnableLayer does) and no
// workshop. Doors need Activate, which drives the exit while seated, so they are out of reach already. FO4's
// FavoritesManager opens the favorites menu on the D-pad quickkeys, the vehicle's weapon switch; the layer
// gates only that handler, so the driving input hook still reads the raw buttons.
void Restrict(bool on)
{
    auto* inputs = RE::BSInputEnableManager::GetSingleton();
    if (!inputs) return;
    if (!restrictLayer && !inputs->AllocateNewLayer(restrictLayer, "B21_Vehicles")) return;
    if (!restrictLayer) return;
    inputs->EnableUserEvent(restrictLayer->layerID, RE::UserEvents::USER_EVENT_FLAG::kVATS, !on, RE::UserEvents::SENDER_ID::kScript);
    inputs->EnableOtherEvent(restrictLayer->layerID, RE::OtherInputEvents::OTHER_EVENT_FLAG::kFavorites, !on, RE::UserEvents::SENDER_ID::kScript);
}

struct MenuSink : RE::BSTEventSink<RE::MenuOpenCloseEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent& event, RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override
    {
        if (!event.opening || std::string_view(event.menuName.c_str()) != "WorkshopMenu") return RE::BSEventNotifyControl::kContinue;
        // Menu events can arrive off the game thread; the drive state is the game thread's.
        F4SE::GetTaskInterface()->AddTask([] {
            if (!drive || drive->standing) return;
            if (auto* queue = RE::UIMessageQueue::GetSingleton()) queue->AddMessage("WorkshopMenu", RE::UI_MESSAGE_TYPE::kHide);
            Notify(i18n::Text("You cannot use the workshop while driving.").c_str());
        });
        return RE::BSEventNotifyControl::kContinue;
    }
};

// --- Survey ---------------------------------------------------------------------------------------------

// Starfield's scanner has no FO4 counterpart. Survey mode here is one pulse: for kSurveySeconds every living
// actor (hostiles in red) and every loose item or container within kSurveyRadius glows with FO4's Detect Life
// shaders (Fallout4.esm DetectLifeFXS / DetectLifeHostileFXS).
constexpr float kSurveySeconds = 6.0F, kSurveyRadius = 2100.0F;

bool Surveyable(const RE::TESObjectREFR& ref)
{
    const auto* base = ref.GetObjectReference();
    if (!base) return false;
    switch (base->GetFormType()) {
    case RE::ENUM_FORM_ID::kMISC:
    case RE::ENUM_FORM_ID::kWEAP:
    case RE::ENUM_FORM_ID::kARMO:
    case RE::ENUM_FORM_ID::kALCH:
    case RE::ENUM_FORM_ID::kAMMO:
    case RE::ENUM_FORM_ID::kBOOK:
    case RE::ENUM_FORM_ID::kKEYM:
    case RE::ENUM_FORM_ID::kNOTE:
    case RE::ENUM_FORM_ID::kCONT: return true;
    default: return false;
    }
}

void Survey(Drive& d, RE::PlayerCharacter& player)
{
    if (d.survey > 0) return;
    static auto* friendly = fusionframework::forms::LookupForm<RE::TESEffectShader>(0x22517C, "Fallout4.esm");
    static auto* hostile = fusionframework::forms::LookupForm<RE::TESEffectShader>(0x22517E, "Fallout4.esm");
    auto* tes = RE::TES::GetSingleton();
    if (!friendly || !hostile || !tes) {
        spdlog::warn("vehicles: survey needs Fallout4.esm's DetectLifeFXS / DetectLifeHostileFXS");
        return;
    }
    d.survey = kSurveySeconds;
    std::size_t marked = 0;
    tes->ForEachReferenceInRange(player.data.location, kSurveyRadius, [&](RE::TESObjectREFR* ref) {
        if (!ref || ref == &player || ref->IsDisabled() || !ref->Get3D() || Rides(d, ref->GetHandle()) || ref->GetHandle() == d.handle)
            return RE::BSContainer::ForEachResult::kContinue;
        RE::TESEffectShader* shader = nullptr;
        if (auto* actor = ref->As<RE::Actor>()) {
            if (!actor->IsDead(false)) shader = actor->GetHostileToActor(&player) ? hostile : friendly;
        } else if (Surveyable(*ref))
            shader = friendly;
        if (shader && ref->ApplyEffectShader(shader, kSurveySeconds)) ++marked;
        return RE::BSContainer::ForEachResult::kContinue;
    });
    spdlog::debug("vehicles: survey marked {} references", marked);
}

// FO4's compass is not one of the widgets the Vertibird HUD mode leaves up: list the mode among the compass's own. Taken
// out again after the drive, as a real vertibird ride's button hints sit where the compass would.
void AllowCompass(bool on)
{
    constexpr std::size_t kValidModes = 0xC8;  // HUDComponentBase::validHUDModes, OG and AE
    const auto menu = fusionui::fo4::menurefs::Get<RE::HUDMenu>();
    if (!menu) return;
    const auto vtable = RE::VTABLE::HUDCompass[0].address();
    for (auto& object : menu->hudObjects) {
        auto* const component = reinterpret_cast<std::uint8_t*>(object.get());
        if (!component || *reinterpret_cast<std::uintptr_t*>(component) != vtable) continue;
        auto& modes = reinterpret_cast<RE::HUDModes*>(component + kValidModes)->validHUDModes;
        const RE::BSFixedString name("VertibirdMode");
        const auto listed = std::ranges::find_if(modes, [&](const RE::HUDModeType& mode) { return mode.modeString == name; });
        if (on && listed == modes.end()) modes.emplace_back("VertibirdMode");
        else if (!on && listed != modes.end()) modes.erase(listed);
    }
}

// The walking HUD but for the compass hides behind the Vertibird HUD mode (the vanilla seated-vehicle mode) while the
// overlay shows.
void SetHud(Drive& d, bool on)
{
    if (on == d.hudMode) return;
    d.hudMode = on;
    AllowCompass(on);
    if (on) RE::SendHUDMessage::PushHUDMode(RE::HUDModeType("VertibirdMode"));
    else {
        RE::SendHUDMessage::PopHUDMode(RE::HUDModeType("VertibirdMode"));
        ui::Hide();
    }
}

std::optional<std::size_t> HurledGun(const Drive& d);

// The fixed camera holds the first-person view; at a gun it aims.
bool FixedView(const Drive& d) { return FirstPerson() && cameraMode == CameraMode::kFixedCam && !d.config->mech && !d.mine; }

void ShowHud(Drive& d, RE::TESObjectREFR& ref, float speedKmh, const B21RailState* rail = nullptr)
{
    SetHud(d, true);
    ui::View view;
    view.kind = classicHud ? HudKind::kDial : HudKindOf(*d.config);
    const bool taxi = IsTaxi(ref);
    view.controlsShown = taxi ? ui::View::ControlsShown::kHidden : controlsPanel;
    view.name = taxi ? i18n::Format("Vertibird taxi to {}", voyage->to.name) : garage::DisplayName(ref);
    constexpr float kDeg = 180.0F / std::numbers::pi_v<float>;
    if (const auto* root = ref.Get3D()) {
        const Basis airframe = Compose(FromNi(root->world.rotate), d.config->airframe);
        view.pitchDeg = plane::PitchOf(airframe) * kDeg;
        view.bankDeg = plane::BankOf(airframe) * kDeg;
    }
    view.headingDeg = std::fmod(ref.data.angle.z * kDeg + 360.0F, 360.0F);
    // A flying car's driving HUD gets it too, for the fade into its flight HUD.
    if (view.kind == HudKind::kFlight || (d.config->hover && d.config->hover->flight)) {
        const auto at = ToVec(ref.data.location);
        float height = std::max(0.0F, HeightAboveGround(ref, at));
        if (auto* cell = ref.GetParentCell(); d.routed && cell && height > 0) {
            if (const auto water = WaterSurface(*cell, at, 0, height)) height = at.z - *water;
        }
        view.altitude = height * kGameToHavok;
    }
    if (d.config->boat && d.config->boat->dive) {
        view.depth = d.dive ? std::max(0.0F, d.dive->under) * kGameToHavok : 0.0F;
        view.ratedDepth = d.config->boat->dive->ratedDepth;
    }
    view.speedKmh = speedKmh;
    view.imperial = settings::ImperialUnits();
    view.look = settings::HudLook();
    if (healthOn && !rail) view.health = HealthFraction(ObjectHealth(ref), d.config->health);
    if (healthNumbersOn && !rail) view.healthMax = d.config->health;
    if (rail) {
        if (rail->fuel >= 0) view.fuel = rail->fuel;
    } else if (const auto charge = d.config->fuel && !taxi ? fuel::Shown(ref) : std::nullopt) {
        view.fuel = static_cast<float>(*charge);
        const auto now = std::chrono::steady_clock::now();
        const bool runs = EngineRuns(d);
        // Stopped, the rate waits for the next start.
        if (d.fuelSeen && runs) d.fuelRate = fuel::EasedRate(d.fuelRate, *d.fuelSeen, *charge, std::chrono::duration<float>(now - d.fuelSeenAt).count());
        d.fuelSeen = charge, d.fuelSeenAt = now;
        if (runs && !d.pedalling && !GodMode()) view.fuelSeconds = fuel::SecondsLeft(*charge, d.fuelRate);
    }
    view.fuelName = fuel::MeterName(*d.config);
    view.fuelIcon = fuel::IconKey(d.config->fuelType);
    if (const auto cold = rail ? std::nullopt : fuel::Cold(ref, *d.config)) view.engineHeat = cold->heat, view.antifreeze = static_cast<float>(cold->antifreeze);
    view.pedalling = d.pedalling;
    view.godMode = GodMode();
    view.hasBoost = d.config->boost;
    if (healthOn) view.shield = ShieldShare(ref.GetFormID(), d.config->shield);
    view.boost = d.boostMeter.charge;
    view.boosting = d.boosting || d.verticalBoosting;
    // A vehicle with guns names its hook when the switch is on it; one with only a hook shows no weapon.
    view.hook = !d.mine && !d.assets->guns.empty() && HookUp(d);
    view.hasWeapon = d.mine || view.hook || (!d.assets->guns.empty() && GunUp(d));
    if (view.hook) {
        view.weapon = d.config->hook.beam ? i18n::Text("Beam") : i18n::Text("Hook");
    } else if (view.hasWeapon) {
        const auto& meter = d.mine ? d.mine->power : d.power[d.weaponIndex];
        const auto& gun = d.mine ? d.assets->doorGuns[d.mine->index] : d.assets->guns[d.weaponIndex];
        const std::size_t next = d.mine ? 0 : d.nextMuzzle;
        view.power = meter.Shown(next);
        view.weapon = gun.config.drop || gun.config.broadside ? std::string(GunName(gun)) : WeaponLabel(GunLabel(gun, d.warhead), gun.config.muzzles.size(), d.nextMuzzle);
        if (!d.mine && turretLockOn && d.turretLocked) view.weapon += " " + i18n::Text("(locked)");
        view.capacity = ammo::Capacity(gun.config);
        view.bombs = gun.config.drop;
        if (auto* rounds = RoundsOf(gun)) {
            view.reserve = ammo::Reserve(ref, *rounds);
            if (const char* name = rounds->GetFullName()) view.ammo = name;
        }
        view.reloading = gun.config.reloadSeconds <= 0 && meter.charge < 1.0F && meter.sinceShot >= PowerMeter::kRechargeDelay && view.reserve.value_or(1) > 0;
        if (view.reserve.value_or(1) > 0) view.reloadSeconds = meter.ReloadLeft(gun.config, next);
    }
    view.aiming = d.aiming;
    static const auto data = fusionframework::paths::GameRoot() / "Data";
    if (SightUp(d)) {
        const auto reticle = SightReticle(d.assets->guns[d.weaponIndex].config, d.warhead);
        view.sight = ui::View::Sight{reticle.empty() ? std::filesystem::path{} : data / std::filesystem::path(std::u8string(reticle.begin(), reticle.end())), d.sightZoom};
    }
    // The vehicle's guns' aim, or the rider's own pistol's.
    if (reticleOn && d.aimPoint && (view.hasWeapon || d.gunAim)) {
        view.aimPoint = std::array{d.aimPoint->x, d.aimPoint->y, d.aimPoint->z};
        if (d.reticleEdge && !d.mine) view.reticleEdge = std::array{d.reticleEdge->x, d.reticleEdge->y, d.reticleEdge->z};
        const auto* gun = view.hook || !view.hasWeapon ? nullptr : d.mine ? &d.assets->doorGuns[d.mine->index] : &d.assets->guns[d.weaponIndex];
        view.crosshair = reticleStyle.value_or(gun ? StyleOf(*gun) : reticle::Style::kRing);
        if (const auto& own = gun ? gun->config.crosshair : std::string{}; !reticleStyle && reticle::IsPicture(own))
            view.crosshairFile = data / std::filesystem::path(std::u8string(own.begin(), own.end()));
        else view.crosshairFile = stylePictures[static_cast<std::size_t>(view.crosshair)];
    }
    view.headlights = d.config->railLights ? RailLit(ref.GetFormID()) : Lit(ref);
    view.survey = d.survey;
    if (!d.mine) view.landHint = d.dockPrompt;
    view.gamepad = d.gamepad;
    view.maxRpm = d.config->physics.maxRpm;
    view.redlineRpm = d.config->physics.upshiftRpm;
    view.topSpeedKmh = TopSpeedKmh(*d.config);
    if (rail) {
        view.gear = 1;
        view.selector = rail->speed < 0 ? 'R' : rail->speed > 0 ? 'D' : 'P';
    } else if (d.built) {
        const auto& o = *d.built->objects;
        if (EngineRuns(d) || d.pedalling) view.rpm = std::max(o.instance.rpm, d.burnout.revs * d.config->physics.maxRpm);
        view.gear = o.instance.currentGear + 1;
        view.selector = Selector(o.instance.isReversing, o.status.positionY, speedKmh);
    }
    const auto layout = Layout(d);
    for (const auto& hint : d.mine ? GunHints(*d.config, d.gamepad, layout) : DriveHints(*d.config, d.gamepad, layout, FixedView(d), rideGunOn, d.hookSelected, turretLockOn))
        view.controls.emplace_back(Bindings(d).Hint(hint.key, d.gamepad), i18n::Text(hint.action));
    if (const auto key = EngineKey(d); !rail && !d.mine && !d.gamepad && key != codes::kUnbound)
        view.controls.emplace_back(bindings::Name(key), i18n::Text("Engine on / off"));
    // The weapon line is the laser's: the bomb's state goes with its key.
    if (const auto index = d.config->mech ? HurledGun(d) : std::nullopt) {
        const auto& bomb = d.assets->guns[*index];
        const auto* rounds = RoundsOf(bomb);
        const bool loaded = GodMode() || ammo::Loaded(d.power[*index].charge, ammo::Capacity(bomb.config)) > 0;
        const auto spares = rounds ? std::optional(ammo::Reserve(ref, *rounds)) : std::nullopt;
        const std::string state = loaded ? i18n::Text("ready") : spares && *spares <= 0 ? i18n::Text("none left") : i18n::Text("reloading");
        view.nuke = loaded ? ui::View::Nuke::kReady : spares && *spares <= 0 ? ui::View::Nuke::kOut : ui::View::Nuke::kReloading;
        view.nukeSpares = std::max(0, spares.value_or(0));
        const std::string hurl = i18n::Text("Throw a nuke");
        for (auto& [key, action] : view.controls)
            if (action == hurl) action += " (" + state + ")";
    }
    ui::Show(std::move(view));
}

// Out of the seat without the get-up animation: Actor::StopInteractingQuick(instance) gives the sit state back as
// normal, ends the furniture camera and the input it took, resets the animation graph and frees the seat. With no
// spot of ours the engine stands the player at the seat's nearest clear exit (its own timeout does the same).
void ForceOut(const Drive& d, RE::PlayerCharacter& player)
{
    if (!d.armoredDriver) player.StopInteractingQuick(true, !d.exitSpot, true);
    if (d.exitSpot) player.SetPosition(ToNi(*d.exitSpot), true);
}

void Standing(RE::PlayerCharacter& player, float delta)
{
    auto& d = *drive;
    const auto state = player.DoGetSitSleepState();
    d.standTime += delta;
    // Wrecked or gone meanwhile: its blast or unload must not catch the player halfway up.
    const auto ref = d.handle.get();
    const bool atOnce = d.standAtOnce || !ref || ref->IsDeleted() || Destroyed(*ref);
    const auto step = NextStandStep(PhaseOf(std::to_underlying(state)), d.standTime, atOnce);
    // Moving stands a seated player up (PlayerControls::HandleMovementInput reads auto-move as forward); the
    // sit-state request is the fallback.
    if (auto* controls = RE::PlayerControls::GetSingleton()) controls->data.autoMove = step == StandStep::kWalk || step == StandStep::kAskToStand;
    switch (step) {
    case StandStep::kWalk:
    case StandStep::kWait: break;
    case StandStep::kAskToStand: player.DoSetSitSleepState(RE::SIT_SLEEP_STATE::kWantToStand); break;
    case StandStep::kForce:
        if (d.standAtOnce) spdlog::warn("vehicles: still in {} after getting out at once (sit state {}); forced again", d.config->editorId, std::to_underlying(state));
        else if (atOnce) spdlog::info("vehicles: {} wrecked or gone during the stand-up (sit state {}); out at once", d.config->editorId, std::to_underlying(state));
        else spdlog::warn("vehicles: the stand-up out of {} had not finished after {:.1f} s (sit state {}); forced out", d.config->editorId, d.standTime,
            std::to_underlying(state));
        ForceOut(d, player);
        [[fallthrough]];
    case StandStep::kLeft:
        End();
        if (!BailingOut()) BringTeam(player);
        break;
    }
}

// The steering node follows the steered wheels and the driver's skeleton follows the chassis: tilted with it,
// leaning against the acceleration, hands on the steering.
void PoseRider(Drive& d, RE::Actor& driver, const Basis& chassis, float delta, std::size_t slot = 0)
{
    const auto& rider = d.config->rider;
    // A creature's rider holds its necks (WalkMech's reins), with no steering of their own.
    const Walking* creature = d.walking && d.config->mech->creature ? &*d.walking : nullptr;
    if (!rider.posed || (!d.built && !d.helm && !creature)) {
        if (!d.mine) pose::Clear(slot);
        return;
    }
    Built atHelm;
    if (!d.built && d.helm) std::tie(atHelm.steering, atHelm.steeringRest, atHelm.steeringCentre) = std::tie(d.helm->steering, d.helm->steeringRest, d.helm->steeringCentre);
    auto& b = d.built ? *d.built : atHelm;

    Basis turn;
    float lock = 0;
    if (rider.steeringPitchDeg > 0) {
        const auto keys = Steered(d);
        d.stickRight = EasedSteer(d.stickRight, keys.positionX, delta, kStickSeconds);
        d.stickForward = EasedSteer(d.stickForward, -keys.positionY, delta, kStickSeconds);
        turn = StickTurn(rider, d.stickRight, d.stickForward);
    } else {
        const float steer = b.objects ? SteeringShown(d.config->wheels, b.objects->steeringAngles, d.config->physics.maxSteeringAngleDeg) : d.steer;
        lock = steer * rider.steeringTurnDeg * kDegToRad;
        turn = AxisRotation(Unit(rider.steeringAxis), lock);
    }
    if (b.steering) {
        RE::NiTransform local = b.steeringRest;
        local.rotate = ToNi(Compose(turn, FromNi(b.steeringRest.rotate)));
        b.steering->local = local;
        UpdateNode(b.steering.get());
    }
    if (b.crank) {
        const auto& wheels = d.config->wheels;
        if (const auto rear = std::ranges::find_if(wheels, [](const Wheel& w) { return w.axle == 1; }); rear != wheels.end()) {
            const auto& info = b.objects->wheelsInfo[static_cast<std::size_t>(rear - wheels.begin())];
            // A pedalled boat's wheels touch nothing: its way ahead (m/s) is a wheel's spin of 1 m radius.
            const auto& way = MotionOf(b.np, BodyOf(b))->linearVelocity;
            const float spin = d.config->boat ? Dot({way.x, way.y, way.z}, chassis.c1) : info.spinVelocity;
            // The rider's own pedal, not the one LimitedPedal lets off at the top speed (negative is ahead). A gas
            // bicycle's engine drives it with the rider's feet still.
            const float pedal = d.config->pedalFallback && !d.pedalling ? 0.0F : Analog(d.keys).positionY;
            d.crankAngle = CrankTurn(d.crankAngle, spin, d.config->boat ? 1.0F : rear->radius, rider.pedals->metresPerTurn, pedal < -0.05F ? 1 : pedal > 0.05F ? -1 : 0, delta);
        }
        // The pedals turn back as much under the crank (in its rest frame), so they stay level.
        const Basis rest = FromNi(b.crankRest.rotate);
        const Basis restInverse{rest.ApplyInverse({1, 0, 0}), rest.ApplyInverse({0, 1, 0}), rest.ApplyInverse({0, 0, 1})};
        b.crank->local.rotate = ToNi(Compose(RotateX(d.crankAngle), rest));
        for (std::size_t side = 0; side < 2; ++side)
            b.pedals[side]->local.rotate = ToNi(Compose(restInverse, Compose(RotateX(-d.crankAngle), Compose(rest, FromNi(b.pedalRests[side].rotate)))));
        UpdateNode(b.crank.get());
    }
    OarAngles oars[2];
    if (b.oars[0]) {
        const auto controls = boat::ControlsOf(Steered(d));
        const auto efforts = OarEfforts(d.powered ? controls.throttle : 0.0F, controls.rudder);
        const float lastPhase = d.rowing.phase;
        d.rowing = StepRowing(d.rowing, efforts, rider.oars->strokesPerMin, delta);
        static REL::Relocation<void**> system{RE::ID::TESWaterSystem::Singleton};
        static REL::Relocation<void (*)(void*, const RE::NiPoint3&, float)> ripple{ids::WaterAddRipple};
        for (std::size_t side = 0; side < 2; ++side) {
            oars[side] = OarAt(d.rowing, efforts[side], *rider.oars);
            b.oars[side]->local.rotate = ToNi(OarTurn(oars[side], side));
            UpdateNode(b.oars[side].get());
            // A small ripple where the blade goes in (a bullet's is 0.01).
            if (d.waterZ && *system && BladeEnters(lastPhase, d.rowing.phase, efforts[side])) {
                const auto& world = b.oars[side]->world;
                const Vec3 blade = ToVec(world.translate) + FromNi(world.rotate).Apply(OarOutboard(side) * (kOarBladeMiddle * world.scale));
                ripple(*system, RE::NiPoint3{blade.x, blade.y, *d.waterZ}, kOarRippleSize);
                PlayOnce(d, "stroke", b.oars[side].get());
            }
        }
    }
    PaddleStroke paddle;
    if (b.paddle) {
        const auto controls = boat::ControlsOf(Steered(d));
        const auto efforts = OarEfforts(d.powered ? controls.throttle : 0.0F, controls.rudder);
        const auto last = PaddleAt(d.rowing, efforts, *rider.paddle);
        d.rowing = StepRowing(d.rowing, efforts, rider.paddle->strokesPerMin, delta);
        paddle = PaddleAt(d.rowing, efforts, *rider.paddle);
        b.paddle->local.translate = ToNi(paddle.middle);
        b.paddle->local.rotate = ToNi(paddle.turn);
        UpdateNode(b.paddle.get());
        static REL::Relocation<void**> system{RE::ID::TESWaterSystem::Singleton};
        static REL::Relocation<void (*)(void*, const RE::NiPoint3&, float)> ripple{ids::WaterAddRipple};
        for (std::size_t side = 0; side < 2 && d.waterZ && *system; ++side) {
            if (last.wet[side] >= 0.5F || paddle.wet[side] < 0.5F) continue;
            const auto& world = b.paddle->world;
            const Vec3 blade = ToVec(world.translate) + FromNi(world.rotate).Apply(kRight * ((side == 0 ? -1.0F : 1.0F) * rider.paddle->blade * world.scale));
            ripple(*system, RE::NiPoint3{blade.x, blade.y, *d.waterZ}, kOarRippleSize);
            PlayOnce(d, "stroke", b.paddle.get());
        }
    }
    // PoseAtGun's: only the steering is this one's.
    if (d.mine && slot == 0) return;
    // First person draws arms only: with nothing to hold they keep their animation, out of view.
    const bool first = slot == 0 && FirstPerson();
    if (first && !b.steering && !creature) return pose::Clear(slot);

    if (first) {
        MatchArmsFov(d);
        // First person has no body to sway; back in third it starts from still.
        d.sway = {};
    } else {
        d.sway = StepSway(d.sway, d.felt, rider.leanDegPerG, rider.looseness * looseness, delta);
    }

    // The engine stands the player at the seat with the chassis' heading plus the marker's own (third person) or
    // the look's (first person, where the arms also pitch with it); the body sits the marker's way on the chassis.
    // In a turning cab the seat, steering and pedals turn with it (its offsets below are the cab's at rest).
    // First person the arms are drawn in the view's frame, which FirstUpdate turns by headTurn (last frame's here).
    const Basis level = Stood(RiderHeading(d, chassis) + (d.copilot ? d.seatHeading : d.headingOffset) + (first ? 0.0F : d.cabYaw), first ? driver.data.angle.x : 0.0F);
    const Basis stood = first && cameraMode != CameraMode::kFreeCam ? Compose(d.headTurn, level) : level;
    const Basis cab = Compose(chassis, RotateZ(-d.cabYaw));
    const Basis seated = Compose(cab, RotateZ(-d.seatHeading));
    // First person, the player as Place stands them (cab axes, as the offsets taken from it).
    const Vec3 seat = first ? d.seat + d.config->firstPersonEye + d.head.shift + DriverCamera(d).offset + cab.ApplyInverse(d.eyeMove) : d.seat;
    // A creature's root-frame point, from the seat its back carries, in the axes `cab` turns (its body leans only part of the back's turn).
    const Basis unlean = Transposed(Carriage(d));
    const auto onBack = [&](Vec3 at) { return cab.Apply(unlean.Apply(at - d.saddle.Apply(seat))); };
    pose::Pose asked;
    asked.tilt = Compose(seated, Transposed(stood));
    asked.forward = seated.c1;
    asked.right = seated.c0;
    asked.leanRoll = d.sway.lean.roll - kCounterLean * kStandLean * Eased(d.footShare);
    asked.leanPitch = d.sway.lean.pitch + (b.oars[0] ? RowingLean(d.rowing, *rider.oars) : 0.0F) + paddle.lean;
    asked.twist = paddle.twist;
    asked.bounce = d.sway.bounce;
    // Rider stunts (third person: first person draws the arms only, which the stand would lift off the bars).
    if (!first && rider.airStand > 0) {
        const float stand = Eased(d.airStand);
        asked.leanPitch += stand * kAirStandPitch + std::max(0.0F, -d.landDip) * kLandPitch;
        asked.bounce += stand * rider.airStand + d.landDip;
        asked.twist -= Eased(d.walkShare) * kLookBack;
    }
    // A creature's rider leans into its pace, a jockey's crouch at its fastest.
    constexpr float kPaceLeanDeg = 16.0F;
    if (creature) asked.leanPitch += kPaceLeanDeg * kDegToRad * std::clamp(creature->speedKmh / d.config->physics.topSpeedKmh, 0.0F, 1.0F);
    if (rider.roof) asked.headroom = *rider.roof - seat.z;
    if (b.steering) {
        asked.grip = true;
        // Holding the upright grip angle bends a counterleaning dirt rider's wrists by over 40 degrees.
        asked.steady = !b.lean || rider.cornerLegDeg <= 0.0F;
        asked.gripRadius = rider.gripRadius;
        asked.armReach = rider.armReach;
        for (std::size_t side = 0; side < 2; ++side) {
            const Vec3 hand = b.steeringCentre + turn.Apply(rider.hands[side]);
            asked.hands[side] = cab.Apply(hand - seat);
            asked.grips[side] = cab.Apply(turn.Apply(GripAxis(rider.grips[side], Unit(rider.steeringAxis), rider.hands[side])));
            // A steering wheel's rim is held on its outer-rear face, the hand dropped across it; a handlebar as the arm comes.
            if (rider.grips[side].Length() < 1e-3F) {
                const RimHand rim = RimHold(Unit(rider.steeringAxis), rider.hands[side], lock);
                asked.palms[side] = cab.Apply(rim.palm);
                asked.lines[side] = cab.Apply(rim.line);
                asked.rimHeld[side] = rim.held;
            }
        }
    } else if (creature) {
        asked.grip = true;
        asked.steady = true;
        asked.gripRadius = rider.gripRadius;
        asked.armReach = rider.armReach;
        for (std::size_t side = 0; side < 2; ++side) {
            asked.hands[side] = onBack(creature->reins[side]);
            asked.grips[side] = cab.Apply(unlean.Apply(creature->reinGrips[side]));
        }
    } else if (b.oars[0]) {
        asked.grip = true;
        asked.gripRadius = rider.oars->gripRadius;
        Vec3 handles[2];
        for (std::size_t side = 0; side < 2; ++side) handles[side] = b.oarlocks[side] + OarHandle(oars[side], side, rider.oars->handle);
        // Each hand takes the handle on its own side of the rower, who faces the stern: the left hand starboard's.
        const std::size_t rightHand = Dot(cab.Apply(handles[0] - handles[1]), seated.c0) > 0 ? 0 : 1;
        for (std::size_t hand = 0; hand < 2; ++hand) {
            const std::size_t side = hand == 1 ? rightHand : 1 - rightHand;
            asked.hands[hand] = cab.Apply(handles[side] - seat);
            // Overhand: the index finger toward the handle's end (inboard), the little finger toward the oarlock.
            asked.grips[hand] = cab.Apply(OarTurn(oars[side], side).Apply(OarOutboard(side)));
        }
    } else if (b.paddle) {
        asked.grip = true;
        asked.gripRadius = rider.paddle->gripRadius;
        for (std::size_t hand = 0; hand < 2; ++hand) {
            // The left hand on the port half; overhand, the little finger toward its blade.
            const float out = hand == 0 ? -1.0F : 1.0F;
            asked.hands[hand] = cab.Apply(PaddlePoint(paddle, out * rider.paddle->hands) - seat);
            asked.grips[hand] = cab.Apply(paddle.turn.Apply(kRight * out));
        }
    }
    if (first) {
        asked.firstPerson = true;
        asked.chest = (creature ? onBack((creature->reins[0] + creature->reins[1]) * 0.5F) : cab.Apply(b.steeringCentre + (rider.hands[0] + rider.hands[1]) * 0.5F - seat)) -
            seated.c2 * kChestDrop;
    } else if (b.crank) {
        const auto pedal = [&](std::size_t side) { return cab.Apply(b.crankCentre + RotateX(d.crankAngle).Apply(b.pedalOffsets[side]) - seat); };
        pose::CrankFeet(asked, seated, pedal(0), pedal(1));
    } else if (rider.feet) {
        asked.pedal = true;
        if (creature) {
            asked.straddle = true;
            asked.groundUp = seated.c2;
            asked.footFlat = asked.rightFootFlat = 1.0F;
        }
        const float walk = Eased(d.walkShare);
        for (std::size_t side = 0; side < 2; ++side) {
            const Vec3 peg = (*rider.feet)[side];
            const float corner = Eased(d.cornerLeg[side]);
            const float down = std::max(side == 0 ? std::max(corner, Eased(d.footShare)) : corner, walk);
            if (down <= 0) {
                asked.feet[side] = (creature ? onBack(d.saddle.Apply(peg)) : cab.Apply(peg - seat)) + seated.Apply(kAnkleOverPedal);
                continue;
            }
            const Planted planted = PlantFoot(peg, d.bodyLean, down, side, corner);
            asked.feet[side] = cab.Apply(planted.ankle + WalkStep(d.walkPhase, side) * walk - seat);
            asked.groundUp = cab.Apply(planted.up);
            (side == 0 ? asked.footFlat : asked.rightFootFlat) = down;
        }
        const float reach = Eased(std::max(d.cornerLeg[0], d.cornerLeg[1]));
        asked.leanRoll = std::lerp(asked.leanRoll, -0.65F * d.bodyLean, reach);
        asked.leanPitch += reach * (23.0F * kDegToRad);
    } else pose::SeatFeet(asked, cab, seated, seat, rider.footrest, rider.floor);
    if (d.gunAim) asked.aim = *d.gunAim - cab.Apply(seat);
    pose::Set(driver, asked, slot);
}

// The stand-up out of the vehicle (Standing finishes it): the physics parked, the effects, HUD, view and the
// player's own controls given back. `beside`: a spot to put the player on first. `atOnce`: out without the get-up
// animation (flooded, wrecked, and every exit but a two-wheeler's: Animated), which anything could break off and leave
// the player stuck halfway up.
void GetOut(Drive& d, RE::PlayerCharacter& player, RE::TESObjectREFR& ref, std::optional<Vec3> beside, bool atOnce = false)
{
    DropGun(d);
    SetHud(d, false);
    Seal(false);
    LeaveHelm(d);
    StopEffects(d);
    ShowBrakeLamps(d, ref, false);
    Restrict(false);
    UnloadCompanions(d, &ref, beside && HasCellAt(player, *beside) ? beside : std::nullopt);
    SetAiming(d, false);
    SetSlowMotion(d, false);
    d.fireDown = false;
    d.gunAim.reset();
    ridegun::Release(player);
    Unbuild(d);
    RestoreGroup(d, &ref);
    RestoreView(d);
    d.standing = true;
    d.standAtOnce = atOnce;
    d.exitDown = false;
    if (beside && HasCellAt(player, *beside)) {
        d.exitSpot = beside;
        player.SetPosition(ToNi(*beside), true);
    }
    spdlog::info("vehicles: exiting {}{}", d.config->editorId, atOnce ? " at once" : "");
    if (atOnce) ForceOut(d, player);
}

// A submarine's nearest water deep enough under all of it and clear of everything else (boat::ChooseDeepWater), round `from`
// and from `heading`. `self`: the one that is to move there. Thousands of picks where there is none: not for every frame.
std::optional<Spot> DeepWater(RE::TESObjectCELL& cell, const Config& config, const Box& box, Vec3 from, float heading, const RE::TESObjectREFR* self)
{
    const Boat& b = *config.boat;
    // Looked for at the level of the water it lies in: it may be dived, or aground high over its floating line.
    const Vec3 level{from.x, from.y, WaterSurface(cell, from, WaterAbove(&config, box), kUnstuckDepth).value_or(from.z)};
    const auto water = [&](Vec3 at) { return WaterSurface(cell, at, kUnstuckDepth, kUnstuckDepth); };
    const auto bottom = [&](Vec3 at, float surface) -> std::optional<float> {
        const float top = surface + box.max.z - b.draft, depth = top - surface + boat::kSubmarineReach;
        const auto hit = gunfire::Pick(&cell, {at.x, at.y, top}, {at.x, at.y, top - depth}, false);
        return hit ? std::optional(top - depth * *hit) : std::nullopt;
    };
    // Two submarines afloat pass over BoxClear's lines along the keel and the tower's top: the hull's thickest too.
    Box hull = box;
    hull.max.z = 0.55F * b.draft;
    const auto clear = [&](Vec3 keel, float turn) {
        const UnstuckPlace place{keel, RotateZ(-(heading + turn))};
        return BoxClear(cell, box, place, self) && BoxClear(cell, hull, place, self);
    };
    const auto found = boat::ChooseDeepWater(box, b, level, heading, water, bottom, clear);
    return found ? std::optional(Spot{found->keel, heading + found->turn}) : std::nullopt;
}

// Tells the player a submarine is in water too shallow for it, and where deep enough water is.
void TellShallow(RE::TESObjectREFR& ref, const Config& config, bool driven)
{
    auto* cell = ref.GetParentCell();
    const auto* base = ref.GetObjectReference();
    if (!cell || !base) return;
    const Vec3 origin = ToVec(ref.data.location);
    const auto spot = DeepWater(*cell, config, BoundsOf(*base), origin, ref.data.angle.z, &ref);
    spdlog::info("vehicles: {} aground at {:.0f} {:.0f} {:.0f}, {}", config.editorId, origin.x, origin.y, origin.z,
        spot ? std::format("deep water at {:.0f} {:.0f}", spot->at.x, spot->at.y) : std::string("no deep water in reach"));
    Notify(repair::ShallowNotice(garage::DisplayName(ref), spot ? std::optional(std::array{spot->at.x - origin.x, spot->at.y - origin.y}) : std::nullopt, driven, settings::ImperialUnits()).c_str());
}

// A boat's unstuck: level on the nearest open water (boat::ChooseOpenWater) round the surface under it, picked down
// to kUnstuckDepth (a boat on a beach above the lake). A submarine's is DeepWater.
std::optional<UnstuckPlace> FindOpenWater(RE::TESObjectREFR& ref, const Boat& b, Vec3 origin, float heading)
{
    auto* cell = ref.GetParentCell();
    const auto* base = ref.GetObjectReference();
    if (!cell || !base) return std::nullopt;
    const Box box = BoundsOf(*base);
    if (b.dive) {
        const auto spot = DeepWater(*cell, *ConfigOf(&ref), box, origin, heading, &ref);
        return spot ? std::optional(UnstuckPlace{spot->at, RotateZ(-spot->heading)}) : std::nullopt;
    }
    const auto water = WaterSurface(*cell, origin, WaterAbove(ConfigOf(&ref), box), kUnstuckDepth);
    if (!water) return std::nullopt;
    const Basis yaw = RotateZ(-heading);
    const auto ground = [&](float x, float y, float top) -> std::optional<float> {
        const Vec3 at = origin + yaw.Apply({x, y, 0});
        const auto hit = gunfire::Pick(cell, at + kUp * top, at - kUp * kUnstuckDepth, false);
        return hit ? std::optional(top - (top + kUnstuckDepth) * *hit) : std::nullopt;
    };
    const auto spot = boat::ChooseOpenWater(box, b, ground, *water - origin.z);
    return spot ? std::optional(UnstuckPlace{origin + yaw.Apply(*spot), yaw}) : std::nullopt;
}

// The trail pose (ChooseTrail) the unstuck key goes back to, in the world: on its wheels upright on the ground there
// (PlaceOn), else (riding, afloat, flying) level at its origin; its box clear (BoxClear). A truck's pose is kept off
// where its trailer is now, which the ground picks would take for ground.
std::optional<TrailPick> FindTrail(Drive& d, RE::TESObjectREFR& ref, Vec3 origin)
{
    auto* cell = ref.GetParentCell();
    const auto* base = ref.GetObjectReference();
    if (!cell || !base) return std::nullopt;
    const Box box = BoundsOf(*base);
    std::optional<std::pair<Vec3, float>> trailer;
    if (auto towed = d.trailerHandle.get(); d.trailer && towed && towed->GetObjectReference())
        trailer.emplace(ToVec(towed->data.location), FootprintReach(BoundsOf(*towed->GetObjectReference())));
    return ChooseTrail(d.trail, box, origin, [&](const TrailPose& pose) -> std::optional<UnstuckPlace> {
        if (trailer && (pose.origin - trailer->first).Length() < FootprintReach(box) + trailer->second + kUnstuckGap) return std::nullopt;
        const Basis yaw = RotateZ(-pose.heading);
        auto place = pose.grounded ? PlaceOn(box, GroundUnder(cell, pose.origin, yaw), {}) : std::optional(UnstuckPlace{});
        if (!place) return std::nullopt;
        place = UnstuckPlace{pose.origin + yaw.Apply(place->origin), Compose(yaw, place->axes)};
        return BoxClear(*cell, box, *place) ? place : std::nullopt;
    });
}

// Re-cell only after rebuilding the chassis in Driving or Tow. Re-celling it while keyframed can leave the drawn
// vehicle behind its body when the destination is across a cell boundary.
void MoveUnbuilt(RE::TESObjectREFR& ref, const Pose& pose)
{
    ref.SetLocationOnReference(ToNi(pose.origin));
    ref.SetAngleOnReference(ToNi(RefAngles(pose.rotation)));
    ref.Update3DPosition(true);
}

// The unstuck key: the chassis stopped dead and moved off where it is stuck, the riders still seated: back along its
// trail (FindTrail), else onto the nearest clear spot round it (FindUnstuck; a boat onto open water, FindOpenWater).
// Dropped kUnstuckDrop onto its wheels, unless it goes back to a pose it rode, floated or flew in. A plane too, once it
// is down and slow; its gear comes down there (plane::GearDown).
// The chassis is parked, its reference and 3D moved there (Update3DPosition, as ResetFlooded does) and the vehicle
// built again on the next frame: SetBodyPose on the driven chassis is put straight back where it was stuck.
void Unstuck(Drive& d, RE::TESObjectREFR& ref)
{
    if (d.unstuckCooldown > 0.0F) return Notify(i18n::Text("Wait a moment to reset the vehicle again.").c_str());
    const auto& b = *d.built;
    const auto& body = BodyOf(b);
    const auto frame = FrameOf(body);
    if (Length(MotionOf(b.np, body)->linearVelocity) * 3.6F > kUnstuckMaxKmh) return Notify(i18n::Text("Slow down to reset the vehicle.").c_str());
    const Vec3 origin = b.refOrigin + (frame.translation - b.bodyOrigin) * kHavokToGame;
    const float heading = UprightHeading(frame.rotation);
    std::optional<UnstuckPlace> place;
    bool drop = true;
    if (const auto back = FindTrail(d, ref, origin)) {
        place = back->place;
        drop = d.trail.poses[back->index].grounded;
        spdlog::info("vehicles: {} goes back {} poses along its trail", d.config->editorId, d.trail.poses.size() - back->index);
        // The pose and the ones after it led here; it is recorded again as the vehicle drives off.
        d.trail.poses.resize(back->index);
    } else {
        place = d.config->boat ? FindOpenWater(ref, *d.config->boat, origin, heading) : FindUnstuck(ref, origin, heading);
    }
    if (!place && d.config->boat && d.config->boat->dive)
        return Notify(repair::ShallowNotice(garage::DisplayName(ref), std::nullopt, true, settings::ImperialUnits()).c_str());
    if (!place) return Notify(d.config->boat ? i18n::Text("No open water nearby to move the boat to.").c_str() : i18n::Text("No clear ground nearby to set the vehicle on.").c_str());
    const Pose truck{place->axes, place->origin + kUp * (drop ? kUnstuckDrop : 0.0F)};
    Unbuild(d);
    MoveUnbuilt(ref, truck);
    // A trailer comes too, straight behind; driving hitches it again (Tow).
    // shortcut: the trailer's own spot is not checked clear; check it as BoxClear does if one ends up inside a wall.
    if (auto* trailer = d.config->trailer ? TrailerOf(ref) : nullptr) MoveUnbuilt(*trailer, HitchedPose(truck, *d.config->trailer, 0.0F));
    d.unstuckCooldown = kUnstuckCooldownSeconds;
    spdlog::info("vehicles: {} unstuck from {:.0f} {:.0f} {:.0f} to {:.0f} {:.0f} {:.0f}", d.config->editorId, origin.x, origin.y, origin.z,
        place->origin.x, place->origin.y, place->origin.z);
}

// A mech's: onto the nearest clear, dry ground round it (FindUnstuck), standing upright.
void UnstuckMech(Drive& d, RE::TESObjectREFR& ref)
{
    if (d.unstuckCooldown > 0.0F) return Notify(i18n::Text("Wait a moment to reset the vehicle again.").c_str());
    auto* root = ref.Get3D();
    if (!root) return;
    const Vec3 origin = ToVec(ref.data.location);
    const float heading = ref.data.angle.z;
    const auto place = FindUnstuck(ref, origin, heading);
    if (!place) return Notify(i18n::Text("No clear ground nearby to set the vehicle on.").c_str());
    auto& w = *d.walking;
    w.walker.lift = {};
    w.jet = {};
    w.walker.jump = {};
    PlaceAirship(w.grid, ref, *root, place->origin, heading);
    // The driver goes with it this frame (Driving's Place).
    d.placed = false;
    d.unstuckCooldown = kUnstuckCooldownSeconds;
    spdlog::info("vehicles: {} unstuck from {:.0f} {:.0f} {:.0f} to {:.0f} {:.0f} {:.0f}", d.config->editorId, origin.x, origin.y, origin.z,
        place->origin.x, place->origin.y, place->origin.z);
}

// The vehicle the water last put the player out of: the unstuck key, held on foot, resets it (StepFloodedKey), as the
// riders are set down on land that can be far from it.
struct {
    std::uint32_t vehicle = 0;
    HoldKey key;
} floodedOut;

// Flooded: the engine dies and everyone gets out, onto the nearest dry land (ChooseDryLand), else where an exit
// finds room (ExitSpot: beside, round the footprint, the roof, the navmesh), else above the roof: never left in a
// sunk vehicle. The vehicle then offers only a reset (Activate).
void FloodedOut(Drive& d, RE::PlayerCharacter& player, RE::TESObjectREFR& ref, const Basis& chassis, Vec3 origin, const Box& box, float water)
{
    constexpr Box kRider{{-30, -30, 0}, {30, 30, 180}};
    const float heading = Heading(chassis.c1);
    auto spot = DryLand(*ref.GetParentCell(), kRider, origin, heading, water);
    if (!spot) {
        const auto place = ExitSpot(ref, chassis, origin, d);
        spot = place.way == ExitWay::kNone ? origin + chassis.Apply({0, 0, box.max.z + 10.0F}) : place.spot;
    }
    spdlog::info("vehicles: {} flooded ({:.0f} deep), out at {:.0f} {:.0f} {:.0f}", d.config->editorId, water - origin.z, spot->x, spot->y, spot->z);
    Notify(i18n::Format("{} is flooded.", Called(ref, i18n::Text("The vehicle"))).c_str());
    floodedOut = {.vehicle = ref.GetFormID()};
    GetOut(d, player, ref, spot, true);
}

// The wake (WakeStrokeOf) of a hull the surface crosses, `box` its bounds: a boat's from its hull, the rest from their bounds
// (a rowboat's bounds reach out to its oar blades). A size-0 AddRipple draws nothing but keeps the simulation
// running, which stops 10 s after the last ripple.
void DisplaceWater(std::vector<Vec3>& last, const Box& box, const Basis& chassis, Vec3 origin, float water, float speedKmh)
{
    constexpr float kWakeMinKmh = 3.0F;
    const auto* player = RE::PlayerCharacter::GetSingleton();
    static REL::Relocation<void**> system{RE::ID::TESWaterSystem::Singleton};
    if (speedKmh < kWakeMinKmh || !*system || !player) return last.clear();
    static REL::Relocation<void (*)(void*, const RE::NiPoint3&, float)> ripple{ids::WaterAddRipple};
    ripple(*system, RE::NiPoint3{origin.x, origin.y, water}, 0.0F);
    const auto points = WakePoints(box);
    const bool fresh = last.size() != points.size();
    last.resize(points.size());
    static REL::Relocation<RE::BSTArray<RE::NiPoint2>*> strokes{ids::WaterDisplaceOffsets}, lastStrokes{ids::WaterLastDisplaceOffsets};
    const Vec3 at = ToVec(player->data.location);
    for (std::size_t i = 0; i < points.size(); ++i) {
        const Vec3 now = origin + chassis.Apply(points[i]);
        if (const auto stroke = fresh ? std::nullopt : WakeStrokeOf(last[i], now, at)) {
            // Render reads the two arrays index for index.
            strokes->push_back({stroke->x, stroke->y});
            lastStrokes->push_back({stroke->lastX, stroke->lastY});
        }
        last[i] = now;
    }
}

// The water round a driven vehicle (WaterSurface): a splash as its bottom goes under at speed, a wake along the
// waterline while it moves through, and out of it once flooded (FloodedOut, which this returns true after). Water that
// deep over an aircraft in flight (InFlight) is none.
bool InWater(Drive& d, const Built& b, RE::PlayerCharacter& player, RE::TESObjectREFR& ref, const Basis& chassis, Vec3 origin, float speedKmh,
    bool inFlight, float delta)
{
    constexpr float kSplashMinKmh = 5.0F, kSplashSeconds = 1.0F;
    auto* cell = ref.GetParentCell();
    auto* furniture = ref.GetObjectReference() ? ref.GetObjectReference()->As<RE::TESFurniture>() : nullptr;
    d.splashCooldown = std::max(0.0F, d.splashCooldown - delta);
    d.waterZ.reset();
    if (!cell || !furniture) return false;
    const Box box = BoundsOf(*furniture);
    std::uint32_t hitBody = 0;
    auto water = WaterSurface(*cell, origin, WaterAbove(d.config, box), 50.0F, &hitBody);
    // A hover car floods only once its dead engine has dropped it in.
    if (!d.config->boat && !d.swimming && !(d.config->hover && d.powered) && Flooded(water, origin.z, FloodDepth(*d.config, box.max.z))) {
        if (!inFlight) {
            spdlog::info("vehicles: {} water at {:.0f} is {}", d.config->editorId, *water, BodyName(b, hitBody));
            FloodedOut(d, player, ref, chassis, origin, box, *water);
            return true;
        }
        if (!std::exchange(d.skyWaterLogged, true))
            spdlog::info("vehicles: {} in flight at {:.0f} {:.0f} {:.0f}, {:.0f} km/h: water {:.0f} over it left out ({})", d.config->editorId, origin.x,
                origin.y, origin.z, speedKmh, *water - origin.z, BodyName(b, hitBody));
        water.reset();
    }
    d.waterZ = water;
    const bool wet = water && *water > origin.z;
    const Vec3 middle = origin + chassis.Apply({box.Middle().x, box.Middle().y, 0});
    if (wet && !std::exchange(d.wet, wet) && speedKmh >= kSplashMinKmh && d.splashCooldown <= 0.0F) {
        static REL::Relocation<void (*)(float, const RE::NiPoint3&)> splash{ids::PlaySplashEffects};
        splash(d.config->physics.mass, RE::NiPoint3{middle.x, middle.y, *water});
        d.splashCooldown = kSplashSeconds;
    }
    d.wet = wet;
    const bool awash = d.dive && d.dive->under > boat::kWakeDepth;
    const Boat* boat = SailingAs(d);
    if (boat) {
        // The foam (WakeRules.h) on the surface round the hull, and the spray at its stem, by its speed along its course.
        const auto& moving = MotionOf(b.np, BodyOf(b))->linearVelocity;
        const float aheadKmh = wake::CourseKmh(chassis, {moving.x, moving.y, moving.z});
        marks::LayFoam(ref.GetFormID(), cell, wet && !awash ? wake::Heads(*boat, chassis, origin, *water, aheadKmh) : std::vector<wake::FoamHead>{});
        d.sprayCooldown = std::max(0.0F, d.sprayCooldown - delta);
        if (const float interval = wake::SprayInterval(aheadKmh); wet && !awash && boat->spray && interval > 0.0F && d.sprayCooldown <= 0.0F) {
            static REL::Relocation<void (*)(float, const RE::NiPoint3&)> splash{ids::PlaySplashEffects};
            const Vec3 stem = origin + chassis.Apply({0, boat->halfLength, 0});
            splash(wake::SpraySize(d.config->physics.mass, aheadKmh, boat->topSpeedKmh), RE::NiPoint3{stem.x, stem.y, *water});
            d.sprayCooldown = interval;
        }
    }
    if (!wet || awash || *water > origin.z + box.max.z) d.wakeLast.clear();
    else DisplaceWater(d.wakeLast, boat ? Box{{-boat->halfBeam, -boat->halfLength, 0}, {boat->halfBeam, boat->halfLength, 0}} : box, chassis, origin, *water, speedKmh);
    return false;
}

// A two-wheeler's lean and its whip (RiderRules.h kWhipRoll), about its lean node's origin.
Basis Leaned(const Drive& d) { return Compose(RotateZ(-d.whip), AxisRotation(kForward, d.bodyLean + kWhipRoll * d.whip)); }

// How a rider is turned on the chassis: a two-wheeler's lean and whip, its wheelie, a monowheel's swing and a creature's back.
Basis Carriage(const Drive& d) { return Compose(d.saddleLean, Compose(Leaned(d), RotateX(d.swing + d.wheelie))); }

// The wheelie's pitch about the rear hub, of a point of the upright bike (chassis frame). Only the drawn bike rears:
// its physics stays on both wheels.
Vec3 Reared(const Drive& d, Vec3 at) { return d.built ? d.built->rearHub + RotateX(d.wheelie).Apply(at - d.built->rearHub) : at; }

// Where that carries `seat` (chassis frame).
Vec3 Carried(const Drive& d, Vec3 seat)
{
    return d.saddle.Apply(Leaned(d).Apply(Reared(d, d.built && d.built->swing ? Swung(seat, d.built->hub, d.swing) : seat)));
}

// Springs a two-wheeler's drawn body toward `lean`, its wheelie and whip, and a monowheel's frame inside its wheel.
void LeanBody(Drive& d, Built& b, const RE::NiAVObject& root, float lean, float delta)
{
    if (d.config->rider.sidecar) return;
    SpringOver(d.bodyLean, d.bodyLeanRate, lean, kBodyLeanSpring, delta);
    const bool rears = Wheelies(*d.config) && d.hopHeld && d.powered && d.haveVelocity && d.lastVelocity.Length() >= kFootUpSpeed;
    SpringOver(d.wheelie, d.wheelieRate, rears ? d.config->rider.wheelieDeg * kDegToRad : 0.0F, kBodyLeanSpring, delta);
    const float legLean = d.config->rider.cornerLegDeg * kDegToRad;
    const bool rolling = legLean > 0 && !b.swing && !rears && d.wheelie < kDegToRad && !d.footDown && d.haveVelocity &&
        Dot(d.lastVelocity, FromNi(root.world.rotate).c1) >= kFootUpSpeed && OnWheels(b);
    d.cornerLeg[0] = CornerLegReach(d.cornerLeg[0], -d.bodyLean, legLean, rolling, delta);
    d.cornerLeg[1] = CornerLegReach(d.cornerLeg[1], d.bodyLean, legLean, rolling, delta);
    // Rider stunts: aloft, the rider stands; past a bump's hop the bike whips to the steering and lands into the knees.
    const auto& rider = d.config->rider;
    const bool aloft = riderStunts && (rider.airStand > 0 || rider.whipDeg > 0) && !OnWheels(b);
    if (!aloft && d.airTime >= kHangSeconds) d.landDipRate -= kLandKick;
    d.airTime = aloft ? d.airTime + delta : 0.0F;
    d.airStand = Approach(d.airStand, aloft && rider.airStand > 0 ? 1.0F : 0.0F, delta / kAirStandSeconds);
    SpringOver(d.landDip, d.landDipRate, 0.0F, kBodyLeanSpring, delta);
    SpringOver(d.whip, d.whipRate, d.airTime >= kHangSeconds ? -d.steer * rider.whipDeg * kDegToRad : 0.0F, kBodyLeanSpring, delta);
    const Basis leaned = Leaned(d);
    b.lean->local.rotate = ToNi(Compose(Compose(leaned, RotateX(d.wheelie)), FromNi(b.leanRest.rotate)));
    // The rotation above turns about the lean node's origin; this moves that turn onto the rear hub.
    b.lean->local.translate = b.leanRest.translate + ToNi(leaned.Apply(Reared(d, {})));
    if (b.swing) {
        SpringOver(d.swing, d.swingRate, SwingTarget(d.felt.y, FromNi(root.world.rotate).c1.z, d.config->swing->degPerG), kSwingSpring, delta);
        b.swing->local.rotate = ToNi(Compose(RotateX(d.swing), FromNi(b.swingRest.rotate)));
    }
    UpdateNode(b.lean.get());
}

void TurnSwingGear(const Drive& d, Built& b)
{
    if (!b.swingGear) return;
    b.swingGear->local.rotate = ToNi(Compose(RotateX(SwingGear(b.wheels.back().spinAngle, d.swing, d.config->swing->gearRatio)), FromNi(b.swingGearRest.rotate)));
    UpdateNode(b.swingGear.get());
}

// The player on the seat of the chassis as this frame draws it: its 3D root, which the Dynamic job list has already
// moved to the body plus the step's remainder (bhkNPCollisionObject::UpdateWorldData). A leaning two-wheeler takes its
// rider with it, and a cab that turns its driver round its pivot.
void Place(Drive& d, RE::PlayerCharacter& player, const RE::NiAVObject& root)
{
    UpdateFov(d);
    const Basis chassis = FromNi(root.world.rotate);
    const bool mechEye = d.walking && !d.config->mech->creature;
    const Vec3 offset = DriverCamera(d).offset;
    const Vec3 eye = !FirstPerson() ? d.seat : (mechEye ? d.walking->eye - kUp * kSeatedEye : d.seat + d.config->firstPersonEye + d.head.shift) + offset;
    Vec3 seat = d.turret ? OnTurret(eye, d.turret->pivot, d.cabYaw) : eye;
    if (TurretView(d)) {
        // Where the gun tilts with the turret at rest: PoseTurret has the yaw node at the chassis' axes turned by the yaw.
        const auto& rig = *d.turret;
        const Vec3 tilt = rig.pivot + RotateZ(-d.aim.at.yaw).ApplyInverse(chassis.ApplyInverse(ToVec(rig.pitch->world.translate) - ToVec(rig.yaw->world.translate)));
        const auto aimed = Compose(RotateZ(-d.aim.at.yaw), RotateX(d.aim.at.pitch));
        seat = TurretEye(d.config->turret, rig.pivot, tilt, d.aim.at) + aimed.Apply(offset) - kUp * kSeatedEye;
    }
    d.seatOnRoot = d.mine ? d.mine->spot + (FirstPerson() ? kUp * (gunner::kEye - kSeatedEye) + d.head.shift : Vec3{}) : Carried(d, seat);
    d.eyeMove = FirstPerson() ? UnderLeaningEye(Steadied(chassis, d.steady.up).Apply(Carriage(d).c2)) + kUp * (d.steady.height - root.world.translate.z) : Vec3{};
    d.seatOnRoot = d.seatOnRoot + chassis.ApplyInverse(d.eyeMove);
    // Past the edge of the world the rider stays behind rather than be left in no cell (HasCellAt).
    if (const Vec3 at = ToVec(root.world.translate) + chassis.Apply(d.seatOnRoot); HasCellAt(player, at)) player.SetPosition(ToNi(at), true);
    HoldRider(player);
    player.SetHeading(RiderHeading(d, chassis) + d.headingOffset + (FirstPerson() || d.mine ? 0.0F : d.cabYaw));
}

// The gun a mech throws with, and its place among the guns.
std::optional<std::size_t> HurledGun(const Drive& d)
{
    const auto found = std::ranges::find_if(d.assets->guns, [](const Gun& gun) { return gun.config.hurled; });
    return found == d.assets->guns.end() ? std::nullopt : std::optional(static_cast<std::size_t>(found - d.assets->guns.begin()));
}

// Whether a bomb is there to throw; with none left it says so.
bool HurlReady(const Drive& d, const RE::TESObjectREFR& ref, const RE::PlayerCharacter& player)
{
    const auto index = HurledGun(d);
    if (!index) return false;
    const auto& gun = d.assets->guns[*index];
    const auto& meter = d.power[*index];
    if (meter.cooldown <= 0.0F && (GodMode() || ammo::Loaded(meter.charge, ammo::Capacity(gun.config)) > 0)) return true;
    if (auto* rounds = RoundsOf(gun)) ammo::Trigger(ref, *rounds, gun.config, meter, player.data.location);
    return false;
}

// The bomb's own model in the hand that throws it, from the clip's grab to its throw.
void HoldBomb(Drive& d, bool on)
{
    auto& w = *d.walking;
    if (on == static_cast<bool>(w.bomb)) return;
    if (!on) {
        if (w.bomb->parent) w.bomb->parent->DetachChild(w.bomb.get());
        return w.bomb.reset();
    }
    const auto index = HurledGun(d);
    const auto* projectile = index ? ProjectileOf(d.assets->guns[*index]) : nullptr;
    const auto& rig = *d.assets->rig;
    const int bone = index ? rig.Find(d.assets->guns[*index].config.muzzles.at(0).node) : -1;
    // The actor's weapon bone is not in its model: the bomb hangs off the wrist it is under, where WalkMech
    // puts it as the clip has it.
    const int wrist = bone >= 0 ? rig.bones[static_cast<std::size_t>(bone)].parent : -1;
    const auto hand = wrist >= 0 ? w.nodes[static_cast<std::size_t>(wrist)].node : nullptr;
    if (!projectile || !hand || !hand->IsNode()) return;
    w.bomb = LoadModel(projectile->GetModel());
    if (w.bomb) hand->IsNode()->AttachChild(w.bomb.get(), true);
}

// A foot coming down: dust, and whoever is under it (the player's companions step aside) takes the blow and is thrown down,
// by the player's doing.
void Tread(const Drive& d, RE::PlayerCharacter& player, RE::TESObjectREFR& ref, Vec3 at, const Mech::Foot& foot)
{
    constexpr float kTall = 250.0F, kSole = 61.0F;
    // A horse strikes in midair. Prime's sole offset would put the hit below the hoof.
    if (d.config->editorId != "B21_Veh_Horse") {
        at.z -= kSole;
        static auto* const dust = fusionframework::forms::LookupForm<RE::BGSExplosion>(0x000E01, "B21_Vehicles.esp");
        Place(dust, ref, at, {});
    }
    auto* lists = RE::ProcessLists::GetSingleton();
    if (!lists || foot.radius <= 0) return;
    const auto friends = FindCompanions(d, player);
    const auto& health = *RE::ActorValue::GetSingleton()->health;
    for (const auto& handle : lists->highActorHandles) {
        const auto actor = handle.get();
        if (!actor || actor.get() == &player || actor->IsDead(false) || Rides(d, actor->GetHandle()) || NpcRides(actor->GetHandle()) || std::ranges::contains(friends, actor.get())) continue;
        // On its own it treads on no one but the player's enemies: settlers stand about where it walks.
        if (d.orders && !actor->GetHostileToActor(&player)) continue;
        const Vec3 off = ToVec(actor->data.location) - at;
        const float share = mech::StompShare(std::hypot(off.x, off.y), foot.radius);
        if (share <= 0 || std::abs(off.z) > kTall) continue;
        if (auto* process = actor->currentProcess) process->KnockExplosion(actor.get(), ToNi(at), 10.0F * share);
        const float damage = foot.damage * share * ramDamage;
        if (damage <= 0.0F) continue;
        if (damage >= actor->GetActorValue(health)) actor->KillImpl(&player, damage, true, false);
        else actor->ModActorValue(RE::ACTOR_VALUE_MODIFIER::kDamage, health, -damage);
        spdlog::debug("vehicles: trod on {:08X} for {:.0f}", actor->GetFormID(), damage);
    }
}

// Its own bombs do not hurt it or its rider: none lands nearer than its blast (KeepOff), but one may hit something on its way.
void SpareOwn(Walking& w, const RE::TESObjectREFR& ref, Vec3 origin, float delta)
{
    constexpr float kNear = 2500.0F, kAfter = 1.0F;
    w.spare = std::max(0.0F, w.spare - delta);
    std::erase_if(w.thrown, [&](const RE::ObjectRefHandle& handle) {
        const auto bomb = handle.get();
        if (bomb && (ToVec(bomb->data.location) - origin).Length() < kNear) w.spare = kAfter;
        return !bomb;
    });
    sparedMech.store(w.spare > 0.0F ? ref.GetFormID() : 0, std::memory_order_relaxed);
}

// One of its own lines, as Actor::VoiceSoundFunctionEx plays a voice file: by path, through the line's output model, on the
// voices' volume slider. One already speaking finishes first.
bool Speak(Drive& d)
{
    const auto& config = *d.config->mech;
    auto& w = *d.walking;
    auto* audio = RE::BSAudioManager::GetSingleton();
    auto* node = w.nodes[static_cast<std::size_t>(d.assets->rig->head)].node.get();
    if (config.voice.empty() || !audio || !node || (w.voice.IsValid() && w.voice.IsPlaying())) return false;
    static std::minstd_rand random{std::random_device{}()};
    const auto line = mech::NextLine(random(), w.lastLine, config.voice.size());
    w.lastLine = line;
    // The engine asks for the type this INI setting names and finds the packed .fuz itself.
    const auto* type = RE::GetINISetting("sFileTypeGame:Voice");
    const std::string_view ending = type && type->GetType() == RE::Setting::SETTING_TYPE::kString ? type->GetString() : "wav";
    const std::string path = std::format("sound\\voice\\{}\\{}.{}", config.voiceFolder, config.voice[line], ending);
    audio->GetSoundHandleByFile(w.voice, RE::BSResource::ID(path.c_str()), 0x10, 0x80);
    if (const auto* output = config.voiceOutput ? fusionframework::forms::LookupForm<RE::BGSSoundOutput>(config.voiceOutput->local, config.voiceOutput->plugin) : nullptr)
        w.voice.SetOutputModel(gunfire::RiddenModel(output));
    // AudioCategoryVOCGeneral. Not by BGSDefaultObjectManager: it has no address on AE, and asking for one ends the game.
    if (const auto* category = fusionframework::forms::LookupForm<RE::TESForm>(0x0876BD, "Fallout4.esm")) {
        // BGSSoundCategory: TESForm, TESFullName, then its BSISoundCategory (CommonLib does not declare it).
        constexpr std::size_t kCategory = sizeof(RE::TESForm) + sizeof(RE::TESFullName);
        static REL::Relocation<void (*)(RE::BSSoundHandle*, const void*, std::uint16_t)> categorize{ids::SetSoundCategory};
        categorize(&w.voice, reinterpret_cast<const std::byte*>(category) + kCategory, 0);
    }
    w.voice.SetPosition(node->world.translate);
    w.voice.SetObjectToFollow(node);
    const bool plays = w.voice.Play();
    spdlog::info("vehicles: {} says {} ({})", d.config->editorId, path, plays ? "playing" : "did not play");
    return true;
}

// A mech's weapons: the laser from its eyes while the trigger is held and it has turned its face that way, onto what the view
// looks at, and the bomb as the throw's clip lets it go.
void UpdateMechGuns(Drive& d, RE::PlayerCharacter& player, RE::TESObjectREFR& ref, float delta)
{
    constexpr float kMechRange = 10000.0F, kFacing = 0.6F, kNearest = follow::kBombLeast;
    d.aimPoint.reset();
    RemoveFlashes(d, delta);
    auto* cell = ref.GetParentCell();
    if (!d.walking || !cell) return;
    auto& w = *d.walking;
    const auto& guns = d.assets->guns;
    const auto& config = *d.config->mech;
    const Vec3 origin = ToVec(w.root->world.translate);
    const Basis chassis = FromNi(w.root->world.rotate);
    const Vec3 eyes = origin + chassis.Apply(w.eye);
    Vec3 target = d.orders ? d.orders->aim.value_or(eyes + chassis.c1 * 1000.0F) : gunfire::SightPoint(cell, eyes, kMechRange, false);
    // Someone standing on that line is what is looked at, not the ground behind them.
    const Vec3 view = gunfire::CameraPoint(0.0F), look = gunfire::CameraPoint(1.0F) - view;
    const Vec3 ahead = view + look * (std::max(0.0F, Dot(eyes - view, look)) + config.reach + 100.0F);
    constexpr std::uint64_t kActors = 1ULL << std::to_underlying(RE::COL_LAYER::kBiped) | 1ULL << std::to_underlying(RE::COL_LAYER::kCharController);
    if (!d.orders && Dot(target - ahead, look) > 0)
        if (const auto someone = PickOn(*cell, ahead, target, kActors)) target = *someone;
    d.aimPoint = target;

    const Vec3 way = Unit(target - eyes), face = (chassis.c1 * std::cos(w.walker.torso + w.yaw)) + (chassis.c0 * std::sin(w.walker.torso + w.yaw));
    const bool faces = Dot(Unit(Vec3{way.x, way.y, 0}), face) > kFacing;
    const Gun* laser = guns.empty() || guns[d.weaponIndex].config.hurled ? nullptr : &guns[d.weaponIndex];
    auto* head = w.nodes[static_cast<std::size_t>(d.assets->rig->head)].node.get();
    const bool fires = laser && head && d.fireDown && d.powered && faces;
    if (fires) {
        const float clear = mech::PastBox(w.eye, chassis.ApplyInverse(way), config.trunkLo, config.trunkHi);
        FireGun(d, player, ref, *laser, *head, way, std::nullopt, eyes + way * (clear + 5.0F));
    }
    if (!laser || !FireLoopOn(fires, d.power[d.weaponIndex].sinceShot, d.shotInterval)) StopFireLoop(d);

    const auto index = std::exchange(w.release, false) ? HurledGun(d) : std::nullopt;
    if (!index) return;
    const Gun& bomb = guns[*index];
    const auto* projectile = ProjectileOf(bomb);
    const int bone = d.assets->rig->Find(bomb.config.muzzles.at(0).node);
    if (!projectile || bone < 0 || !head) return;
    const auto pose = mech::PoseOf(w.walker, *d.assets->rig, w.yaw, w.pitch);
    const Vec3 hand = origin + chassis.Apply(pose[static_cast<std::size_t>(bone)].at);
    const Vec3 velocity = mech::HurlVelocity(hand, mech::KeepOff(target, origin, face, kNearest), projectile->data.gravity * plane::kWorldGravity);
    const float speed = velocity.Length();
    const auto shown = std::exchange(d.weaponIndex, *index);
    const float interval = d.shotInterval;
    if (auto shot = FireGun(d, player, ref, bomb, *head, velocity * (1.0F / speed), speed, hand)) w.thrown.push_back(std::move(shot));
    d.weaponIndex = shown;
    d.shotInterval = interval;
    HoldBomb(d, false);
}

// The ferry whose deck, ramps and houses `at` may be near (Ferry.inl), and how far along a line (0..1) it is met: its hull is keyframed,
// which the picks for ground leave out.
const RE::TESObjectREFR* FerryNear(Vec3 at);
std::optional<float> PickFerry(RE::TESObjectCELL& cell, Vec3 from, Vec3 to, const RE::TESObjectREFR& ferry);
struct Cargo;
Cargo* CargoOf(const RE::TESObjectREFR& vehicle);

// The mark a clip leaves for a sound of its own: `SoundPlay.<name>` plays the catalog's sound `<name>`, if it has one.
constexpr std::string_view kSoundMark = "SoundPlay.";

// A creature's rider rides its back (Drive::saddle) and holds its necks (Walking::reins) as its bones have them this frame;
// what they feel in the seat sways them on it.
void RideCreature(Drive& d, Walking& w, const mech::Rig& rig, Vec3 origin, const Basis& chassis, const std::vector<mech::ModelPose>& pose, float delta)
{
    const auto& rider = d.config->rider;
    constexpr float kBodyTilt = 0.5F;
    const auto of = [](int bone) { return static_cast<std::size_t>(bone); };
    d.saddle = mech::CarryOf(w.rest[of(rig.saddle)], pose[of(rig.saddle)]);
    d.saddleLean = PartTurn(d.saddle.turn, kBodyTilt);
    if (w.reinsBone >= 0)
        for (std::size_t side = 0; side < 2; ++side) {
            const auto neck = mech::CarryOf(w.rest[of(rig.hands[side])], pose[of(rig.hands[side])]);
            w.reins[side] = neck.Apply(w.rest[of(w.reinsBone)].at + rider.hands[side]);
            w.reinGrips[side] = neck.turn.Apply(GripAxis(rider.grips[side], Unit(rider.steeringAxis), rider.hands[side]));
        }
    const Vec3 seat = origin + chassis.Apply(d.saddle.Apply(d.seat));
    if (w.seatWas && delta > 0) d.felt = chassis.ApplyInverse(d.seatAcceleration.Sample((seat - *w.seatWas) * (kGameToHavok / delta), delta));
    w.seatWas = seat;
}

constexpr float kSkyRoom = 1000.0F;

// How much further up a leaping creature may go: over its rider's head.
template <class Pick>
float HeadRoom(Pick&& pick, Vec3 origin, float rise)
{
    constexpr float kRider = 210.0F;
    const Vec3 from = origin + kUp * 110.0F;
    const float reach = kRider - 110.0F + rise + 1.0F;
    const auto hit = pick(from, from + kUp * reach);
    return hit ? std::max(0.0F, *hit * reach + 110.0F - kRider) : kSkyRoom;
}

// A mech's frame (MechRules.h): its legs by the keys, its torso after the view, its feet on the ground, and its reference,
// 3D root and bones set there; the engine moves its keyframed body after the root, as an airship's. Trees and bushes do
// not stop it and it does not step up on them.
void WalkMech(Drive& d, RE::PlayerCharacter& player, RE::TESObjectREFR& ref, RE::NiAVObject& root, float delta)
{
    const auto& config = *d.config->mech;
    const auto& rig = *d.assets->rig;
    auto* cell = ref.GetParentCell();
    if (!cell || !cell->GetbhkWorld()) return;
    const bool bind = !d.walking || d.walking->root.get() != &root;
    if (bind) {
        if (config.creature && !d.walking) PlayOnce(d, "mount", &root);
        d.walking.emplace();
        auto& w = *d.walking;
        BindBones(w, rig, root);
        w.grid = d.grid;
        for (const auto& name : config.headShapes)
            if (RE::NiPointer<RE::NiAVObject> shape{root.GetObjectByName(RE::BSFixedString(name))}) w.head.push_back(std::move(shape));
        if (config.creature) {
            w.rest = mech::PoseOf(w.walker, rig, 0, 0);
            w.reinsBone = rig.Find(d.config->rider.steeringNode);
            if (w.reinsBone < 0) spdlog::error("vehicles: {}'s rider.steering {} is none of its bones: the hands hold nothing", d.config->editorId, d.config->rider.steeringNode);
            if (const auto loafer = loafing.find(ref.GetFormID()); loafer != loafing.end()) {
                w.walker.from = w.walker.shown = loafer->second.w.walker.shown;
                w.walker.blended = 0;
                loafing.erase(loafer);
            }
        }
        spdlog::info("vehicles: {} walks: {} of {} bones, {} head shapes", d.config->editorId, std::ranges::count_if(w.nodes, [](const auto& n) { return n.node != nullptr; }),
            w.nodes.size(), w.head.size());
    }
    auto& w = *d.walking;
    auto& jet = w.jet;
    const bool pack = BoostsUp(*d.config);
    Vec3 origin = ToVec(ref.data.location);
    float heading = ref.data.angle.z;
    Basis chassis = RotateZ(-heading);
    RefreshTrees(d, origin, 1000.0F);
    const auto* ferry = FerryNear(origin);
    const auto pick = [&](Vec3 a, Vec3 b) -> std::optional<float> {
        auto hit = gunfire::Pick(cell, a, b, false, true, false);
        if (hit && InTrees(d.trees, a + (b - a) * *hit)) hit = gunfire::PickGround(cell, a, b);
        const auto hull = ferry ? PickFerry(*cell, a, b, *ferry) : std::nullopt;
        return hull && hit ? std::min(*hull, *hit) : hull ? hull : hit;
    };
    const float probe = 1500.0F + (pack ? kBoostCeiling * kHavokToGame : 0.0F);
    // Over its origin; `x` and `y` in its own axes, down from `from` over it.
    const auto ground = [&](float x, float y, float from) -> std::optional<float> {
        const Vec3 top = origin + chassis.Apply({x, y, 0}) + kUp * from;
        const auto hit = pick(top, top - kUp * probe);
        return hit ? std::optional(from - *hit * probe) : std::nullopt;
    };
    const float lookFrom = config.creature ? mech::kCreatureLookFrom : mech::kLookFrom;
    const auto depth = [&](Vec3 at, float floor) {
        const auto water = WaterSurface(*cell, {at.x, at.y, origin.z}, 5000.0F, probe);
        return water ? *water - origin.z - floor : 0.0F;
    };
    // A swimmer has the water it floats in for ground, as it finds it under itself and at its reach.
    const bool swims = config.creature && config.creature->swim > 0 && mech::Has(rig, mech::Gait::kSwim);
    const auto afloat = [&](float y) {
        const Vec3 at = origin + chassis.c1 * y;
        const auto water = swims ? WaterSurface(*cell, at, 5000.0F, probe) : std::nullopt;
        return water ? *water - origin.z - config.creature->swim : -probe;
    };
    const float floatHere = afloat(0.0F), floatAhead = afloat(config.reach), floatBehind = afloat(-config.reach);
    const auto stand = [&](float x, float y, float from) -> std::optional<float> {
        const auto hit = ground(x, y, from);
        const float water = y > 0.5F * config.reach ? floatAhead : y < -0.5F * config.reach ? floatBehind : floatHere;
        return swims && water > hit.value_or(-probe) ? water : hit;
    };
    const auto groundAhead = [&](float x, float y, float from) { return stand(x, y, ferry && y != 0 ? std::max(from, mech::kLookOverHull) : from); };

    const auto input = Steered(d);
    mech::Wish wish{-input.positionY, input.positionX, d.boostHeld, std::exchange(w.stompAsked, false), std::exchange(w.hurlAsked, false)};
    // Let go, it comes to a stand: a drift left over would have it step round on the spot instead.
    if (d.drunkSteer && wish.ahead == 0 && Analog(d.keys).positionX == 0) wish.turn = 0;
    wish.hurl = wish.hurl && !jet.airborne && !mech::Busy(w.walker) && HurlReady(d, ref, player);
    const float load = wish.ahead != 0 || jet.firing ? 1.0F : 0.5F * std::abs(wish.turn);
    StepEngine(d, ref, d.config->fuelRate, load, delta, load > 0.0F || jet.airborne);
    // Aboard a ferry still under way it stands where it is carried (SetCargo), as a car there has no engine yet.
    const bool carried = CargoOf(ref) != nullptr;
    wish.jump = std::exchange(w.jumpAsked, false);
    wish.rear = std::exchange(w.rearAsked, false);
    if (!d.powered || carried) wish = {};
    wish.lower = std::exchange(w.lowerAsked, false);
    // Swimming, it touches bottom a little later than it left it, so it does not flicker between the two along a shore.
    const float buoyed = w.walker.gait == mech::Gait::kSwim ? -6.0F : 6.0F;
    wish.swim = swims && !carried && floatHere - ground(0, 0, lookFrom).value_or(-probe) > buoyed;
    if (pack && !carried) {
        if (bind) jet.airborne = ground(0, 0, lookFrom).value_or(0.0F) < -mech::kDrop;
        if (!jet.airborne || bind) d.takeoffZ = origin.z;
        const bool ceiling = (origin.z - d.takeoffZ) * kGameToHavok >= kBoostCeiling;
        jet.Ignite(w.walker, d.boostMeter, d.config->boostTuning, d.powered && !wish.hurl && !wish.stomp, ceiling, delta);
        if (jet.airborne) {
            wish.hurl = wish.stomp = false;
            const float speed = (wish.run ? 12.0F : 8.0F) * kHavokToGame;
            jet.ahead = Approach(jet.ahead, wish.ahead * speed, (jet.firing ? 6.0F : 3.0F) * kHavokToGame * delta);
        }
    }
    auto stop = mech::Stop::kNone;
    const bool sliding = w.walker.gait == mech::Gait::kHalt;
    const float travel = jet.airborne ? jet.ahead : w.leap.airborne ? w.walker.way : sliding ? 1.0F : config.creature && config.creature->accel > 0 && w.walker.speed.y != 0 ? w.walker.speed.y : wish.ahead;
    if (travel != 0) {
        const float way = travel > 0 ? 1.0F : -1.0F;
        if (!HasCellAt(ref, origin + chassis.c1 * (way * 2.0F * config.reach))) stop = mech::Stop::kEdge;
        else if (w.leap.airborne) stop = mech::LeapAhead(config.reach, [&](Vec3 a, Vec3 b) { return pick(origin + chassis.Apply(a), origin + chassis.Apply(b)).has_value(); });
        else stop = mech::Ahead(config.reach, way, groundAhead, [&](Vec3 a, Vec3 b) { return pick(origin + chassis.Apply(a), origin + chassis.Apply(b)).has_value(); }, jet.airborne, lookFrom);
        if (stop == mech::Stop::kNone && !swims) {
            const Vec3 at = origin + chassis.c1 * (way * config.reach);
            const float deep = depth(at, groundAhead(0, way * config.reach, lookFrom).value_or(0.0F));
            if (deep > config.wade && (jet.airborne || deep > depth(origin, 0.0F))) stop = mech::Stop::kWater;
        }
        if (stop != mech::Stop::kNone) {
            wish.ahead = jet.ahead = w.walker.way = 0;
            wish.blocked = true;
        }
    }
    w.stop = stop;

    auto motion = mech::Step(w.walker, rig, config, jet.airborne ? mech::Wish{} : wish, delta);
    if (jet.airborne) {
        motion.move = {0, jet.ahead * delta, 0};
        motion.turn = wish.turn * config.turnRate * delta;
    }
    if (!carried) {
        origin = origin + chassis.Apply(motion.move);
        heading += motion.turn;
        chassis = RotateZ(-heading);
    }

    // The view: in first person the look is taken out of the engine's, which holds a seated player's within bounds, and
    // turned here without end; it leads the torso, which comes after it, only so far.
    const bool first = !d.orders && FirstPerson();
    auto* look = LookOfSeat();
    if (first && look && !config.creature) {
        constexpr float kLead = 0.9F, kUpmost = -1.0F, kDownmost = 1.2F;
        if (!w.first) {
            d.headingOffset = w.walker.torso;
            player.data.angle.x = 0;
        } else {
            d.headingOffset += look->yaw;
            player.data.angle.x = std::clamp(player.data.angle.x + look->pitch, kUpmost, kDownmost);
        }
        *look = {};
        d.headingOffset = w.walker.torso + std::clamp(std::remainder(d.headingOffset - w.walker.torso, 2.0F * kPi), -kLead, kLead);
    }
    if (first != std::exchange(w.first, first)) HideMechHead(w, first);
    // Astride, the body keeps its way and only the heads look, after the view.
    const auto aim = d.orders ? d.orders->aim : std::nullopt;
    const Vec3 toAim = aim ? *aim - (origin + kUp * w.eye.z) : Vec3{};
    const float wanted = d.orders ? (aim ? mech::TorsoFor(Heading(toAim), heading) : 0.0F)
                       : config.creature ? mech::TorsoFor(ViewHeading(), heading) : first ? d.headingOffset : d.chase ? mech::TorsoFor(ViewHeading(), heading) : w.walker.torso;
    // As the player's look: down positive.
    const float nod = aim ? -std::atan2(toAim.z, std::hypot(toAim.x, toAim.y)) : d.orders ? 0.0F : player.data.angle.x;
    if (config.creature) w.walker.torso = 0;
    else if (d.powered) w.walker.torso = mech::TurnTorso(w.walker.torso, wanted, config.torsoRate, delta);
    const float ease = 1.0F - std::exp(-6.0F * delta), ahead = std::remainder(wanted - w.walker.torso, 2.0F * kPi);
    w.yaw += (std::clamp(d.powered ? ahead : 0.0F, -mech::kHeadYaw, mech::kHeadYaw) - w.yaw) * ease;
    w.pitch += (std::clamp(d.powered ? nod : 0.0F, -mech::kHeadPitch, mech::kHeadPitch) - w.pitch) * ease;

    const auto stride = mech::PoseOf(w.walker, rig, 0, 0);
    std::array<std::optional<float>, 2> under;
    // It falls on past the probe's reach, but not for ever where there is no ground at all.
    constexpr float kVoid = 5000.0F;
    const float beyond = jet.airborne ? std::min(d.takeoffZ - origin.z, 0.0F) : w.leap.airborne && w.leap.dropped < kVoid ? -probe : 0.0F;
    auto below = stand(0, 0, jet.airborne || w.leap.airborne ? 30.0F : lookFrom);
    // One frame can take a leap deeper than that into a rising slope, and ground is met only from above.
    if (!below && w.leap.airborne) below = stand(0, 0, lookFrom);
    const float here = below.value_or(beyond);
    for (std::size_t i = 0; i < under.size(); ++i) {
        const Vec3 foot = stride[static_cast<std::size_t>(rig.legs[i].ankle)].at;
        under[i] = stand(foot.x, foot.y, here + lookFrom);
    }
    if (jet.airborne && !carried) {
        const float accel = d.config->boostTuning.verticalForce / d.config->physics.mass;
        float room = std::max(0.0F, jet.up * delta) + accel * kHavokToGame * delta * delta + 1.0F;
        if (jet.firing || jet.up > 0)
            for (const float side : {-160.0F, 0.0F, 160.0F}) {
                const Vec3 from = origin + chassis.Apply({side, 0, 700.0F});
                const float top = side == 0 ? 200.0F : 100.0F;
                if (const auto hit = pick(from, from + kUp * (top + room))) room = std::max(0.0F, *hit * (top + room) - top);
            }
        origin.z += jet.Rise(w.walker, under, here, room, accel, delta);
        if (!jet.airborne && jet.impact > 0) {
            PlayOnce(d, "foot_left", &root);
            PlayOnce(d, "foot_right", &root);
            ShakeCamera(jet.impact / 100.0F, origin);
        }
    } else if (!carried) {
        if (std::ranges::contains(motion.events, "Leap")) w.leap.Begin(mech::ClipOf(rig, w.walker.gait));
        bool landed = false;
        const float room = w.leap.airborne && w.leap.up > 0 ? HeadRoom(pick, origin, w.leap.up * delta) : kSkyRoom;
        const float rise = config.creature ? w.leap.Rise(w.walker, rig, wish, here, room, delta, landed) : 0.0F;
        origin.z += w.leap.airborne || landed ? rise : mech::StandOn(w.walker, under, here, delta);
        if (landed) {
            ShakeCamera(std::min(w.leap.dropped / 1500.0F, 0.4F), origin);
            w.tumbled = w.leap.dropped > config.creature->fall && !wish.swim && mech::Has(rig, mech::Gait::kFall) && rig.Named("tumble");
        }
    }
    const auto pose = PoseMech(w, rig, config);
    if (!carried) PlaceAirship(w.grid, ref, root, origin, heading);
    if (config.creature) RideCreature(d, w, rig, origin, chassis, pose, delta);
    if (pack) {
        d.haveVelocity = jet.airborne;
        d.lastVelocity = chassis.Apply({0, jet.ahead, jet.up}) * kGameToHavok;
        d.verticalBoosting = jet.firing;
        if (d.verticalBoosting != std::exchange(d.verticalShown, d.verticalBoosting)) {
            Loop(d, "boost", d.verticalBoosting, &root);
            EndEffects(d.boostEffects);
            if (d.verticalBoosting) ThrusterEffects(d, ref, true, -1.0F);
        }
    }

    const auto boneAt = [&](int bone) { return origin + chassis.Apply(pose[static_cast<std::size_t>(bone)].at); };
    if (wish.stomp && w.walker.gait == mech::Gait::kStomp && w.walker.at <= delta) PlayOnce(d, "stomp", &root);
    if (wish.hurl && w.walker.hurl) PlayOnce(d, "throw", &root);
    for (const auto event : motion.events) {
        // The clips' own marks (make_mech.py prints them): the left foot's stomp lands, the bomb is in the hand, and leaves it.
        if (event == "HitFrame") {
            const int hoof = d.config->editorId == "B21_Veh_Horse" ? rig.Find("DEF-r_hoof.L") : -1;
            Tread(d, player, ref, boneAt(hoof >= 0 ? hoof : rig.legs[0].ankle), config.stomp);
            ShakeCamera(hoof >= 0 ? 0.15F : 0.9F, origin);
            if (!config.creature) w.spare = std::max(w.spare, 0.5F);
        }
        if (event == "weaponAttach.0") HoldBomb(d, true);
        if (event == "weaponFire.0") w.release = true;
        // A four-legged clip marks its front and back feet.
        const bool left = event.starts_with("FootLeft") || event == "FootFront", right = event.starts_with("FootRight") || event == "FootBack";
        const char* sound = left ? "foot_left" : right ? "foot_right" : event == "FootUp" ? "foot_up" : nullptr;
        if (sound) {
            const auto ankle = rig.legs[left ? 0 : 1].ankle;
            const Vec3 at = boneAt(ankle);
            if (const auto* forms = CreatureSound(*d.assets, cell, sound, {at.x, at.y, origin.z})) StartSound(forms->start, w.nodes[static_cast<std::size_t>(ankle)].node.get(), Ridden(d));
        }
        if (event.starts_with(kSoundMark)) PlayOnce(d, std::string(event.substr(kSoundMark.size())).c_str(), &root);
        if (left || right) Tread(d, player, ref, boneAt(rig.legs[left ? 0 : 1].ankle), config.tread);
    }
    if (config.creature) {
        static std::minstd_rand random{std::random_device{}()};
        if (mech::Calls(w.callWait, delta, random)) PlayOnce(d, "call", &root);
    }
    if (mech::PutBack(w.walker, rig)) HoldBomb(d, false);
    if (const auto index = w.bomb ? HurledGun(d) : std::nullopt) {
        const auto& grip = w.walker.shown[static_cast<std::size_t>(rig.Find(d.assets->guns[*index].config.muzzles.at(0).node))];
        w.bomb->local.translate = ToNi(grip.at);
        w.bomb->local.rotate = ToNi(mech::BasisOf(grip.turn));
        UpdateNode(w.bomb.get());
    }
    SpareOwn(w, ref, origin, delta);
    if (delta > 0) w.speedKmh = std::hypot(motion.move.x, motion.move.y) / delta * kGameToHavok * 3.6F;
    if ((w.logTimer += delta) >= 1.0F) {
        w.logTimer = 0;
        spdlog::debug("vehicles: mech gait {} at {:.2f}, {:.0f} km/h, keys {:.1f} {:.1f}, stopped by {}, torso {:.0f} of {:.0f}, ground {:.0f} {:.0f}, lift {:.0f} {:.0f}, at {:.0f} {:.0f} {:.0f}, look {:.2f}",
            std::to_underlying(w.walker.gait), w.walker.at, w.speedKmh, -input.positionY, input.positionX, mech::kStops[std::to_underlying(stop)],
            w.walker.torso / kDegToRad, wanted / kDegToRad, under[0].value_or(-9999.0F), under[1].value_or(-9999.0F), w.walker.lift[0], w.walker.lift[1], origin.x, origin.y, origin.z,
            player.data.angle.x);
    }
}

// Unridden creatures near the player loaf (mech::Loaf): looked for once a second, posed every frame. A head the rider
// turned comes back ahead.
constexpr float kLoafRadius = 6000.0F, kLoafScanSeconds = 1.0F, kSpookRadius = 1000.0F;
float loafScan = 0;

void StepCreatures(RE::PlayerCharacter& player, float delta)
{
    static std::minstd_rand random{std::random_device{}()};
    const auto ridden = [](RE::TESObjectREFR& ref) { return drive && drive->walking && drive->handle == ref.GetHandle(); };
    if ((loafScan -= delta) <= 0) {
        loafScan = kLoafScanSeconds;
        std::unordered_set<RE::TESFormID> near;
        if (auto* tes = RE::TES::GetSingleton())
            tes->ForEachReferenceInRange(player.data.location, kLoafRadius, [&](RE::TESObjectREFR* ref) {
                const auto* config = ref && !ref->IsDisabled() && !ref->IsDeleted() ? ConfigOf(ref) : nullptr;
                if (config && IsCreature(*config) && ref->Get3D() && !ridden(*ref)) near.insert(ref->GetFormID());
                return RE::BSContainer::ForEachResult::kContinue;
            });
        std::erase_if(loafing, [&](const auto& entry) { return !near.contains(entry.first); });
        for (const auto id : near) {
            auto& loafer = loafing.try_emplace(id).first->second;
            const auto* ref = RE::TESForm::GetFormByID<RE::TESObjectREFR>(id);
            const auto& animal = *ConfigOf(ref)->mech->creature;
            auto* cell = ref->GetParentCell();
            const auto water = animal.swim > 0 && cell && cell->GetbhkWorld() ? WaterSurface(*cell, ToVec(ref->data.location), 5000.0F) : std::nullopt;
            loafer.afloat = water && *water - ref->data.location.z > animal.swim - 10.0F;
        }
    }
    for (auto it = loafing.begin(); it != loafing.end();) {
        auto* ref = RE::TESForm::GetFormByID<RE::TESObjectREFR>(it->first);
        auto* root = ref ? ref->Get3D() : nullptr;
        const auto* config = root ? ConfigOf(ref) : nullptr;
        const auto* forms = config && IsCreature(*config) ? &AssetsOf(*config) : nullptr;
        if (!forms || !forms->rig || ridden(*ref)) {
            it = loafing.erase(it);
            continue;
        }
        auto& w = it->second.w;
        auto& loafer = it->second.loafer;
        const auto& rig = *forms->rig;
        if (w.root.get() != root) {
            BindBones(w, rig, *root);
            w.walker.shown.clear();
        }
        // Killed in the middle of a leap.
        if (w.leap.airborne) {
            const Vec3 at = ToVec(ref->data.location);
            const float height = HeightAboveGround(*ref, at);
            w.leap.up -= mech::kGravity * delta;
            const float drop = std::min(-w.leap.up * delta, height);
            w.leap.airborne = drop < height;
            PlaceAirship(w.grid, *ref, *root, at - kUp * drop, ref->data.angle.z);
        }
        const auto health = ObjectHealth(*ref);
        const bool shot = (player.gunState == RE::GUN_STATE::kFire || player.gunState == RE::GUN_STATE::kFireSighted) &&
                          (ToVec(player.data.location) - ToVec(ref->data.location)).Length() < kSpookRadius;
        const mech::Around around{.downed = Destroyed(*ref), .startled = shot || (health && *health < it->second.health.value_or(*health)), .afloat = it->second.afloat};
        it->second.health = health;
        for (const auto event : mech::Loaf(loafer, w.walker, rig, *config->mech->creature, around, delta, random)) {
            const auto name = event == "FootFront" ? "foot_left" : event == "FootBack" ? "foot_right" : event.starts_with(kSoundMark) ? event.substr(kSoundMark.size()) : std::string_view{};
            if (const auto* sound = CreatureSound(*forms, ref->GetParentCell(), std::string(name), ToVec(ref->data.location))) StartSound(sound->start, root, false);
        }
        if (mech::Calls(w.callWait, delta, random) && !loafer.down)
            if (const auto call = forms->sounds.find("call"); call != forms->sounds.end()) StartSound(call->second.start, root, false);
        const float back = std::exp(-3.0F * delta);
        w.yaw *= back, w.pitch *= back;
        PoseMech(w, rig, *config->mech);
        UpdateNode(root);
        ++it;
    }
}

// Ahead of the engine's player update, which aims the camera from where the player stands and updates the skeleton
// the frame draws. After it, the riders would sit on the next frame's predicted chassis, a frame ahead of the one
// drawn, and shake.
void Seat(RE::PlayerCharacter& player, const RE::NiPointer<RE::TESObjectREFR>& ref, float delta)
{
    if (!drive || drive->standing) return;
    auto& d = *drive;
    if (!ref || ref->GetHandle() != d.handle || Destroyed(*ref)) return;
    auto* root = ref->Get3D();
    if (!root) return;
    if (d.config->mech) WalkMech(d, player, *ref, *root, delta);
    if (d.built && d.built->lean && root == d.built->collision->sceneObject) {
        auto& b = *d.built;
        // A monowheel's tyre is wide enough to stand on, and its sides keep the rider's feet off the ground.
        const bool feet = d.config->rider.feet && !b.swing;
        const float speed = d.haveVelocity ? d.lastVelocity.Length() : 0.0F;
        // Rider stunts: backing up slowly, both boots walk the bike back.
        const bool walks = feet && riderStunts && d.config->rider.airStand > 0 &&
            WalksBack(Analog(d.keys).positionY, d.haveVelocity ? Dot(d.lastVelocity, FromNi(root->world.rotate).c1) : 0.0F);
        d.walkShare = Approach(d.walkShare, walks ? 1.0F : 0.0F, delta / kFootSeconds);
        if (walks) d.walkPhase = std::fmod(d.walkPhase + delta * WalkCadence(speed), 2.0F * kPi);
        d.footDown = feet && !walks && FootDown(d.footDown, speed);
        d.footShare = Approach(d.footShare, d.footDown ? 1.0F : 0.0F, delta / kFootSeconds);
        LeanBody(d, b, *root, d.footDown ? kStandLean : BodyLean(d.felt.x), delta);
    }
    // The chase camera of a seated player stays put in the world as the chassis turns: it turns with it through the
    // free rotation, and the player's own orbit adds to it.
    const Basis chassis = FromNi(root->world.rotate);
    const float heading = d.config->plane && d.lastChassisHeading ? plane::ViewHeading(*d.lastChassisHeading, chassis, delta) : Heading(chassis.c1);
    auto* camera = RE::PlayerCamera::GetSingleton();
    if (const auto third = camera && d.lastChassisHeading && !FirstPerson() ? camera->GetState<RE::ThirdPersonState>() : nullptr)
        third->freeRotation.x += std::remainder(heading - *d.lastChassisHeading, 2.0F * kPi);
    d.lastChassisHeading = heading;
    if (!smoothCameraOn || !FirstPerson()) d.steady.started = false;
    StepSteady(d.steady, chassis.c2, root->world.translate.z, delta);
    // A rotorcraft's climb can put the entire windshield above a height-smoothed pilot's eye.
    if (d.config->rotor && !d.mine) d.steady.height = root->world.translate.z;
    Place(d, player, *root);
    d.placed = true;
    // SetPosition moves only the 3D root's local (Actor::SetPosition): its world, read by the camera, follows it now.
    if (auto* body = player.Get3D(false)) UpdateNode(body);
}

bool InSky(const RE::TESObjectCELL& cell) { return cell.worldSpace && cell.worldSpace->skyCell == &cell; }

// Whether the ground under `at` is loaded. A ship in the sky cell is loaded where the ground is not.
bool OverLoadedGround(const RE::TESObjectCELL& cell, Vec3 at)
{
    if (!cell.worldSpace) return false;
    const auto found = cell.worldSpace->cellMap.find(ExteriorCellKey(at));
    return found != cell.worldSpace->cellMap.end() && found->second && found->second->IsAttached();
}

// Sets an airship's 3D root and reference at `origin`, turned to `heading`; the engine moves its keyframed hull after.
void PlaceAirship(std::array<int, 2>& lastGrid, RE::TESObjectREFR& ref, RE::NiAVObject& root, Vec3 origin, float heading)
{
    root.local.translate = ToNi(origin);
    root.local.rotate = ToNi(RotateZ(-heading));
    UpdateNode(&root);
    // The reference setters only record the position (saves, cell, AI); the 3D was moved above.
    ref.SetLocationOnReference(ToNi(origin));
    ref.SetAngleOnReference({0, 0, heading});
    if (auto* cell = ref.GetParentCell(); cell && cell->IsExterior() && !InSky(*cell)) {
        if (const auto grid = ExteriorCell(origin); grid != lastGrid) {
            lastGrid = grid;
            UpdateParentCell(&ref);
        }
    }
}

// The hull's keyframed body, if it is where the ship is (not just loaded or moved).
const RE::hknpBody* HullBody(const RE::TESObjectREFR& ref)
{
    auto* collision = Chassis(ref.Get3D());
    const auto* body = collision ? collision->GetBody() : nullptr;
    constexpr float kAway = 300.0F;
    return body && body->m_motionId.m_value != 0 && (FrameOf(*body).translation * kHavokToGame - ToVec(ref.data.location)).Length() < kAway ? body : nullptr;
}

RE::hknpBSWorld* HavokOf(const RE::TESObjectREFR& ref)
{
    const auto* cell = ref.GetParentCell();
    auto* world = cell ? cell->GetbhkWorld() : nullptr;
    return world ? world->m_worldNP.get() : nullptr;
}

// Moves the hull's body: its origin at `velocity` (m/s), turning at `yaw`.
void PushHull(const RE::TESObjectREFR& ref, Vec3 velocity, float yaw)
{
    auto* np = HavokOf(ref);
    const auto* body = np ? HullBody(ref) : nullptr;
    if (!body) return;
    const auto& com = MotionOf(np, *body)->centerOfMassAndMassFactor;
    const Vec3 arm = Vec3{com.x, com.y, com.z} - FrameOf(*body).translation;
    const Vec3 at = velocity + Vec3{arm.y, -arm.x, 0} * yaw;
    np->SetBodyVelocity(BodyId(body->m_id.m_value), RE::hkVector4f{at.x, at.y, at.z, 0}, RE::hkVector4f{0, 0, -yaw, 0});
}

// Where the hull's body carries whoever walks its decks this frame: their controllers are shown the physics step's
// remainder ahead as well. False: there is no body to go by.
// The engine moves a keyframed body after its node over a time it then does not step, so a ship moved by its node alone
// would shake under everyone aboard.
bool HullPose(const RE::TESObjectREFR& ref, const airship::State& s, Basis& chassis, Vec3& origin)
{
    const auto* body = HavokOf(ref) ? HullBody(ref) : nullptr;
    if (!body) return false;
    // bhkWorld's remainder is two floats past its step time (OG 1.10.163 and AE 1.11.240, SetDeltaTime).
    static REL::Relocation<float*> stepTime{ids::PhysicsStepTime};
    const float left = stepTime.get()[2];
    const auto frame = FrameOf(*body);
    const float heading = UprightHeading(frame.rotation);
    const Vec3 bow{std::sin(heading), std::cos(heading), 0}, starboard{bow.y, -bow.x, 0};
    origin = (frame.translation + (bow * s.speed + starboard * s.drift + kUp * s.climb) * left) * kHavokToGame;
    chassis = RotateZ(-(heading + s.yaw * left));
    return true;
}

// An airship's flight (AirshipRules.h). It has no Havok vehicle: its reference and 3D root are moved here, and the
// engine moves the keyframed hull body to the root (bhkNPCollisionObject::UpdateWorldData; ANIMSTATIC, so a character
// standing on it keeps its velocity: the decks carry their walkers). Picks leave layer 2 out, so its own hull is none.
// The ground pick is from the root (the helm, on the deck); the obstacle picks from the hull box's face the way it
// moves, at its keel, middle and top. It is held short of the edge of the world as a rotorcraft is, and `room` (m)
// short of where a route ends. `powered`: its engines run, their props and loops with the telegraph. Returns its height
// over the ground (m). `hulled`: with no one at the helm it is drawn where its body is (HullPose), which is moved instead.
float StepAirship(Flight& f, RE::TESObjectREFR& ref, RE::NiAVObject& root, const Config& config, const airship::Controls& controls, bool powered,
    float room, Basis& chassis, Vec3& origin, float delta, bool hulled = false, float hung = 0.0F)
{
    const auto& a = *config.airship;
    auto* cell = ref.GetParentCell();
    if (!cell) return 0.0F;
    const float heading = Heading(chassis.c1);
    const Vec3 forward{std::sin(heading), std::cos(heading), 0};
    const Vec3 right{forward.y, -forward.x, 0};
    const bool astern = f.air.speed < 0 || (f.air.speed == 0 && controls.telegraph < 0);
    const Vec3 way = f.air.Way() > 0.1F ? Unit(forward * f.air.speed + right * f.air.drift) : astern ? forward * -1.0F : forward;
    const float reach = airship::PickReach(f.air.Way(), a) * kHavokToGame;
    const bool routed = voyage && voyage->ship == ref.GetFormID() && voyage->waypoint;
    float ahead = rotor::EdgeDistance(origin, way, reach, [&](Vec3 at) { return HasCellAt(ref, at) || (routed && ConnectedFlight(ref)); });
    const float face = astern ? a.hullMin.y : a.hullMax.y;
    const auto look = [&](Vec3 point) {
        const Vec3 from = origin + chassis.Apply(point);
        if (const auto hit = gunfire::Pick(cell, from, from + way * reach, false)) ahead = std::min(ahead, *hit * reach);
    };
    const bool drifting = std::abs(f.air.drift) > 0.5F;
    for (const float z : {a.hullMin.z, (a.hullMin.z + a.hullMax.z) / 2, a.hullMax.z}) {
        look({0, face, z});
        if (drifting) look({f.air.drift > 0 ? a.hullMax.x : a.hullMin.x, (a.hullMin.y + a.hullMax.y) / 2, z});
    }
    // What hangs from its hook comes down to the ground first.
    const float height = HeightAboveGround(ref, origin) - hung;
    const float clear = std::min(ahead >= rotor::kNoEdge ? airship::kClear : ahead * kGameToHavok, room + airship::kStandOff);
    f.air = airship::Fly(f.air, controls, a, height * kGameToHavok, clear, delta);

    const float turned = hulled ? heading : heading + f.air.yaw * delta;
    const Vec3 bow{std::sin(turned), std::cos(turned), 0}, starboard{bow.y, -bow.x, 0};
    const Vec3 velocity = bow * f.air.speed + starboard * f.air.drift + kUp * f.air.climb;
    if (!hulled) origin = origin + velocity * (kHavokToGame * delta);
    chassis = RotateZ(-turned);
    PlaceAirship(f.grid, ref, root, origin, turned);
    // After the node's update, which sets the body's velocity too.
    if (hulled) PushHull(ref, velocity, f.air.yaw);

    if (std::exchange(f.root, &root) != &root) {
        ForgetLoops(f.loops);
        f.props.clear();
        f.jets.clear();
    }
    const auto turn = [&](auto& nodes, const std::vector<Rotor>& parts, float angle) {
        if (nodes.empty())
            for (const auto& part : parts) {
                RE::NiPointer<RE::NiAVObject> node{root.GetObjectByName(RE::BSFixedString(part.node))};
                if (!node) spdlog::warn("vehicles: {} has no node {}; it does not turn", config.editorId, part.node);
                const auto rest = node ? node->local : RE::NiTransform{};
                nodes.emplace_back(std::move(node), rest);
            }
        for (std::size_t i = 0; i < nodes.size(); ++i) {
            auto& [node, rest] = nodes[i];
            if (!node) continue;
            node->local.rotate = ToNi(Compose(AxisRotation(Unit(parts[i].axis), angle), FromNi(rest.rotate)));
            UpdateNode(node.get());
        }
    };
    f.propAngle = std::fmod(f.propAngle + airship::PropTurn(a.rpm, powered ? controls.telegraph : 0.0F, delta), 2.0F * std::numbers::pi_v<float>);
    turn(f.props, a.props, f.propAngle);
    f.jetDeg = Approach(f.jetDeg, powered ? a.jetDeg * controls.telegraph : 0.0F, airship::kJetRate * delta);
    turn(f.jets, a.jets, f.jetDeg * kDegToRad);
    {
        const std::scoped_lock guard(lightsLock);
        ShowSpotlights(ref, Lit(ref));
    }
    FlightSounds(f, config, ref, &root, controls.telegraph, powered);
    if ((f.logTimer += delta) >= 1.0F) {
        f.logTimer = 0;
        spdlog::debug("vehicles: airship {:.0f} km/h, telegraph {:.2f}, climb {:.1f} m/s, yaw {:.1f} deg/s, {:.0f} over the ground, {:.0f} clear ahead, at {:.0f} {:.0f} {:.0f}",
            f.air.speed * 3.6F, controls.telegraph, f.air.climb, f.air.yaw / kDegToRad, height, ahead, origin.x, origin.y, origin.z);
    }
    return height * kGameToHavok;
}

// At the helm: W/S held speed it up and slow it (let go, it keeps its way), Shift fast, A/D turn, C/Ctrl climb and sink,
// Space stops it (W or S calls that off), L lands where it is (C or Space calls it off). Out of fuel or landing it brakes by itself: with
// no way to brake it could never be left to land.
void FlyAirship(Drive& d, RE::TESObjectREFR& ref, RE::NiAVObject& root, Basis& chassis, Vec3& origin, float& speedKmh, float delta)
{
    // Mooring (Berth) moves it: it comes to rest there.
    if (berthing && berthing->ship == ref.GetFormID()) {
        d.flight.air = {};
        d.landing = d.stopping = false;
        d.throttle = 0;
        speedKmh = 0;
        return;
    }
    const auto input = Steered(d);
    const bool aloft = !airship::Landed(HeightAboveGround(ref, origin) * kGameToHavok, d.flight.air);
    StepEngine(d, ref, d.config->fuelRate, std::abs(d.throttle), delta, fuel::EngineWorks(Controlled(d), aloft, d.flight.air.Way() * 3.6F));
    d.throttle = d.powered && !d.landing ? airship::Telegraph(-input.positionY) : 0.0F;
    if (d.throttle != 0 || d.flight.air.Way() == 0) d.stopping = false;
    float climb = d.powered ? float(d.climb) - float(d.descend) : 0.0F;
    if (d.landing) climb = airship::LandClimb(climb, d.flight.air);
    airship::Controls controls{d.throttle, input.positionX, climb, d.boostHeld, d.powered && !d.landing, d.stopping};
    if (d.copilot && controls.coast && !d.stopping) {
        controls.turn = d.course.Turn(Heading(chassis.c1));
        controls.climb = d.course.Lift(d.config->airship->climb, d.config->airship->sink);
    }
    const float height = StepAirship(d.flight, ref, root, *d.config, controls, EngineRuns(d), airship::kClear, chassis, origin, delta, false, d.hookDrop);
    if (d.landing && airship::Landed(height, d.flight.air)) {
        d.landing = false;
        Notify(i18n::Text("Landed").c_str());
    }
    speedKmh = d.flight.air.Way() * 3.6F;
}

// An airship's engine loops (its catalog `motor` and `flight`) while its engines run, pitched by the telegraph's size
// over their `pitch`; stopped with their stop sound.
void FlightSounds(Flight& f, const Config& config, RE::TESObjectREFR& ref, RE::NiAVObject* at, float telegraph, bool on)
{
    const auto& assets = AssetsOf(*ConfigOf(&ref));
    const bool ridden = drive && &f == &drive->flight;
    if (on) RehearLoops(f.loops, f.loopsRidden, ridden, assets, at);
    for (const char* name : {"motor", "flight"}) {
        const auto sound = config.sounds.find(name);
        const auto forms = assets.sounds.find(name);
        if (sound == config.sounds.end() || forms == assets.sounds.end()) continue;
        auto loop = f.loops.find(name);
        if (!on) {
            if (loop == f.loops.end()) continue;
            loop->second.Stop();
            f.loops.erase(loop);
            StartSound(forms->second.stop, at, ridden);
            continue;
        }
        if (loop == f.loops.end()) loop = f.loops.emplace(name, StartSound(forms->second.start, at, ridden)).first;
        const auto range = sound->second.pitch.value_or(kEnginePitch);
        loop->second.SetFrequency(range[0] + (range[1] - range[0]) * std::min(std::abs(telegraph), 1.0F));
    }
}

// --- Planned routes (Fusion Map) ----------------------------------------------------------------------------
//
// Plan route in an airship's vehicle menu opens Fusion Map to pick a destination; the ship then climbs to cruise height,
// turns and flies there by itself (AirshipRules.h Pilot), and comes down until its deck touches the ground. A route to
// another worldspace climbs, then jumps: the player aboard goes through the engine's loading screen (teammates follow
// them, as the engine brings them along), and the ship is set at cruise height over the destination once its cells
// load. It flies only while its 3D is loaded. Taking the helm or Cancel route ends it.
// A vertibird landed has Plan route too, with a companion along who can fly it (gunner::MayPilot): once the player is
// aboard the companion takes the controls and flies them there in this worldspace, and lands (StepRoute, RouteCourse).

constexpr float kRouteMapSeconds = 2.0F;

// Rocket ships and flying cars come down only where they may (rotor::MayLand, the cushion): no route lands them.
bool RoutedRotor(const Config& c) { return c.rotor && !RocketShip(c) && !FlyingCar(c); }

// A companion near the player who could fly `vehicle` on a planned route: at a door gun's place, or in the passenger seat.
bool PilotNear(const RE::TESObjectREFR& vehicle)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    const auto* config = ConfigOf(&vehicle);
    // Companions board nothing with bPassengers off.
    if (!player || !config || !passengers) return false;
    static auto* person = fusionframework::forms::LookupForm<RE::BGSKeyword>(0x013794, "Fallout4.esm");
    // BoardGunners' test: a gun of the catalog's with its weapon.
    const auto& guns = AssetsOf(*config).doorGuns;
    const bool manned = !config->gunners.empty() && std::ranges::any_of(guns, [](const auto& gun) { return gun.form != nullptr; });
    static const Drive nobody;
    return std::ranges::any_of(FindCompanions(nobody, *player), [&](RE::Actor* actor) {
        const auto* npc = actor->GetNPC();
        const bool isPerson = npc && npc->formRace && npc->formRace->HasKeyword(person) && !IsDog(*actor);
        return !TeamDrives(*actor) && gunner::MayPilot(isPerson, RE::PowerArmor::ActorInPowerArmor(*actor), manned);
    });
}
// How far past the bow the route reads the ground it climbs over (game units, ~70 m): inside the loaded cells.
constexpr float kLookAhead = 5000.0F;
// A jump with no height of its own (a spot, not a location) puts the player this high (game units), held there until
// the destination's ground is picked; given up on after kJumpWaitSeconds.
constexpr float kJumpHeight = 20000.0F;
constexpr float kGroundWaitSeconds = 10.0F, kJumpWaitSeconds = 60.0F;
constexpr float kCountdownSeconds = 10.0F;
// The player is held on the deck a moment after the ship is set down, while its keyframed hull catches up with the 3D.
constexpr float kSettleSeconds = 0.5F;

// The top of the ground, statics, trees, props or water over (at.x, at.y), picked from high above `at`.
std::optional<float> GroundTop(RE::TESObjectCELL& cell, Vec3 at)
{
    constexpr float kSpan = 30000.0F;
    constexpr auto layer = [](RE::COL_LAYER l) { return 1ULL << std::to_underlying(l); };
    // Water is looked for no higher than this over the ground, under the engine's ceiling, or just over the cell's own
    // level where its sea is deeper.
    constexpr float kDeepest = 4000.0F, kOverSea = 100.0F;
    constexpr std::uint64_t kLayers = layer(RE::COL_LAYER::kStatic) | layer(RE::COL_LAYER::kTerrain) | layer(RE::COL_LAYER::kGround) |
        layer(RE::COL_LAYER::kTrees) | layer(RE::COL_LAYER::kProps);
    auto* world = cell.GetbhkWorld();
    auto* np = world ? world->m_worldNP.get() : nullptr;
    if (!np) return std::nullopt;
    std::uint32_t body = 0;
    // An aircraft can be higher over its ground than the span.
    const Vec3 end{at.x, at.y, std::min(at.z, 0.0F) - kSpan};
    auto hit = PickOn(cell, at + kUp * kSpan, end, kLayers, &body);
    // The engine boxes in the loaded cells with bodies of no layer, the ceiling 200 m over the highest land: it is not ground.
    const auto& bodies = np->m_bodyManager.m_bodies;
    if (hit && body < static_cast<std::uint32_t>(bodies.size()) && !(bodies[body].m_collisionFilterInfo & 0x7F)) hit = PickOn(cell, *hit - kUp * 1000.0F, end, kLayers);
    if (!hit) return std::nullopt;
    const float reach = std::max(kDeepest, cell.GetExteriorWaterHeight() + kOverSea - hit->z);
    return WaterSurface(cell, *hit, reach, 0.0F).value_or(hit->z);
}

// The player through a loading screen into another worldspace.
void MoveTo(RE::TESObjectREFR& ref, RE::TESWorldSpace& world, Vec3 at, const RE::NiPoint3& angle)
{
    MoveObjectTo(ref, nullptr, &world, at, angle);
}

RE::TESObjectCELL* WorldCellAt(RE::TESWorldSpace& world, Vec3 at)
{
    if (const auto found = world.cellMap.find(ExteriorCellKey(at)); found != world.cellMap.end() && found->second) return found->second;
    static REL::Relocation<RE::TESObjectCELL* (*)(RE::TESWorldSpace*, std::int32_t, std::int32_t)> loadCell{ids::WorldLoadCell};
    const auto [x, y] = ExteriorCell(at);
    return loadCell(&world, x, y);
}

// `over`: how far above the hull still counts, as a jump on its top deck.
bool Aboard(const RE::TESObjectREFR& who, const Airship& a, Vec3 origin, const Basis& chassis, float over = 0.0F)
{
    const Vec3 p = chassis.ApplyInverse(ToVec(who.data.location) - origin);
    return p.x >= a.hullMin.x && p.x <= a.hullMax.x && p.y >= a.hullMin.y && p.y <= a.hullMax.y && p.z >= a.hullMin.z && p.z <= a.hullMax.z + over;
}

// The hull box alone also matches the same coordinates in another worldspace.
bool AboardShip(const RE::TESObjectREFR& who, const RE::TESObjectREFR& ship, const Airship& a, float over = 0.0F)
{
    const auto* at = who.GetParentCell();
    const auto* shipCell = ship.GetParentCell();
    return at && shipCell && at->worldSpace == shipCell->worldSpace && Aboard(who, a, ToVec(ship.data.location), RotateZ(-ship.data.angle.z), over);
}

RE::NiPointer<RE::NiNode> CrossingModel(RE::NiAVObject& root);
void DetachCrossingModel(RE::NiNode* model);

void EndVoyage(const std::string& note)
{
    if (!voyage) return;
    DetachCrossingModel(voyage->model.get());
    maplink::HideRoute(voyage->ship);
    if (auto* ship = RE::TESForm::GetFormByID<RE::TESObjectREFR>(voyage->ship); ship && ConfigOf(ship) && ConfigOf(ship)->airship) {
        FlightSounds(voyage->flight, *ConfigOf(ship), *ship, ship->Get3D(), 0.0F, false);
        PushHull(*ship, {}, 0.0F);
    }
    // Of a ship gone mid-crossing: held at the listener (PrepareDeck), they would play on.
    ForgetLoops(voyage->flight.loops);
    if (auto* player = RE::PlayerCharacter::GetSingleton(); player && voyage->riding)
        if (auto* controller = ControllerOf(*player)) controller->fakeSupport = false;
    if (auto* smoke = voyage->signal ? RE::TESForm::GetFormByID<RE::TESObjectREFR>(voyage->signal) : nullptr) Remove(smoke->GetHandle());
    voyage.reset();
    if (!note.empty()) Notify(note.c_str());
}

RE::TESObjectREFR* HomeShip();

// Power armor standing on the home ship's decks (its frames, and any the player parked), by its place in the ship's frame.
struct DeckArmor {
    std::uint32_t id = 0;
    Spot spot;
};
std::vector<DeckArmor> deckArmor;
float deckArmorTimer = 0;

void PrepareDeck(Voyage& v, RE::PlayerCharacter& player, RE::TESObjectREFR& ship, RE::TESWorldSpace& world, Vec3 deck, Vec3 riding, const Basis& chassis)
{
    if (const auto* config = ConfigOf(&ship)) {
        // Over a border there is no loading screen: its engines are heard on until it is there (Arrive).
        auto* root = ship.Get3D();
        if (v.crossing && root) HoldLoops(v.flight.loops, AssetsOf(*config), *root);
        else FlightSounds(v.flight, *config, ship, root, 0.0F, false);
    }
    v.riding = riding;
    v.arriving = v.settled = 0;
    static const Drive nobody;
    v.crew.clear();
    for (const auto* companion : FindCompanions(nobody, player)) v.crew.push_back(companion->GetFormID());
    if (const auto* cell = ship.GetParentCell(); cell && InSky(*cell)) UpdateParentCell(&ship);
    // Ahead of the player: once this world unloads, a temporary reference is out of memory and cannot be moved.
    if (&ship == HomeShip())
        for (const auto& one : deckArmor)
            if (auto* ref = RE::TESForm::GetFormByID<RE::TESObjectREFR>(one.id); ref && !ref->IsDeleted() && !ref->IsDisabled())
                MoveTo(*ref, world, deck + chassis.Apply(one.spot.at - riding), {0, 0, ship.data.angle.z + one.spot.heading});
}

std::uint32_t CrossDeck(std::uint32_t destination, float x, float y, float z)
{
    if (!voyage || !voyage->waypoint || voyage->taxi || voyage->riding || drive) return 0;
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* ship = RE::TESForm::GetFormByID<RE::TESObjectREFR>(voyage->ship);
    auto* world = RE::TESForm::GetFormByID<RE::TESWorldSpace>(destination);
    const auto* config = ship ? ConfigOf(ship) : nullptr;
    if (!player || !world || !config || !config->airship || !AboardShip(*player, *ship, *config->airship)) return 0;
    const auto chassis = RotateZ(-ship->data.angle.z);
    const auto riding = chassis.ApplyInverse(ToVec(player->data.location) - ToVec(ship->data.location));
    voyage->crossing = destination;
    if (auto* root = ship->Get3D()) {
        voyage->model = CrossingModel(*root);
        if (voyage->model) voyage->model->local.translate = ToNi(Vec3{x, y, z} - chassis.Apply(riding));
    }
    PrepareDeck(*voyage, *player, *ship, *world, {x, y, z}, riding, chassis);
    return voyage->ship;
}

void Jump(Voyage& v, RE::PlayerCharacter& player, RE::TESObjectREFR& ship, Vec3 origin, const Basis& chassis)
{
    auto* world = RE::TESForm::GetFormByID<RE::TESWorldSpace>(v.to.world);
    const Vec3 riding = chassis.ApplyInverse(ToVec(player.data.location) - origin);
    const Vec3 deck = Vec3{v.to.x, v.to.y, v.to.z ? *v.to.z + airship::kCruiseHeight * kHavokToGame : kJumpHeight} + chassis.Apply(riding);
    if (!world || !WorldCellAt(*world, deck)) {
        spdlog::warn("vehicles: worldspace {:08X} has no cell at {:.0f} {:.0f}", v.to.world, deck.x, deck.y);
        return EndVoyage(i18n::Format("{} cannot reach that world.", garage::DisplayName(ship)));
    }
    spdlog::info("vehicles: {:08X} jumps to worldspace {:08X} at {:.0f} {:.0f}", ship.GetFormID(), v.to.world, v.to.x, v.to.y);
    PrepareDeck(v, player, ship, *world, deck, riding, chassis);
    MoveTo(player, *world, deck, player.data.angle);
}

// After a jump: the player waits in the air for the destination's cells, then the ship is set at cruise height over
// the destination with the player where they stood on it, and flies the rest of the route.
void Arrive(Voyage& v, RE::PlayerCharacter& player, RE::TESObjectREFR& ship, float delta)
{
    v.arriving += delta;
    auto* world = RE::TESForm::GetFormByID<RE::TESWorldSpace>(v.crossing ? v.crossing : v.to.world);
    auto* cell = player.GetParentCell();
    if (!world || !cell || cell->worldSpace != world || !cell->GetbhkWorld()) {
        // Something else took the player elsewhere: they would hear the held engines there.
        if (v.arriving > kGroundWaitSeconds) ForgetLoops(v.flight.loops);
        if (v.arriving > kJumpWaitSeconds) EndVoyage(i18n::Format("{} could not cross to that world.", garage::DisplayName(ship)));
        return;
    }
    HoldRider(player);
    const float heading = ship.data.angle.z;
    if (!v.landing) {
        if (v.crossing) {
            v.landing = v.model ? ToVec(v.model->local.translate) : ToVec(player.data.location) - RotateZ(-heading).Apply(*v.riding);
        } else {
            const auto ground = GroundTop(*cell, {v.to.x, v.to.y, 0});
            if (!ground && v.arriving < kGroundWaitSeconds) return;
            v.landing = Vec3{v.to.x, v.to.y, ground.value_or(v.to.z.value_or(0.0F)) + airship::kCruiseHeight * kHavokToGame};
        }
        MoveTo(ship, *world, *v.landing, {0, 0, heading});
    }
    player.SetPosition(ToNi(*v.landing + RotateZ(-heading).Apply(*v.riding)), true);
    auto* root = ship.Get3D();
    if (!root) {
        if (v.arriving > kJumpWaitSeconds) EndVoyage(i18n::Format("{} could not cross to that world.", garage::DisplayName(ship)));
        return;
    }
    PlaceAirship(v.flight.grid, ship, *root, *v.landing, heading);
    if (v.model) {
        if (auto* fade = root->IsFadeNode())
            fade->currentFade = fade->currentDecalFade = fade->previousMaxA = 1.0F;
        DetachCrossingModel(v.model.get());
        v.model.reset();
    }
    if ((v.settled += delta) < kSettleSeconds && (!v.crossing || !HullBody(ship))) return;
    if (auto* controller = ControllerOf(player)) controller->fakeSupport = false;
    spdlog::info("vehicles: {:08X} arrived in worldspace {:08X} at {:.0f} {:.0f} {:.0f}", ship.GetFormID(), world->GetFormID(), v.landing->x, v.landing->y, v.landing->z);
    // Taken over here, not by StepAirship, which starts the loops of a 3D new to it afresh.
    for (auto& [name, loop] : v.flight.loops) FollowVoice(name, loop, *root);
    v.flight.root = root;
    v.flight.props.clear();
    v.flight.jets.clear();
    // The engine brings along whom it will, but to no deck: the ship was not there yet.
    constexpr float kOnDeck = 400.0F;
    BringTeam(player, std::exchange(v.crew, {}), kOnDeck);
    v.riding.reset();
    v.landing.reset();
    v.crossing = v.legWorld = 0;
    v.waypoint.reset();
    v.leg = airship::Leg::kCruise;
}

void StepTaxi(RE::PlayerCharacter& player, RE::TESObjectREFR& ship, Voyage& v, float delta);

void Voyaging(RE::PlayerCharacter& player, float delta)
{
    if (!voyage) return;
    auto& v = *voyage;
    const auto countdown = std::exchange(v.countdown, std::nullopt);
    auto* ship = RE::TESForm::GetFormByID<RE::TESObjectREFR>(v.ship);
    const auto* config = ship && !ship->IsDeleted() && !ship->IsDisabled() ? ConfigOf(ship) : nullptr;
    // A save in a temporary exterior cell can reload in the engine's fallback interior without the taxi.
    if (v.taxi && !v.boarding && !drive && player.GetParentCell()->IsInterior()) {
        if (!player.GetParentCell()->IsAttached()) return;
        auto* world = RE::TESForm::GetFormByID<RE::TESWorldSpace>(v.to.world);
        const Vec3 pad{v.to.x, v.to.y, *v.to.z};
        if (!world || !WorldCellAt(*world, pad)) return EndVoyage(i18n::Text("Vertibird taxi cancelled."));
        spdlog::info("vehicles: recovering saved taxi {:08X} from interior {:08X} at pad in {:08X}", v.ship, player.GetParentCell()->GetFormID(), v.to.world);
        if (config && RoutedRotor(*config)) Remove(ship->GetHandle());
        fuel::ForgetEngine(v.ship);
        EndVoyage(i18n::Format("Arrived at {}.", v.to.name));
        MoveTo(player, *world, pad, player.data.angle);
        return;
    }
    if (!config || !(config->airship || RoutedRotor(*config)) || Destroyed(*ship)) return EndVoyage({});
    // A vertibird is flown from the player's drive (RouteCourse).
    if (!config->airship) {
        if ((v.mapTimer -= delta) <= 0) {
            v.mapTimer = kRouteMapSeconds;
            maplink::ShowRoute(*ship, v.to);
        }
        if (v.taxi) StepTaxi(player, *ship, v, delta);
        return;
    }
    if (drive && !drive->standing && drive->handle == ship->GetHandle()) return;
    if (v.riding) return Arrive(v, player, *ship, delta);
    if ((v.mapTimer -= delta) <= 0) {
        v.mapTimer = kRouteMapSeconds;
        maplink::ShowRoute(*ship, v.to);
    }
    auto* root = ship->Get3D();
    auto* cell = ship->GetParentCell();
    // As Adrift: flown on under a player held still in the air, it left them to fall off its deck (player report 2026-12-18).
    if (!root || !cell || cell->IsInterior() || !cell->GetbhkWorld() || !OverLoadedGround(*cell, ToVec(ship->data.location)) || homeHeld) {
        PushHull(*ship, {}, 0.0F);
        // Held for a moment with the player on its deck, it is in sight with its engines running.
        if (!root || !homeHeld) FlightSounds(v.flight, *config, *ship, root, 0.0F, false);
        // A tower's recall is waited for, so it comes on out of sight; other routes go on while the player is indoors, so
        // they come out to it where it has got to (the user's request, 2026-12-16), and otherwise wait for them.
        const auto* inside = player.GetParentCell();
        if (v.berth || (!v.signal && inside && inside->IsInterior())) FlyUnseen(v, *ship, config->airship->cruise, delta);
        return;
    }
    const auto& a = *config->airship;
    Basis chassis = FromNi(root->world.rotate);
    Vec3 origin = ToVec(ship->data.location);
    const bool hulled = HullPose(*ship, v.flight.air, chassis, origin);
    const auto world = cell->worldSpace ? cell->worldSpace->GetFormID() : 0;
    const bool here = world == v.to.world;
    if (world != v.legWorld) {
        v.legWorld = world;
        v.waypoint.reset();
        const auto* atlas = fusionframework::api::Find<FusionWorld_Api>(kFusionWorldApi);
        if (!here && !v.signal && !v.berth && FUSIONFRAMEWORK_API_HAS(atlas, setDeckTransfer) && atlas->setDeckTransfer) {
            v.waypoint = taxi::Next(FlightRegions(), world, v.to.world);
            if (v.waypoint) {
                atlas->setDeckTransfer(CrossDeck);
                spdlog::info("vehicles: {:08X} flies from {:08X} via {:.0f} {:.0f} toward {:08X}", v.ship, world, v.waypoint->x, v.waypoint->y, v.to.world);
            }
        }
    }
    if (v.waypoint && (drive || player.DoGetSitSleepState() != RE::SIT_SLEEP_STATE::kNormal || !AboardShip(player, *ship, a))) {
        PushHull(*ship, {}, 0.0F);
        v.flight.air = {};
        FlightSounds(v.flight, *config, *ship, root, 0.0F, false);
        if (!std::exchange(v.waitTold, true))
            Notify(i18n::Format("{} waits for you aboard before it leaves this world.", garage::DisplayName(*ship)).c_str());
        return;
    }
    const bool flying = here || v.waypoint;
    // A save loads the ship where it was: a leg for the other side of the jump climbs again from there.
    if (flying ? v.leg == airship::Leg::kJump : v.leg != airship::Leg::kJump) v.leg = airship::Leg::kClimb;
    const float heading = Heading(chassis.c1);
    const Vec3 forward{std::sin(heading), std::cos(heading), 0}, right{forward.y, -forward.x, 0};
    // Nothing picked under it (cells still loading): held where it is.
    // Coming down over a signal, what it hovers over is the smoke.
    const bool overSignal = v.signal && v.leg == airship::Leg::kDescend && v.to.z;
    const float ground = overSignal ? *v.to.z : GroundTop(*cell, origin).value_or(origin.z - airship::kCruiseHeight * kHavokToGame);
    float top = ground;
    for (const float past : {a.hullMax.y, a.hullMax.y + kLookAhead})
        for (const float aside : {a.hullMin.x, 0.0F, a.hullMax.x})
            if (const auto t = GroundTop(*cell, origin + forward * past + right * aside)) top = std::max(top, *t);
    // It goes over its mooring tower, which the picks beside the bow's line can miss. On its way to moor it stops short of it.
    const auto* dock = here && !v.berth ? DockTower(*ship) : nullptr;
    if (dock && (!dock->GetParentCell() || dock->GetParentCell()->worldSpace != cell->worldSpace)) dock = nullptr;
    if (dock && std::hypot(dock->data.location.x - origin.x, dock->data.location.y - origin.y) < airship::kTowerNear)
        top = std::max(top, dock->data.location.z + airship::kTowerTop);
    const auto goal = v.waypoint.value_or(taxi::Waypoint{v.to.x, v.to.y});
    Vec3 offset = Vec3{goal.x - origin.x, goal.y - origin.y, 0} * kGameToHavok;
    // Its bow and the stand-off clear of the tower, whichever way it comes: it berths from there.
    constexpr float kTowerRoom = 6600.0F;
    if (v.berth && here) offset = airship::ShortOf(offset, kTowerRoom * kGameToHavok);
    auto course = airship::Pilot(v.leg, offset, flying, heading, (origin.z - ground) * kGameToHavok, (top - ground) * kGameToHavok, v.flight.air, a,
        v.signal || v.berth);
    v.leg = course.leg;
    if (dock && airship::HeldByTower(v.leg, origin, a.hullMin.z, ToVec(dock->data.location))) course.controls = {.climb = 1.0F};
    if (auto* tower = v.berth && here && v.leg == airship::Leg::kDescend ? RE::TESForm::GetFormByID<RE::TESObjectREFR>(v.berth) : nullptr;
        tower && StartBerth(*ship, tower))
        return;
    if (v.signal && v.leg == airship::Leg::kDescend && (origin.z - ground) * kGameToHavok <= airship::kSignalHeight) {
        spdlog::info("vehicles: {:08X} hovers at {:.0f}, over {:.0f}", v.ship, origin.z, ground);
        return EndVoyage(i18n::Format("{} is overhead. Look up at it to go aboard.", garage::DisplayName(*ship)));
    }
    if (v.leg == airship::Leg::kArrived) return EndVoyage(i18n::Format("{} has arrived.", garage::DisplayName(*ship)));
    if (v.leg == airship::Leg::kJump) {
        // Seated (a bench, a docked vertibird) the loading screen would take the player and leave the seat behind.
        if (Aboard(player, a, origin, chassis) && !drive && player.DoGetSitSleepState() == RE::SIT_SLEEP_STATE::kNormal) {
            v.countdown = countdown.value_or(kCountdownSeconds + delta) - delta;
            if (*v.countdown <= 0.0F) {
                v.countdown.reset();
                return Jump(v, player, *ship, origin, chassis);
            }
        } else if (!std::exchange(v.waitTold, true)) {
            spdlog::info("vehicles: {:08X} waits for the player to come aboard", ship->GetFormID());
            Notify(i18n::Format("{} waits for you aboard before it leaves this world.", garage::DisplayName(*ship)).c_str());
        }
    }
    // On its way to moor it comes in with an empty reactor too, as over a signal (Recall): nobody could fill it up there.
    const bool powered = !config->fuel || fuel::Burn(*ship, config->fuelRate, std::abs(course.controls.telegraph), delta, *config) > 0.0F || v.berth;
    if (!powered) course.controls = {};
    StepAirship(v.flight, *ship, *root, *config, course.controls, powered, course.room, chassis, origin, delta, hulled);
}

void ShowCountdown()
{
    static bool shown = false;
    const bool show = voyage && voyage->countdown;
    if (!show && !shown) return;
    shown = show;
    if (!show) return ui::Announce({}, settings::HudLook());
    const auto* world = RE::TESForm::GetFormByID<RE::TESWorldSpace>(voyage->to.world);
    const char* name = world ? world->GetFullName() : nullptr;
    const int seconds = static_cast<int>(std::ceil(*voyage->countdown));
    ui::Announce(i18n::Format("Crossing to {} in {}", std::string(name && *name ? name : voyage->to.name.c_str()), seconds), settings::HudLook());
}

void EndDrift()
{
    if (!drifter) return;
    if (auto* ship = RE::TESForm::GetFormByID<RE::TESObjectREFR>(drifter->ship); ship && ConfigOf(ship)) {
        FlightSounds(drifter->flight, *ConfigOf(ship), *ship, ship->Get3D(), 0.0F, false);
        PushHull(*ship, {}, 0.0F);
    }
    drifter.reset();
}

// A new order for the ship calls off its glide onto a berth, which would go on placing it each frame.
void EndBerth(const RE::TESObjectREFR& ship)
{
    if (!berthing || berthing->ship != ship.GetFormID()) return;
    PushHull(ship, {}, 0.0F);
    berthing.reset();
}

// The airship flies on without its pilot (Adrift), its engine loops with it.
void LeaveHelm(Drive& d)
{
    const auto ref = d.handle.get();
    if (!d.config->airship || !ref || Destroyed(*ref)) return;
    const bool landing = std::exchange(d.landing, false);
    if (!landing && d.flight.air.Way() < airship::kStopped) return;
    EndDrift();
    drifter = Drifter{ref->GetFormID(), std::exchange(d.flight, {}), landing, d.stopping};
}

void Adrift(float delta)
{
    if (!drifter) return;
    auto& f = *drifter;
    auto* ship = RE::TESForm::GetFormByID<RE::TESObjectREFR>(f.ship);
    const auto* config = ship && !ship->IsDeleted() && !ship->IsDisabled() ? ConfigOf(ship) : nullptr;
    if (!config || Destroyed(*ship)) return EndDrift();
    auto* root = ship->Get3D();
    const auto* cell = ship->GetParentCell();
    // Out of sight it waits where it is, and while a player just set on its deck is held there.
    if (!root || !cell || cell->IsInterior() || !cell->GetbhkWorld() || !OverLoadedGround(*cell, ToVec(ship->data.location)) || homeHeld) {
        PushHull(*ship, {}, 0.0F);
        return FlightSounds(f.flight, *config, *ship, root, 0.0F, false);
    }
    Basis chassis = FromNi(root->world.rotate);
    Vec3 origin = ToVec(ship->data.location);
    const bool hulled = HullPose(*ship, f.flight.air, chassis, origin);
    const bool powered = !config->fuel || fuel::Burn(*ship, config->fuelRate, 0.0F, delta, *config) > 0.0F;
    const float climb = f.landing ? airship::LandClimb(0.0F, f.flight.air) : 0.0F;
    const float height = StepAirship(f.flight, *ship, *root, *config, {.climb = climb, .coast = powered && !f.landing, .stop = f.stopping}, powered,
        airship::kClear, chassis, origin, delta, hulled);
    if (f.landing ? !airship::Landed(height, f.flight.air) : f.flight.air.Way() >= airship::kStopped || f.flight.air.climb != 0 || f.flight.air.yaw != 0) return;
    if (f.landing) Notify(i18n::Text("Landed").c_str());
    EndDrift();
}

void StartVoyage(RE::TESObjectREFR& ship, maplink::Destination to)
{
    const auto id = ship.GetFormID();
    Flight kept;
    if (voyage && voyage->ship == id) kept = std::move(voyage->flight);
    else EndVoyage({});
    if (drifter && drifter->ship == id) {
        kept = std::move(drifter->flight);
        drifter.reset();
    }
    EndBerth(ship);
    const auto name = garage::DisplayName(ship);
    Notify((to.name.empty() ? i18n::Format("{} sets course for the marked spot.", name) : i18n::Format("{} sets course for {}.", name, to.name)).c_str());
    spdlog::info("vehicles: {:08X} sets course for worldspace {:08X} at {:.0f} {:.0f}", id, to.world, to.x, to.y);
    voyage = Voyage{.ship = id, .to = std::move(to), .flight = std::move(kept), .mapTimer = kRouteMapSeconds};
    owned::Drive(ship);
    maplink::ShowRoute(ship, voyage->to);
}

void PlanRoute(RE::TESObjectREFR& ship)
{
    if (const auto* config = ConfigOf(&ship); config && !config->airship && !PilotNear(ship))
        return Notify(i18n::Format("{} needs a companion along who can fly it.", garage::DisplayName(ship)).c_str());
    maplink::PickDestination(garage::DisplayName(ship), [id = ship.GetFormID()](std::optional<maplink::Destination> to) {
        auto* ref = RE::TESForm::GetFormByID<RE::TESObjectREFR>(id);
        const auto* config = to && ref ? ConfigOf(ref) : nullptr;
        if (!config || !(config->airship || RoutedRotor(*config)) || Destroyed(*ref)) return;
        if (!config->airship) {
            const auto* cell = ref->GetParentCell();
            if (!cell || !cell->worldSpace || cell->worldSpace->GetFormID() != to->world)
                return Notify(i18n::Format("{} cannot reach that world.", garage::DisplayName(*ref)).c_str());
            StartVoyage(*ref, std::move(*to));
            return Notify(i18n::Text("Get in: your companion flies you there and lands.").c_str());
        }
        if (drive && !drive->standing && drive->handle == ref->GetHandle()) drive->routeTo = std::move(to);
        else StartVoyage(*ref, std::move(*to));
    });
}

constexpr std::uint32_t kVoyageRecord = 'VOYG';

void SaveVoyage(const F4SE::SerializationInterface* serial)
{
    if (!voyage || !serial->OpenRecord(kVoyageRecord, 7)) return;
    const auto& v = *voyage;
    // Mid-jump the player waits in the air where the save puts them: the load holds them there and arrives again.
    const auto leg = static_cast<std::uint8_t>(v.leg);
    const std::uint8_t hasZ = v.to.z.has_value(), hasRiding = v.riding.has_value();
    const Vec3 riding = v.riding.value_or(Vec3{});
    const auto name = std::string_view(v.to.name).substr(0, 255);
    const auto length = static_cast<std::uint8_t>(name.size());
    serial->WriteRecordData(v.ship);
    serial->WriteRecordData(v.to.world);
    serial->WriteRecordData(v.to.x);
    serial->WriteRecordData(v.to.y);
    serial->WriteRecordData(hasZ);
    serial->WriteRecordData(v.to.z.value_or(0.0F));
    serial->WriteRecordData(leg);
    serial->WriteRecordData(length);
    serial->WriteRecordData(name.data(), length);
    serial->WriteRecordData(v.signal);
    serial->WriteRecordData(v.berth);
    serial->WriteRecordData(hasRiding);
    serial->WriteRecordData(riding.x);
    serial->WriteRecordData(riding.y);
    serial->WriteRecordData(riding.z);
    // The followers a jump fetches to the deck on arrival, besides B21_Teams members.
    const auto crew = static_cast<std::uint32_t>(v.crew.size());
    serial->WriteRecordData(crew);
    for (const auto id : v.crew) serial->WriteRecordData(id);
    serial->WriteRecordData(static_cast<std::uint8_t>(v.taxi));
    serial->WriteRecordData(v.crossing);
}

bool LoadVoyage(const F4SE::SerializationInterface* serial, std::uint32_t type, std::uint32_t version, std::uint32_t size)
{
    if (type != kVoyageRecord) return false;
    if (version < 1 || version > 7) return true;
    CoSaveReader record{*serial, size};
    Voyage v;
    std::uint8_t hasZ = 0, leg = 0, length = 0, hasRiding = 0;
    Vec3 riding;
    float z = 0;
    if (!record.Read(v.ship, v.to.world, v.to.x, v.to.y, hasZ, z, leg, length) || length > record.remaining ||
        hasZ > 1 || !std::isfinite(v.to.x) || !std::isfinite(v.to.y) || (hasZ && !std::isfinite(z)))
        return true;
    v.to.name.resize(length);
    if (!record.Bytes(v.to.name.data(), length)) return true;
    if (version >= 2 && !record.Read(v.signal)) return true;
    if (version >= 3 && !record.Read(v.berth)) return true;
    if (version >= 4 && (!record.Read(hasRiding, riding.x, riding.y, riding.z) || hasRiding > 1 ||
        (hasRiding && (!std::isfinite(riding.x) || !std::isfinite(riding.y) || !std::isfinite(riding.z)))))
        return true;
    std::uint32_t crew = 0;
    if (version >= 5 && (!record.Read(crew) || crew > record.remaining / sizeof(RE::TESFormID))) return true;
    for (std::uint32_t i = 0; i < crew; ++i) {
        RE::TESFormID id = 0;
        if (!record.Read(id)) return true;
        if (const auto resolved = serial->ResolveFormID(id)) v.crew.push_back(*resolved);
    }
    std::uint8_t taxi = 0;
    if (version >= 6 && (!record.Read(taxi) || taxi > 1 || (taxi && !hasZ))) return true;
    v.taxi = taxi != 0;
    if (version >= 7 && !record.Read(v.crossing)) return true;
    if (v.crossing) {
        const auto crossing = serial->ResolveFormID(v.crossing);
        if (!crossing || !hasRiding || v.taxi) return true;
        v.crossing = *crossing;
    }
    // Before v4 a mid-jump route was saved as a climb, without the player's spot on the deck.
    if (hasRiding) v.riding = riding;
    if (v.berth) v.berth = serial->ResolveFormID(v.berth).value_or(0);
    const auto ship = serial->ResolveFormID(v.ship);
    const auto world = serial->ResolveFormID(v.to.world);
    // A ship or worldspace from a plugin no longer loaded ends the route.
    if (!ship || !world || leg > std::to_underlying(airship::Leg::kDescend)) return true;
    v.ship = *ship;
    v.to.world = *world;
    if (hasZ) v.to.z = z;
    v.leg = static_cast<airship::Leg>(leg);
    // Fusion Map clears its routes on a load: the line goes again on the first frame.
    voyage = std::move(v);
    return true;
}

// --- Docked aircraft --------------------------------------------------------------------------------------------
//
// L in the air near one of an airship's docks (catalog `airship.docks`), or of a carrier's (`ferry.docks`), flies an aircraft
// with a `dock` entry into it (DockRules.h), keyframed and moved with the ship from then on, whoever or whatever flies it. The climb key casts off.

struct Mooring {
    std::uint32_t ship = 0, vehicle = 0;
    std::uint8_t dock = 0;
    float time = dock::kDocked;
    // 1 docking, -1 leaving, 0 docked.
    int way = 0;
    // The flight to the path's start: from where in the ship's frame, its heading there, the seconds gone and in all.
    struct Approach {
        Spot from;
        float gone = 0, seconds = 0;
    };
    std::optional<Approach> approach;
    std::array<int, 2> grid{};
    // The 3D its folding parts were read at rest from: a reload reads them again.
    RE::NiPointer<RE::NiAVObject> root;
    std::unordered_map<std::string, std::pair<RE::NiPointer<RE::NiAVObject>, RE::NiTransform>> parts;
    std::vector<Built::GearNode> gear;
    float gearUp = 1.0F;
    RE::NiPointer<RE::NiNode> lines;
};
std::vector<Mooring> moorings;

// An airship's arm on its way down or up, its joints at rest.
struct DockArm {
    std::uint32_t ship = 0;
    std::uint8_t dock = 0;
    float down = 0;
    RE::NiPointer<RE::NiAVObject> root;
    std::vector<std::pair<RE::NiPointer<RE::NiAVObject>, RE::NiTransform>> joints;
};
std::vector<DockArm> dockArms;

Mooring* MooringOf(const RE::TESObjectREFR& vehicle)
{
    const auto found = std::ranges::find(moorings, vehicle.GetFormID(), &Mooring::vehicle);
    return found != moorings.end() ? &*found : nullptr;
}

const Dock* DockOf(const Mooring& m)
{
    const auto* ship = RE::TESForm::GetFormByID<RE::TESObjectREFR>(m.ship);
    const auto* config = ship ? ConfigOf(ship) : nullptr;
    const auto docks = config ? dock::DocksOf(*config) : std::span<const Dock>{};
    return m.dock < docks.size() ? &docks[m.dock] : nullptr;
}

#include "ShipBoats.inl"

// Whether something parked by hand on a ferry's deck is under `box` at `at` (Ferry.inl).
bool ParkedOn(const RE::TESObjectREFR& ferry, const Box& box, const Spot& at, const RE::TESObjectREFR* self);

// Whether dock `i` of `ship` is taken for a `vehicle` (none: for anything). On a flight deck a big one beside it may reach over it.
bool DockTaken(const RE::TESObjectREFR& ship, std::size_t i, const RE::TESBoundObject* vehicle, const RE::TESObjectREFR* self = nullptr)
{
    const auto docks = dock::DocksOf(*ConfigOf(&ship));
    const Box box = vehicle ? BoundsOf(*vehicle) : Box{};
    const auto& at = docks[i].at;
    return std::ranges::any_of(moorings, [&](const Mooring& m) {
        if (m.ship != ship.GetFormID()) return false;
        if (m.dock == i) return true;
        const auto* other = docks[i].deck && m.dock < docks.size() ? RE::TESForm::GetFormByID<RE::TESObjectREFR>(m.vehicle) : nullptr;
        return other && other->GetObjectReference() &&
               FootprintsOverlap(box, at.at, at.heading, BoundsOf(*other->GetObjectReference()), docks[m.dock].at.at, docks[m.dock].at.heading, 1.0F);
    }) || (docks[i].deck && ParkedOn(ship, box, at, self));
}

// Picked beside the ship, down the column its path runs in: under the helm, what is part of the ship or hangs from it can be in the way.
bool RoomUnder(RE::TESObjectREFR& ship, const Dock& dock, const Docking& docking)
{
    if (dock.davit) return ClearStern(ship, dock, docking);
    constexpr float kAbove = 300.0F;
    auto* cell = ship.GetParentCell();
    if (docking.level || dock::Stands(dock, docking) || !cell || !cell->GetbhkWorld()) return true;
    const Vec3 place = dock::Place(dock, docking, dock::kStart);
    const Vec3 at = ToVec(ship.data.location) + RotateZ(-ship.data.angle.z).Apply(place);
    const float deck = ship.data.location.z;
    std::uint64_t layers = 0;
    for (const auto layer : {RE::COL_LAYER::kStatic, RE::COL_LAYER::kTerrain, RE::COL_LAYER::kGround, RE::COL_LAYER::kTrees, RE::COL_LAYER::kProps})
        layers |= 1ULL << std::to_underlying(layer);
    const auto hit = PickOn(*cell, {at.x, at.y, deck + kAbove}, {at.x, at.y, deck - dock::kRoomUnder}, layers);
    if (hit) spdlog::info("vehicles: {:08X}'s dock has something {:.0f} under the deck", ship.GetFormID(), deck - hit->z);
    return !hit;
}

struct FreeDock {
    RE::TESObjectREFR* ship = nullptr;
    std::uint8_t index = 0;
};

bool WinchOut()
{
    if (!drive || !drive->built || !drive->built->cables) return false;
    const auto& b = *drive->built;
    return drive->lowering || drive->load || HoldsVehicle() || ToVec(b.hook->local.translate).Length() > -b.hookRest.translate.z + 0.1F;
}

// The nearest free dock whose path starts within reach of the vehicle. The top is offered only from above it, as the
// straight flight to the path's start would go through the hull: `under` is then the ship the vehicle is too low for.
std::optional<FreeDock> FindDock(RE::TESObjectREFR& vehicle, const Config& config, RE::TESObjectREFR** under = nullptr)
{
    if (WinchOut()) return std::nullopt;
    const auto& docking = *config.dock;
    auto* tes = RE::TES::GetSingleton();
    if (!tes) return std::nullopt;
    std::optional<FreeDock> best;
    float nearest = docking.davit ? dock::kDavitReach : config.plane ? dock::kPlaneReach : dock::kReach;
    const Vec3 from = ToVec(vehicle.data.location);
    tes->ForEachReferenceInRange(vehicle.data.location, nearest + 2.0F * dock::kReach, [&](RE::TESObjectREFR* ship) {
        const auto* config = ship && !ship->IsDisabled() && !ship->IsDeleted() && ship->Get3D() && !Destroyed(*ship) ? ConfigOf(ship) : nullptr;
        if (!config) return RE::BSContainer::ForEachResult::kContinue;
        const auto docks = dock::DocksOf(*config);
        for (std::size_t i = 0; i < docks.size(); ++i) {
            if (!dock::Takes(docks[i], docking)) continue;
            const bool taken = DockTaken(*ship, i, vehicle.GetObjectReference(), &vehicle);
            const Vec3 start = ToVec(ship->data.location) + RotateZ(-ship->data.angle.z).Apply(dock::Place(docks[i], docking, dock::kStart));
            if (const float far = (start - from).Length(); !taken && far < nearest) {
                if (dock::Stands(docks[i], docking) && from.z < ship->data.location.z + dock::TopOf(*config)) {
                    if (under) *under = ship;
                    continue;
                }
                nearest = far;
                best = FreeDock{ship, static_cast<std::uint8_t>(i)};
            }
        }
        return RE::BSContainer::ForEachResult::kContinue;
    });
    return best;
}

// The land key near a dock. False: there is none, so it lands.
bool DockNear(Drive& d, RE::TESObjectREFR& vehicle)
{
    const auto found = FindDock(vehicle, *d.config);
    if (!found) return false;
    auto& ship = *found->ship;
    const auto name = garage::DisplayName(ship);
    if (!RoomUnder(ship, dock::DocksOf(*ConfigOf(&ship))[found->index], *d.config->dock)) {
        if (d.config->dock->davit) {
            Notify(i18n::Text("The winch needs clear water astern.").c_str());
            return true;
        }
        Notify(i18n::Format("{} is too low to dock with.", name).c_str());
        return false;
    }
    Mooring m{.ship = ship.GetFormID(), .vehicle = vehicle.GetFormID(), .dock = found->index, .time = dock::kStart, .way = 1};
    const float heading = ship.data.angle.z;
    const Vec3 from = RotateZ(-heading).ApplyInverse(ToVec(vehicle.data.location) - ToVec(ship.data.location));
    const Vec3 start = dock::Place(*DockOf(m), *d.config->dock, dock::kStart);
    m.approach = Mooring::Approach{{from, vehicle.data.angle.z - heading}, 0.0F, 1.0F + (start - from).Length() / (d.config->plane ? dock::kPlaneApproachSpeed : dock::kApproachSpeed)};
    m.grid = ExteriorCell(ToVec(vehicle.data.location));
    m.gearUp = d.gearUp;
    Unbuild(d);
    d.felt = {};
    d.dockPrompt.clear();
    moorings.push_back(std::move(m));
    Notify(i18n::Format("Docking with {}", name).c_str());
    spdlog::info("vehicles: {:08X} docks with {:08X} at {}", vehicle.GetFormID(), ship.GetFormID(), found->index);
    return true;
}

void PutPartsBack(Mooring& m, Drive* departing = nullptr)
{
    if (m.lines && m.lines->parent) m.lines->parent->DetachChild(m.lines.get());
    if (departing && !m.gear.empty()) {
        departing->gearDown = false;
        departing->gearUp = m.gearUp;
    }
    RestoreGear(m.gear);
    m.gear.clear();
    for (auto& [name, part] : m.parts) {
        part.first->local = part.second;
        UpdateNode(part.first.get());
    }
    m.parts.clear();
    m.root.reset();
}

// The climb key on a docked vehicle.
void CastOff(Drive& d, RE::TESObjectREFR& vehicle)
{
    auto* m = MooringOf(vehicle);
    if (!m || m->way < 0 || (m->way > 0 && d.config->dock->davit)) return;
    if (m->approach) {
        d.throttle = 1.0F;
        d.launch = d.config->plane;
        PutPartsBack(*m, &d);
        std::erase_if(moorings, [id = vehicle.GetFormID()](const Mooring& one) { return one.vehicle == id; });
        return;
    }
    // It lands on the top and leaves it by different ways, so it turns back only once it stands there.
    const auto* spot = DockOf(*m);
    if (spot && dock::Stands(*spot, *d.config->dock) && m->way > 0) return;
    auto* ship = RE::TESForm::GetFormByID<RE::TESObjectREFR>(m->ship);
    if (spot && spot->launch && m->way == 0) {
        const auto docks = dock::DocksOf(*ConfigOf(ship));
        const bool blocked = std::ranges::any_of(moorings, [&](const Mooring& other) {
            return other.ship == m->ship && other.vehicle != m->vehicle && other.dock < docks.size() && dock::InLaunchPath(*spot, docks[other.dock]);
        });
        if (blocked) return Notify(i18n::Text("An aircraft ahead on the deck is in the way.").c_str());
        if (const auto* sound = SoundOf(d, "engine_start"); sound && !d.starting) d.starting.emplace(StartSound(sound->start, vehicle.Get3D(), true), 0.0F);
        d.throttle = 1.0F;
        d.launch = d.config->plane;
        PutPartsBack(*m);
        spdlog::info("vehicles: {:08X} launched from the deck of {:08X}", vehicle.GetFormID(), m->ship);
        std::erase_if(moorings, [id = vehicle.GetFormID()](const Mooring& one) { return one.vehicle == id; });
        return;
    }
    if (spot && !RoomUnder(*ship, *spot, *d.config->dock)) {
        if (spot->davit) return Notify(i18n::Text("The winch needs clear water astern.").c_str());
        return Notify(i18n::Format("{} is too low to leave the dock.", garage::DisplayName(*ship)).c_str());
    }
    m->way = -1;
    // Its loops follow once it flies (UpdateAudio).
    if (const auto* sound = SoundOf(d, "engine_start"); sound && !d.starting) d.starting.emplace(StartSound(sound->start, vehicle.Get3D(), true), 0.0F);
}

void PoseParts(Mooring& m, RE::NiAVObject& root, const Config& config, const Dock& spot, float delta)
{
    if (m.root.get() != &root) {
        m.parts.clear();
        m.gear.clear();
        if (config.rotor && !spot.davit && !dock::Stands(spot, *config.dock))
            m.gear = HingedNodes(root, config, config.landingGear, "gear");
        m.root.reset(&root);
    }
    if (!m.gear.empty()) {
        m.gearUp = m.way == 0 ? 1.0F : plane::GearTravel(m.gearUp, false, delta, config.landingGear.seconds);
        PoseGear(m.gear, m.gearUp);
    }
    static const Rotorcraft kNoRotors;
    const auto& r = config.rotor ? *config.rotor : kNoRotors;
    const auto part = [&](const std::string& name) -> std::pair<RE::NiPointer<RE::NiAVObject>, RE::NiTransform>* {
        if (const auto found = m.parts.find(name); found != m.parts.end()) return &found->second;
        auto* node = root.GetObjectByName(RE::BSFixedString(name));
        return node ? &m.parts.emplace(name, std::pair{RE::NiPointer<RE::NiAVObject>(node), node->local}).first->second : nullptr;
    };
    if (config.dock->davit) {
        for (const auto* name : {"B21Veh_OarL", "B21Veh_OarR"})
            if (auto* oar = part(name)) oar->first->local.scale = 0.001F;
        return UpdateNode(&root);
    }
    for (const auto& name : r.nacelles)
        if (auto* p = part(name)) p->first->local.rotate = ToNi(Compose(AxisRotation(Unit(r.nacelleAxis), r.hoverDeg * kDegToRad), FromNi(p->second.rotate)));
    const bool folds = !spot.deck;
    for (const auto& fold : config.dock->folds) {
        if (!folds) break;
        // A jet converted before its wings were cut has only their ailerons.
        if (fold.nodes.empty() || !part(fold.nodes.front())) continue;
        const Basis turn = AxisRotation(Unit(fold.axis), fold.deg * kDegToRad * dock::Folded(m.time));
        for (const auto& name : fold.nodes) {
            auto* p = part(name);
            if (!p) continue;
            const bool tilted = std::ranges::find(r.nacelles, name) != r.nacelles.end();
            p->first->local.rotate = ToNi(Compose(turn, FromNi(tilted ? p->first->local.rotate : p->second.rotate)));
            p->first->local.translate = ToNi(fold.pivot + turn.Apply(ToVec(p->second.translate) - fold.pivot));
        }
    }
    for (const auto& move : config.dock->moves)
        if (auto* p = folds ? part(move.node) : nullptr) {
            const auto key = dock::MoveAt(move, m.time);
            p->first->local.rotate = ToNi(Compose(AxisRotation({1, 0, 0}, key.deg * kDegToRad), FromNi(p->second.rotate)));
            p->first->local.translate = {p->second.translate.x, key.y, key.z};
        }
    const float rate = r.rpm / 60.0F * 2.0F * kPi;
    const float left = dock::SpinLeft(m.time, rate) + (m.approach ? rate * (m.approach->seconds - m.approach->gone) : 0.0F);
    const float spin = config.dock->rotorDeg * kDegToRad + (m.way < 0 ? left : -left);
    for (const auto& rotor : r.rotors)
        if (auto* p = part(rotor.node)) p->first->local.rotate = ToNi(Compose(AxisRotation(Unit(rotor.axis), spin), FromNi(p->second.rotate)));
    UpdateNode(&root);
}

void DockSounds(const Mooring& m, RE::TESObjectREFR& vehicle, const Docking& docking, float from)
{
    auto* root = vehicle.Get3D();
    const auto* spot = DockOf(m);
    if (!root || !spot) return;
    for (const auto& cue : dock::kCues) {
        const bool has = spot->deck ? false : cue.part == dock::Part::kArm ? !spot->arm.empty() : cue.part == dock::Part::kHook ? !docking.moves.empty() : !docking.folds.empty();
        if (has && cue.way == m.way && dock::Passes(cue, from, m.time))
            StartSound(fusionframework::forms::LookupForm<RE::BGSSoundDescriptorForm>(cue.sound, "Fallout4.esm"), root, Driven(vehicle));
    }
}

void MoveArms(float delta)
{
    for (const auto& m : moorings) {
        const auto* spot = DockOf(m);
        if (m.way == 0 || !spot || spot->arm.empty()) continue;
        if (std::ranges::none_of(dockArms, [&](const DockArm& a) { return a.ship == m.ship && a.dock == m.dock; })) dockArms.push_back({m.ship, m.dock});
    }
    std::erase_if(dockArms, [delta](DockArm& a) {
        auto* ship = RE::TESForm::GetFormByID<RE::TESObjectREFR>(a.ship);
        const auto* config = ship ? ConfigOf(ship) : nullptr;
        auto* root = ship ? ship->Get3D() : nullptr;
        if (!config || !config->airship || a.dock >= config->airship->docks.size() || !root) return true;
        const auto& joints = config->airship->docks[a.dock].arm;
        if (a.root.get() != root) {
            a.root.reset(root);
            a.joints.clear();
            for (const auto& joint : joints) {
                RE::NiPointer<RE::NiAVObject> node{root->GetObjectByName(RE::BSFixedString(joint.node))};
                if (!node) spdlog::warn("vehicles: {} has no arm node {}", config->editorId, joint.node);
                const auto rest = node ? node->local : RE::NiTransform{};
                a.joints.emplace_back(std::move(node), rest);
            }
        }
        const auto m = std::ranges::find_if(moorings, [&](const Mooring& one) { return one.ship == a.ship && one.dock == a.dock; });
        const auto* vehicle = m != moorings.end() ? RE::TESForm::GetFormByID<RE::TESObjectREFR>(m->vehicle) : nullptr;
        const auto* moored = vehicle ? ConfigOf(vehicle) : nullptr;
        const float way = moored && moored->dock && moored->dock->level ? dock::kLevelLift : 1.0F;
        a.down = Approach(a.down, m != moorings.end() ? way * dock::ArmDown(m->time) : 0.0F, delta / dock::kArmDown * dock::kLeaveRate);
        for (std::size_t i = 0; i < a.joints.size(); ++i) {
            auto& [node, rest] = a.joints[i];
            if (node) node->local.rotate = ToNi(Compose(AxisRotation(Unit(joints[i].axis), joints[i].deg * kDegToRad * a.down), FromNi(rest.rotate)));
        }
        if (!a.joints.empty() && a.joints.front().first) UpdateNode(a.joints.front().first.get());
        return a.down == 0.0F && (m == moorings.end() || m->way == 0);
    });
}

// One frame of one mooring; true once it has ended.
bool StepMooring(Mooring& m, float delta)
{
    auto* ship = RE::TESForm::GetFormByID<RE::TESObjectREFR>(m.ship);
    auto* vehicle = RE::TESForm::GetFormByID<RE::TESObjectREFR>(m.vehicle);
    const auto* spot = DockOf(m);
    const auto* config = vehicle ? ConfigOf(vehicle) : nullptr;
    const auto gone = [](RE::TESObjectREFR& ref) { return ref.IsDeleted() || ref.IsDisabled() || Destroyed(ref); };
    // A repaint disables the ship for a moment; one that is lost sets what stood on its deck ashore (PutAshore).
    if (spot && spot->deck && vehicle && gone(*ship) && !gone(*vehicle)) return false;
    if (spot && spot->davit && vehicle && (garage::Reloading(*ship) || garage::Reloading(*vehicle))) return false;
    if (!spot || !config || !config->dock || gone(*ship) || gone(*vehicle)) {
        if (config && config->dock && config->dock->davit && !gone(*vehicle)) Settle(m.vehicle);
        PutPartsBack(m);
        return true;
    }
    const bool driven = drive && !drive->standing && drive->handle == vehicle->GetHandle();
    if (m.way < 0 && !driven) m.way = 1;
    if (m.approach) {
        if ((m.approach->gone += delta) >= m.approach->seconds) m.approach.reset();
    } else if (m.way != 0) {
        const float from = m.time;
        if (spot->davit) m.time += m.way * 3.0F * delta;
        else {
            m.time += m.way > 0 ? delta : -dock::kLeaveRate * delta;
            DockSounds(m, *vehicle, *config->dock, from);
        }
        if (!spot->davit && m.way < 0 && m.time <= dock::kFree) {
            drive->throttle = 1.0F;
            drive->launch = config->plane;
            PutPartsBack(m, &*drive);
            spdlog::info("vehicles: {:08X} left its dock", m.vehicle);
            return true;
        }
    }
    auto* cell = ship->GetParentCell();
    auto* world = cell && !cell->IsInterior() ? cell->worldSpace : nullptr;
    if (!world) return false;
    Vec3 place = dock::Place(*spot, *config->dock, m.time, m.way < 0);
    float turn = dock::HeadingOf(*spot, *config->dock);
    if (m.approach) {
        const float share = dock::Ease(m.approach->gone / m.approach->seconds);
        place = m.approach->from.at + (place - m.approach->from.at) * share;
        turn = m.approach->from.heading + std::remainder(turn - m.approach->from.heading, 2.0F * kPi) * share;
    }
    const float heading = ship->data.angle.z + turn;
    const auto* stern = spot->davit ? ship->Get3D() : nullptr;
    const Basis frame = stern ? FromNi(stern->world.rotate) : RotateZ(-ship->data.angle.z);
    const Vec3 at = (stern ? ToVec(stern->world.translate) : ToVec(ship->data.location)) + frame.Apply(place);
    const auto* held = vehicle->GetParentCell();
    if (!held || held->IsInterior() || held->worldSpace != world) {
        vehicle->SetAngleOnReference({0, 0, heading});
        MoveTo(*vehicle, *world, at, {0, 0, heading});
        return false;
    }
    auto* root = vehicle->Get3D();
    if (!root) {
        const bool recell = ExteriorCell(ToVec(vehicle->data.location)) != ExteriorCell(at);
        vehicle->SetLocationOnReference(ToNi(at));
        vehicle->SetAngleOnReference({0, 0, heading});
        if (recell) UpdateParentCell(vehicle);
        return false;
    }
    const bool reloaded = m.root.get() != root;
    if (m.way != 0 || reloaded) PoseParts(m, *root, *config, *spot, delta);
    const bool turned = std::abs(std::remainder(vehicle->data.angle.z - heading, 2.0F * kPi)) > 1e-4F;
    const bool moved = m.way != 0 || reloaded || turned || (ToVec(vehicle->data.location) - at).Length() > 0.05F;
    if (spot->davit) {
        if (moved) SetCarried(*vehicle, at, Compose(frame, RotateZ(-turn)), m.grid);
        if (m.way < 0 && m.time <= dock::kStart) {
            PutPartsBack(m);
            spdlog::info("vehicles: {:08X} cleared the stern of {:08X}", m.vehicle, m.ship);
            return true;
        }
        MoveDavitLines(m, *ship, *spot, place.z);
    } else if (moved) PlaceAirship(m.grid, *vehicle, *root, at, heading);
    if (m.way > 0 && !m.approach && m.time >= dock::kDocked) {
        m.time = dock::kDocked;
        m.way = 0;
        if (driven) {
            StopStart(*drive);
            StopLoops(*drive);
            drive->throttle = 0.0F;
            const auto& keys = Bindings(*drive);
            if (keys != bindings::Profile{}) {
                const auto leave = keys.Hint(drive->gamepad ? "A" : "E", drive->gamepad);
                if (spot->davit) Notify(i18n::Format("Docked. Hold {} to step onto the deck or tap {} to launch.", leave, drive->gamepad ? leave : keys.Hint("L", false)).c_str());
                else Notify(i18n::Format("Docked. Hold {} to get out, or climb to leave the dock.", leave).c_str());
            } else if (spot->davit)
                Notify(i18n::Text(drive->gamepad ? "Docked. Hold A to step onto the deck or tap A to launch." : "Docked. Hold E to step onto the deck or press L to launch.").c_str());
            else Notify(i18n::Text("Docked. Hold E to get out, or climb to leave the dock.").c_str());
        }
    }
    return false;
}

void Moorings(float delta)
{
    std::erase_if(moorings, [delta](Mooring& m) { return StepMooring(m, delta); });
    MoveArms(delta);
}

constexpr float kDockHintSeconds = 1.0F;

void DockHint(Drive& d, RE::TESObjectREFR& vehicle, float delta)
{
    if ((d.dockTimer -= delta) > 0) return;
    d.dockTimer = kDockHintSeconds;
    const bool offered = !std::exchange(d.dockPrompt, {}).empty();
    if (d.config->airship) {
        if (const auto* tower = TowerAhead(vehicle)) {
            d.dockPrompt = i18n::Format("Moor at {}", i18n::Text(RE::TESFullName::GetFullName(*tower->GetObjectReference())));
            if (!offered) spdlog::info("vehicles: {:08X} can moor at {:08X}", vehicle.GetFormID(), tower->GetFormID());
        }
        return;
    }
    if (d.config->dock && d.config->dock->davit) {
        if (const auto* m = MooringOf(vehicle)) {
            if (m->way == 0) d.dockPrompt = i18n::Text("Launch rowboat");
            return;
        }
    }
    if (d.config->dock && d.built && !OnWheels(*d.built)) {
        RE::TESObjectREFR* under = nullptr;
        const auto found = FindDock(vehicle, *d.config, &under);
        if (!found && under && !std::exchange(d.climbToDockTold, true))
            Notify(i18n::Format("Fly above {} to dock on top of it.", garage::DisplayName(*under)).c_str());
        if (found && RoomUnder(*found->ship, dock::DocksOf(*ConfigOf(found->ship))[found->index], *d.config->dock)) {
            d.dockPrompt = i18n::Format("Dock with {}", garage::DisplayName(*found->ship));
            if (!offered) spdlog::info("vehicles: {:08X} can dock with {:08X}", vehicle.GetFormID(), found->ship->GetFormID());
            return;
        }
    }
    if (const auto* truck = CarrierFor(vehicle)) {
        d.dockPrompt = i18n::Text("Park on the trailer");
        if (!offered) spdlog::info("vehicles: {:08X} can park on the trailer of {:08X}", vehicle.GetFormID(), truck->GetFormID());
        return;
    }
    if (const auto found = NearBay(vehicle, *ConfigOf(&vehicle))) {
        d.dockPrompt = i18n::Format("Park at {}", i18n::Text(RE::TESFullName::GetFullName(*found->bay->GetObjectReference())));
        if (!offered) spdlog::info("vehicles: {:08X} can park at {:08X}", vehicle.GetFormID(), found->bay->GetFormID());
    }
}

// Out of a docked vehicle: everyone aboard onto the deck beside it.
void GetOutDocked(Drive& d, RE::PlayerCharacter& player, RE::TESObjectREFR& vehicle, const Mooring& m)
{
    const auto* ship = RE::TESForm::GetFormByID<RE::TESObjectREFR>(m.ship);
    const auto* spot = DockOf(m);
    if (!ship || !spot) return;
    const auto* stern = spot->davit ? ship->Get3D() : nullptr;
    const Vec3 exit = stern ? ToVec(stern->world.translate) + FromNi(stern->world.rotate).Apply(spot->exit)
                            : ToVec(ship->data.location) + RotateZ(-ship->data.angle.z).Apply(spot->exit);
    GetOut(d, player, vehicle, exit, true);
}

constexpr std::uint32_t kMooringsRecord = 'MOOR';

void SaveMoorings(const F4SE::SerializationInterface* serial)
{
    if (!suppliedShips.empty() && serial->OpenRecord(kDavitsRecord, 1))
        for (const auto ship : suppliedShips) serial->WriteRecordData(ship);
    if (!serial->OpenRecord(kMooringsRecord, 1)) return;
    for (const auto& m : moorings) {
        const std::uint32_t index = m.dock;
        serial->WriteRecordData(m.ship);
        serial->WriteRecordData(m.vehicle);
        serial->WriteRecordData(index);
    }
}

bool LoadMoorings(const F4SE::SerializationInterface* serial, std::uint32_t type, std::uint32_t version, std::uint32_t length)
{
    if (type == kDavitsRecord) {
        std::uint32_t ship = 0;
        for (std::uint32_t read = 0; version == 1 && read + 4 <= length; read += 4) {
            if (serial->ReadRecordData(ship) != 4) break;
            if (const auto now = serial->ResolveFormID(ship)) suppliedShips.insert(*now);
        }
        return true;
    }
    if (type != kMooringsRecord) return false;
    if (version != 1) return true;
    std::uint32_t ship = 0, vehicle = 0, index = 0;
    for (std::uint32_t read = 0; read + 12 <= length; read += 12) {
        if (serial->ReadRecordData(ship) != 4 || serial->ReadRecordData(vehicle) != 4 || serial->ReadRecordData(index) != 4) break;
        const auto shipNow = serial->ResolveFormID(ship), vehicleNow = serial->ResolveFormID(vehicle);
        if (shipNow && vehicleNow && index <= 0xFF) moorings.push_back({.ship = *shipNow, .vehicle = *vehicleNow, .dock = static_cast<std::uint8_t>(index)});
    }
    return true;
}

void RevertMoorings()
{
    suppliedShips.clear();
    moorings.clear();
    dockArms.clear();
}

// --- The home aboard ------------------------------------------------------------------------------------------
//
// An airship with a `home` (VehicleRules.h) carries the player's: B21_Vehicles.esp's Prydwen Quarters (a copy of the
// vanilla cell), its deck door, its map marker (FO4's Prydwen symbol, travelable) and that marker's fast-travel
// arrival. The three are persistent references authored in the Quarters and set on the first owned airship with a
// home wherever it goes; the Quarters' door out lands the player on the deck in front of the deck door. While the
// player is inside, the ship is not loaded, so it does not fly (Voyaging): it is where its door says.

constexpr std::uint32_t kHomeDoor = 0xA04, kHomeMarker = 0xA05, kHomeArrival = 0xA06, kHomeExit = 0xA10, kNoseDoor = 0xEF3;
// The shipyard terminal's ACTI; its reference is one of the home's fixtures.
constexpr std::uint32_t kShipyard = 0xA88;
// B21_VehiclesPrydwen.esp: with it, the deck door leads to the command deck, whose own
// doors lead out, and whose wheel takes the helm.
constexpr std::uint32_t kWheel = 0x807, kForeDoor = 0x80D, kCommandExit = 0x80E, kForeExit = 0x80F, kCastleExit = 0x810;
// The map marker and arrival follow the ship at most this often (seconds): fast travel needs them only once it stops.
constexpr float kHomeMarkerSeconds = 1.0F;
// A move of more than this in one frame (game units) is a loading screen's, not the ship's.
constexpr float kTeleportUnits = 4000.0F;

struct HomePlace {
    std::uint32_t ship = 0, world = 0;
    Vec3 origin;
    float heading = 0, pitch = 0, roll = 0;
    bool operator==(const HomePlace& o) const
    {
        return ship == o.ship && world == o.world && origin.x == o.origin.x && origin.y == o.origin.y && origin.z == o.origin.z &&
            heading == o.heading && pitch == o.pitch && roll == o.roll;
    }
};
// Where the door, and the markers, were last set; reset by a load.
std::optional<HomePlace> homeDoorAt, homeMarkersAt;
float homeMarkerTimer = 0;
struct PlayerSeen {
    Vec3 at;
    bool inside = false;
};
std::optional<PlayerSeen> homeLastPlayer;

RE::TESObjectREFR* HomeRef(std::uint32_t local) { return fusionframework::forms::LookupForm<RE::TESObjectREFR>(local, "B21_Vehicles.esp"); }

template <class T = RE::TESObjectREFR>
T* InteriorForm(std::uint32_t local)
{
    return fusionframework::forms::LookupForm<T>(local, "B21_VehiclesPrydwen.esp");
}

// At the wheel inside, the ship is not loaded to be flown: the player goes out on deck and takes the helm there, and is
// back inside once they leave it.
enum class Wheel { kNone, kAsked, kOut, kSteering };
Wheel wheel = Wheel::kNone;
float wheelTimer = 0;

RE::TESObjectREFR* HomeShip()
{
    for (const auto id : owned::Ids()) {
        auto* ref = RE::TESForm::GetFormByID<RE::TESObjectREFR>(id);
        const auto* config = ref && !ref->IsDeleted() && !ref->IsDisabled() ? ConfigOf(ref) : nullptr;
        if (config && config->airship && config->airship->home && !Destroyed(*ref)) return ref;
    }
    return nullptr;
}

RE::TESObjectREFR* PocketCarrier()
{
    const auto* base = PocketBase();
    if (!base) return nullptr;
    for (const auto id : owned::Ids()) {
        auto* ref = RE::TESForm::GetFormByID<RE::TESObjectREFR>(id);
        if (ref && ref->GetObjectReference() == base && !ref->IsDeleted() && !ref->IsDisabled() && ConfigOf(ref) && !Destroyed(*ref)) return ref;
    }
    return nullptr;
}

// The player's airships are kept in the worldspace's sky cell, which stays loaded: in a cell of the grid, the ship left
// sight with it a few cells off.
void KeepShipsInSight()
{
    auto* tes = RE::TES::GetSingleton();
    auto* world = tes && !tes->interiorCell ? tes->worldSpace : nullptr;
    auto* sky = world ? world->GetSkyCell() : nullptr;
    // A worldspace may share its parent's sky cell, which is another world's to everything that asks the ship.
    if (!sky || !sky->IsAttached() || sky->worldSpace != world || (voyage && voyage->riding)) return;
    for (const auto id : owned::Ids()) {
        const RE::NiPointer<RE::TESObjectREFR> ship{RE::TESForm::GetFormByID<RE::TESObjectREFR>(id)};
        const auto* config = ship && !ship->IsDeleted() && !ship->IsDisabled() ? ConfigOf(ship.get()) : nullptr;
        if (!config || !config->airship || Destroyed(*ship)) continue;
        mods::SyncLaunchDeck(*ship, *config);
        const auto* cell = ship->GetParentCell();
        if (!cell || cell == sky || cell->IsInterior() || cell->worldSpace != world || (!ship->Get3D() && cell->IsAttached())) continue;
        spdlog::info("vehicles: {:08X} stays in sight", id);
        static REL::Relocation<void (*)(RE::TESObjectCELL*, RE::TESObjectREFR*, bool)> add{ids::CellAddReference};
        add(sky, ship.get(), false);
    }
}

// A ship missing from the form table is gone: the one airship is made persistent (Signalled, BuyAirshipAt), and a
// remembered one the save no longer holds kept the player from calling or buying another (player report 2026-12-16).
// shortcut: a console-placed ship adopted below stays temporary, so out of memory it frees the place; promote it if that matters.
bool AirshipLost(std::uint32_t id)
{
    auto* ship = RE::TESForm::GetFormByID<RE::TESObjectREFR>(id);
    if (!ship || ship->GetObjectReference() == PocketBase()) return true;
    const auto* config = ConfigOf(ship);
    return !config || !config->airship || ship->IsDeleted() || ship->IsDisabled() || Destroyed(*ship);
}

// Where a called airship comes from: high over loaded ground on the far side of `smoke` as the player looks, else as
// near that way round as there is any, else right over it.
Vec3 ComesFrom(const RE::PlayerCharacter& player, RE::TESObjectCELL& cell, Vec3 smoke)
{
    constexpr float kOff = 7000.0F;
    constexpr int kWays = 8;
    Vec3 from = smoke;
    for (int i = 0; i < kWays; ++i) {
        const float way = player.data.angle.z + (i % 2 ? 1.0F : -1.0F) * static_cast<float>((i + 1) / 2) * 2.0F * kPi / kWays;
        const Vec3 at = smoke + Vec3{std::sin(way), std::cos(way), 0} * kOff;
        if (!OverLoadedGround(cell, at)) continue;
        from = at;
        break;
    }
    float top = smoke.z;
    for (const float share : {0.0F, 0.5F, 1.0F})
        if (const auto ground = GroundTop(cell, smoke + (from - smoke) * share)) top = std::max(top, *ground);
    from.z = top + airship::kCruiseHeight * kHavokToGame;
    return from;
}

void PlaceOnShip(RE::TESObjectREFR& ref, RE::TESWorldSpace& world, const HomePlace& p, const Spot& spot);

Vec3 HoverAbove(RE::TESObjectREFR& ship, RE::TESWorldSpace& world, Vec3 ground)
{
    if (voyage && voyage->ship == ship.GetFormID()) EndVoyage({});
    if (drifter && drifter->ship == ship.GetFormID()) EndDrift();
    EndBerth(ship);
    const Vec3 at = ground + kUp * (airship::kSignalHeight * kHavokToGame);
    spdlog::info("vehicles: bringing airship {:08X} from {:.0f} {:.0f} {:.0f} to {:.0f} {:.0f} {:.0f}", ship.GetFormID(), ship.data.location.x, ship.data.location.y,
        ship.data.location.z, at.x, at.y, at.z);
    PlaceOnShip(ship, world, {ship.GetFormID(), world.GetFormID(), at, ship.data.angle.z}, {});
    return at;
}

// Hovers the player's airship over the smoke without flying there, as it may have no fuel.
void Recall(RE::TESObjectREFR& ship, RE::TESObjectREFR& smoke, RE::TESWorldSpace& world)
{
    HoverAbove(ship, world, ToVec(smoke.data.location));
    owned::Drive(ship);
    Remove(smoke.GetHandle());
    Notify(i18n::Format("{} is overhead. Look up at it to go aboard.", garage::DisplayName(ship)).c_str());
}

// The smoke of an airship signal grenade: the player's airship is brought to it, a first one flies in, or the grenade is
// given back.
void Signalled(RE::PlayerCharacter& player, RE::TESObjectREFR& smoke)
{
    static auto* const grenade = fusionframework::forms::LookupForm<RE::TESObjectWEAP>(0x000A90, "B21_Vehicles.esp");
    static auto* const airship = fusionframework::forms::LookupForm<RE::TESFurniture>(0x000970, "B21_Vehicles.esp");
    const auto refuse = [&](const std::string& why) {
        Remove(smoke.GetHandle());
        if (grenade) player.AddObjectToContainer(grenade, {}, 1, nullptr, RE::ITEM_REMOVE_REASON::kNone);
        Notify(why.c_str());
    };
    auto* cell = smoke.GetParentCell();
    auto* data = RE::TESDataHandler::GetSingleton();
    if (!cell || cell->IsInterior() || !cell->worldSpace) return refuse(i18n::Text("No airship can reach you here."));
    if (theAirship) {
        auto* ship = RE::TESForm::GetFormByID<RE::TESObjectREFR>(theAirship);
        const bool jumping = voyage && voyage->riding;
        const auto* config = ship ? ConfigOf(ship) : nullptr;
        // Moved from under the player, it would drop them.
        if (!config || jumping || (drive && drive->handle == ship->GetHandle()) ||
            AboardShip(player, *ship, *config->airship))
            return refuse(i18n::Text("You already have an airship."));
        return Recall(*ship, smoke, *cell->worldSpace);
    }
    if (!airship || !data || !VehicleConfig(*airship)) return refuse(i18n::Text("No airship answers the signal."));
    const Vec3 at = ToVec(smoke.data.location), from = ComesFrom(player, *cell, at);
    RE::NEW_REFR_DATA create;
    create.location = ToNi(from);
    create.direction = {0.0F, 0.0F, std::atan2(at.x - from.x, at.y - from.y)};
    create.object = airship;
    create.world = cell->worldSpace;
    create.forcePersist = true;
    const auto ship = data->CreateReferenceAtLocation(create).get();
    if (!ship) return refuse(i18n::Text("No airship answers the signal."));
    theAirship = ship->GetFormID();
    spdlog::info("vehicles: the signal at {:.0f} {:.0f} at height {:.0f} calls {:08X} in from {:.0f} {:.0f} {:.0f}", at.x, at.y, at.z, theAirship, from.x, from.y, from.z);
    fuel::FillNew(*ship);
    StartVoyage(*ship, {.world = cell->worldSpace->GetFormID(), .x = at.x, .y = at.y, .z = at.z, .name = i18n::Text("your signal")});
    voyage->signal = smoke.GetFormID();
}

// Ships tried once by SeeAirships, whether or not they went: one that will not go is left, rather than tried and
// announced every second (player log 2026-12-16: 176 times in three minutes).
std::unordered_set<std::uint32_t> takenAway;

// Whether a ship that is not the one airship may still be the player's, or hold what is: owned, flying a route or adrift,
// carrying cargo or vehicles in its docks. Such a one is never taken away; when in doubt both stay.
bool MayBePlayers(const RE::TESObjectREFR& ship)
{
    const auto id = ship.GetFormID();
    if (owned::Owns(ship) || (voyage && voyage->ship == id) || (drifter && drifter->ship == id)) return true;
    if (std::ranges::any_of(moorings, [&](const Mooring& m) { return m.ship == id; })) return true;
    if (!ship.inventoryList) return false;
    RE::BSAutoReadLock read{ship.inventoryList->rwLock};
    return !ship.inventoryList->data.empty();
}

// Once a second: there is one airship at most, and a signal grenade calls it. Another one placed is taken away again; the
// player's own, if there are several, stay.
void SeeAirships(RE::PlayerCharacter& player, float delta)
{
    constexpr float kScanSeconds = 1.0F, kReach = 12288.0F;
    static auto* const smokeBase = fusionframework::forms::LookupForm<RE::TESBoundObject>(0x000A93, "B21_Vehicles.esp");
    static float timer = 0;
    auto* tes = RE::TES::GetSingleton();
    if ((timer -= delta) > 0 || !tes) return;
    timer = kScanSeconds;
    if (theAirship && AirshipLost(theAirship)) theAirship = 0;
    // An owned ship is the one before any other: one picked up only by being seen first (or by an old co-save) gives way.
    const auto* current = theAirship ? RE::TESForm::GetFormByID<RE::TESObjectREFR>(theAirship) : nullptr;
    if (!current || !owned::Owns(*current))
        for (const auto id : owned::Ids())
            if (id != theAirship && RE::TESForm::GetFormByID<RE::TESObjectREFR>(id) && !AirshipLost(id)) {
                if (theAirship) spdlog::info("vehicles: the player's own {:08X} is the one airship, not {:08X}", id, theAirship);
                theAirship = id;
                break;
            }
    std::vector<RE::NiPointer<RE::TESObjectREFR>> smokes, ships;
    tes->ForEachReferenceInRange(player.data.location, kReach, [&](RE::TESObjectREFR* ref) {
        if (!ref || ref->IsDeleted() || ref->IsDisabled()) return RE::BSContainer::ForEachResult::kContinue;
        if (smokeBase && ref->GetObjectReference() == smokeBase) smokes.emplace_back(ref);
        else if (ref->IsCreated() && !owned::Owns(*ref) && !AirshipLost(ref->GetFormID())) {
            // A placement preview (FusionTools) has its Havok detached: no body.
            auto* collision = Chassis(ref->Get3D());
            if (collision && collision->GetBody()) ships.emplace_back(ref);
        }
        return RE::BSContainer::ForEachResult::kContinue;
    });
    for (const auto& ship : ships) {
        if (!theAirship) theAirship = ship->GetFormID();
        if (ship->GetFormID() == theAirship || (drive && drive->handle == ship->GetHandle())) continue;
        if (!takenAway.insert(ship->GetFormID()).second) continue;
        if (MayBePlayers(*ship)) {
            spdlog::info("vehicles: {:08X} stays beside the one airship {:08X}: it may be the player's", ship->GetFormID(), theAirship);
            continue;
        }
        spdlog::info("vehicles: {:08X} is taken away: {:08X} is the one airship", ship->GetFormID(), theAirship);
        Remove(ship->GetHandle());
        Notify(i18n::Text("You already have an airship.").c_str());
    }
    for (const auto& smoke : smokes)
        if (!voyage || voyage->signal != smoke->GetFormID()) Signalled(player, *smoke);
}

constexpr std::uint32_t kAirshipRecord = 'ASHP';

void SaveAirship(const F4SE::SerializationInterface* serial)
{
    if (theAirship && serial->OpenRecord(kAirshipRecord, 1)) serial->WriteRecordData(theAirship);
}

bool LoadAirship(const F4SE::SerializationInterface* serial, std::uint32_t type, std::uint32_t version, std::uint32_t length)
{
    if (type != kAirshipRecord) return false;
    std::uint32_t id = 0;
    if (version == 1 && length == sizeof(id) && serial->ReadRecordData(id) == 4) theAirship = serial->ResolveFormID(id).value_or(0);
    return true;
}

void RevertAirship()
{
    theAirship = 0;
    takenAway.clear();
}

Vec3 OnShip(const HomePlace& p, const Spot& spot)
{
    const auto axes = p.pitch == 0 && p.roll == 0 ? RotateZ(-p.heading) : RefRotation({p.pitch, p.roll, p.heading});
    return p.origin + axes.Apply(spot.at);
}

// Sets `ref` at `spot` on the ship. One in another cell or worldspace, or not loaded, is moved by the engine (MoveTo);
// a loaded one has its 3D and bodies moved there (Update3DPosition, as ResetFlooded does).
void PlaceOnShip(RE::TESObjectREFR& ref, RE::TESWorldSpace& world, const HomePlace& p, const Spot& spot)
{
    const Vec3 at = OnShip(p, spot);
    const RE::NiPoint3 angle{p.pitch, p.roll, p.heading + spot.heading};
    auto* cell = ref.GetParentCell();
    if (!cell || cell->IsInterior() || cell->worldSpace != &world || !ref.Get3D()) {
        // MoveObjectTo sets no angle without a cell: set first, for the 3D it loads.
        ref.SetAngleOnReference(angle);
        MoveTo(ref, world, at, angle);
        return;
    }
    const bool recell = ExteriorCell(ToVec(ref.data.location)) != ExteriorCell(at);
    ref.SetLocationOnReference(ToNi(at));
    ref.SetAngleOnReference(angle);
    ref.Update3DPosition(true);
    if (recell) UpdateParentCell(&ref);
}

// Whether a loose fixture is still where the ship carries it: at its spot, or never set on the ship (authored far under
// the Quarters). One the player walked off with is left where they leave it.
bool Stowed(const RE::TESObjectREFR& ref, const HomePlace& p, const Spot& spot)
{
    constexpr float kUnplacedZ = -1900.0F, kAway = 200.0F;
    const auto* cell = ref.GetParentCell();
    if (!cell || cell->IsInterior()) return ref.data.location.z < kUnplacedZ;
    return cell->worldSpace && cell->worldSpace->GetFormID() == p.world && (ToVec(ref.data.location) - OnShip(p, spot)).Length() < kAway;
}

// Near enough its place on the ship to have stayed there.
constexpr float kArmorSlack = 50.0F;

// Carries the power armor on the decks as the ship moves. One the player moved is let go; FindDeckArmor takes it up again
// where it now stands, if that is aboard.
void CarryDeckArmor(RE::TESWorldSpace& world, const HomePlace& before, const HomePlace& now)
{
    std::erase_if(deckArmor, [&](const DeckArmor& one) {
        auto* ref = RE::TESForm::GetFormByID<RE::TESObjectREFR>(one.id);
        // Out of memory while its cell loads.
        if (!ref) return false;
        if (ref->IsDeleted() || ref->IsDisabled()) return true;
        if (before.world == now.world && ref->Get3D() && (ToVec(ref->data.location) - OnShip(before, one.spot)).Length() > kArmorSlack) return true;
        PlaceOnShip(*ref, world, now, one.spot);
        return false;
    });
}

const RE::BGSKeyword* PowerArmorFurniture()
{
    static const auto* const keyword = fusionframework::forms::LookupForm<RE::BGSKeyword>(0x03430B, "Fallout4.esm");
    return keyword;
}

void FindDeckArmor(RE::TESObjectREFR& ship, const Airship& a, const HomePlace& now, float delta)
{
    // Under the boarding platforms is the ground it may hover low over.
    constexpr float kLowestDeck = -100.0F, kScanSeconds = 0.5F;
    const auto* keyword = PowerArmorFurniture();
    auto* tes = RE::TES::GetSingleton();
    if (!keyword || !tes || !ship.Get3D() || (deckArmorTimer -= delta) > 0) return;
    deckArmorTimer = kScanSeconds;
    const Basis frame = RotateZ(-now.heading);
    tes->ForEachReferenceInRange(ship.data.location, std::max(a.hullMax.Length(), a.hullMin.Length()), [&](RE::TESObjectREFR* ref) {
        const auto* base = ref && ref->Get3D() && !ref->IsDisabled() && !ref->IsDeleted() ? ref->GetObjectReference() : nullptr;
        const auto* furniture = base ? base->As<RE::TESFurniture>() : nullptr;
        if (!furniture || !furniture->HasKeyword(keyword)) return RE::BSContainer::ForEachResult::kContinue;
        const Spot spot{frame.ApplyInverse(ToVec(ref->data.location) - now.origin), ref->data.angle.z - now.heading};
        const bool aboard = spot.at.x >= a.hullMin.x && spot.at.x <= a.hullMax.x && spot.at.y >= a.hullMin.y && spot.at.y <= a.hullMax.y &&
            spot.at.z >= kLowestDeck && spot.at.z <= a.hullMax.z;
        const auto known = std::ranges::find(deckArmor, ref->GetFormID(), &DeckArmor::id);
        if (known == deckArmor.end()) {
            if (aboard) {
                deckArmor.push_back({ref->GetFormID(), spot});
                spdlog::info("vehicles: power armor {:08X} rides on {:08X}", ref->GetFormID(), ship.GetFormID());
            }
        } else if (!aboard) {
            deckArmor.erase(known);
        } else if ((known->spot.at - spot.at).Length() > kArmorSlack) {
            known->spot = spot;
        }
        return RE::BSContainer::ForEachResult::kContinue;
    });
}

// The furniture the player uses, or is getting on or off.
RE::NiPointer<RE::TESObjectREFR> FurnitureOf(const RE::PlayerCharacter& player)
{
    return player.currentProcess ? player.currentProcess->GetOccupiedFurniture().get() : nullptr;
}

// Whether the player is on the way out of power armor. They still count as standing while the frame is made, at the spot in the
// world where they pressed, and are then set on it as on furniture.
bool LeavesPowerArmor(const RE::PlayerCharacter& player)
{
    // ExtraPowerArmor's state: 2 is worn, 7 none.
    constexpr std::size_t kState = 0x28;
    const auto* extra = player.extraList ? player.extraList->GetByType(RE::EXTRA_DATA_TYPE::kPowerArmor) : nullptr;
    const auto state = extra ? reinterpret_cast<const std::uint8_t*>(extra)[kState] : std::uint8_t{};
    return state > 2 && state < 7;
}

// The ship the player is getting on or off furniture aboard: it stands still until they have (airship::WaitsFor).
const RE::TESObjectREFR* WaitingShip(RE::PlayerCharacter& player)
{
    const auto state = player.DoGetSitSleepState();
    const bool leaves = LeavesPowerArmor(player);
    if ((state == RE::SIT_SLEEP_STATE::kNormal && !leaves) || drive || (voyage && voyage->riding)) return nullptr;
    const auto used = FurnitureOf(player);
    const auto* base = used ? used->GetObjectReference() : nullptr;
    const auto* furniture = base ? base->As<RE::TESFurniture>() : nullptr;
    const auto* armor = PowerArmorFurniture();
    if (!leaves && !airship::WaitsFor(std::to_underlying(state), furniture && armor && furniture->HasKeyword(armor))) return nullptr;
    const auto* ship = HomeShip();
    return ship && AboardShip(player, *ship, *ConfigOf(ship)->airship) ? ship : nullptr;
}

// The player seated aboard, in the ship's frame: the deck carries only who stands on it.
std::optional<Vec3> benchSeat;

void CarrySeated(RE::PlayerCharacter& player, const Airship& a, const HomePlace& before, const HomePlace& now)
{
    const auto state = player.DoGetSitSleepState();
    const auto* cell = player.GetParentCell();
    const Basis was = RotateZ(-before.heading);
    if (drive || (state != RE::SIT_SLEEP_STATE::kIsSitting && state != RE::SIT_SLEEP_STATE::kIsSleeping) || !FurnitureOf(player) || before.world != now.world ||
        !cell || !cell->worldSpace || cell->worldSpace->GetFormID() != now.world || (!benchSeat && !Aboard(player, a, before.origin, was))) {
        if (!benchSeat) return;
        benchSeat.reset();
        // The deck holds them again.
        if (auto* controller = ControllerOf(player)) controller->fakeSupport = false;
        return;
    }
    if (!benchSeat) benchSeat = was.ApplyInverse(ToVec(player.data.location) - before.origin);
    if (before == now) return;
    player.SetPosition(ToNi(now.origin + RotateZ(-now.heading).Apply(*benchSeat)), true);
    player.SetHeading(player.data.angle.z + std::remainder(now.heading - before.heading, 2.0F * kPi));
    HoldRider(player);
    if (auto* body = player.Get3D(false)) UpdateNode(body);
}

void CarryFixtures(RE::TESWorldSpace& world, const std::vector<ShipFixture>& fixtures, const HomePlace& before, const HomePlace& now)
{
    if (homeDoorAt == now) return;
    for (const auto& fixture : fixtures) {
        auto* ref = HomeRef(fixture.local);
        if (!ref || ref->IsDeleted() || ref->IsDisabled()) continue;
        if (fixture.loose && std::ranges::find(deckArmor, ref->GetFormID(), &DeckArmor::id) != deckArmor.end()) continue;
        if (!fixture.loose || Stowed(*ref, before, fixture.at)) PlaceOnShip(*ref, world, now, fixture.at);
    }
}

// A door out of the home, the door on the ship it leads to, and where that stands and lands the player on the ship.
struct WayOut {
    RE::TESObjectREFR* exit = nullptr;
    const RE::TESObjectREFR* door = nullptr;
    Spot at, deck;
};

#include "ShipHomes.inl"

// The ship's doors stay where they were last set on it, so the ship itself need not be in memory.
std::vector<WayOut> WaysOut()
{
    static const auto* const airship = fusionframework::forms::LookupForm<RE::TESFurniture>(0x000970, "B21_Vehicles.esp");
    const auto* ship = HomeShip();
    const auto* config = ship ? ConfigOf(ship) : airship ? VehicleConfig(*airship) : nullptr;
    const auto* door = HomeRef(kHomeDoor);
    std::vector<WayOut> out;
    ShipWaysOut(out);
    if (!config || !config->airship || !config->airship->home || !door) return out;
    const auto& home = *config->airship->home;
    // With the decks, the Quarters' door leads to the main deck.
    auto* command = InteriorForm(kCommandExit);
    if (auto* exit = command ? command : HomeRef(kHomeExit)) out.push_back({exit, door, home.door, home.deck});
    if (auto* exit = InteriorForm(kCastleExit)) {
        // Inside, in a game saved before the ship had its nose door, that is on no ship yet: out by the deck door.
        const auto* nose = HomeRef(kNoseDoor);
        if (nose && home.noseDoor && home.noseDeck && airship::DoorCell(nose->GetParentCell(), nose->GetSaveParentCell())) out.push_back({exit, nose, *home.noseDoor, *home.noseDeck});
        else out.push_back({exit, door, home.door, home.deck});
    }
    const auto* foreDoor = InteriorForm(kForeDoor);
    if (auto* exit = InteriorForm(kForeExit); exit && foreDoor && home.foreDoor && home.foreDeck) out.push_back({exit, foreDoor, *home.foreDoor, *home.foreDeck});
    return out;
}

// Aims a way out at the deck in front of its door, wherever that door stands now; false if it stands on no ship. Set
// every frame: the save keeps the door's place but not this teleport, whose own place is the moored vanilla Prydwen's.
bool AimExit(const WayOut& way)
{
    if (!way.door) return false;
    auto* teleport = way.exit->extraList ? way.exit->extraList->GetByType<RE::ExtraTeleport>() : nullptr;
    if (!teleport || !teleport->teleportData || !airship::DoorCell(way.door->GetParentCell(), way.door->GetSaveParentCell())) return false;
    const auto& angle = way.door->data.angle;
    const auto out = airship::OutOnDeck({ToVec(way.door->data.location), angle.z}, way.at, way.deck, RefRotation({angle.x, angle.y, 0}));
    teleport->teleportData->position = ToNi(out.at);
    teleport->teleportData->rotation = {0, 0, out.heading};
    return true;
}

// Papyrus ObjectReference.AddToMap(true): the Pip-Boy's map lists a marker moved into a world once it is added, as
// scripts do after MoveTo. Its native is called directly: a dispatch needs a script already bound to the marker.
void AddToMap(RE::TESObjectREFR& marker)
{
    using Fn = void (*)(RE::BSScript::IVirtualMachine*, std::uint32_t, RE::TESObjectREFR*, bool);
    static REL::Relocation<Fn> addToMap{ids::ObjectReferenceAddToMap};
    auto* game = RE::GameVM::GetSingleton();
    if (const auto vm = game ? game->GetVM() : nullptr) addToMap(vm.get(), 0, &marker, true);
}

// Whether a loading screen moved the player since last frame: into or out of an interior, or farther than a frame of
// any flight goes.
bool Teleported(RE::PlayerCharacter& player)
{
    const auto* cell = player.GetParentCell();
    const PlayerSeen seen{ToVec(player.data.location), cell && cell->IsInterior()};
    const bool moved = homeLastPlayer && (homeLastPlayer->inside != seen.inside || (seen.at - homeLastPlayer->at).Length() > kTeleportUnits);
    homeLastPlayer = seen;
    return moved;
}

// A player set on the deck by a loading screen (the Quarters' door out, fast travel) is held where they are until the
// ship's hull is loaded and has settled, as after a jump. Fast travel from under the ship moves them less than
// kTeleportUnits, and their cell may come a frame or more after: the hold is decided once it has.
void HoldOnDeck(RE::PlayerCharacter& player, RE::TESObjectREFR& ship, const Airship& a, bool placed, float delta)
{
    deckDue = deckDue || placed;
    if (const auto* cell = player.GetParentCell(); deckDue && cell) {
        deckDue = false;
        if (!cell->IsInterior() && Aboard(player, a, ToVec(ship.data.location), RotateZ(-ship.data.angle.z))) homeHeld = 0.0F;
    }
    WaitForDeck(player, ship, homeHeld, delta);
}

void WaitForDeck(RE::PlayerCharacter& player, const RE::TESObjectREFR& ship, std::optional<float>& held, float delta)
{
    if (!held) return;
    const auto* cell = player.GetParentCell();
    HoldRider(player);
    *held += delta;
    const bool settled = ship.Get3D() && cell && cell->GetbhkWorld() && *held >= kSettleSeconds;
    if (!settled && *held < kJumpWaitSeconds) return;
    if (auto* controller = ControllerOf(player)) controller->fakeSupport = false;
    held.reset();
}

// Hold the reference across the unload, including vehicles placed at run time.
struct DriverTrip {
    RE::NiPointer<RE::TESObjectREFR> vehicle;
    RE::NiPointer<RE::NiNode> model;
    RE::TESWorldSpace* world = nullptr;
    Vec3 arrival{};
    float waited = 0;
    std::optional<Vec3> destination;
    std::optional<Vec3> chaseOffset;
    SeatedLook look{};
    std::uint32_t crossing = 0;
    RE::TESWorldSpace* departure = nullptr;
    Vec3 origin{};
    Vec3 velocity{};
    float clearance = 0, heading = 0;
    havok::Running running;
    Basis landing;
    bool positioned = false, boarding = false, resumed = false, dived = false;
};
DriverTrip trip;

void CrossingVisibility(RE::NiNode* model, bool show)
{
    using Fn = void (*)(RE::BSPrecomputedVisibility::MultiCellVisibilityData*, RE::NiAVObject*);
    static REL::Relocation<Fn> add{ids::RegisterDynamicObject}, remove{ids::UnregisterDynamicObject};
    if (auto* visibility = RE::BSPrecomputedVisibility::MultiCellVisibilityData::GetSingleton())
        (show ? add : remove)(visibility, model);
}

void AttachCrossingModel(RE::NiNode* model, RE::TESObjectCELL& cell)
{
    auto* tes = RE::TES::GetSingleton();
    if (!tes || !tes->objRoot) return;
    auto* moving = MovingNode(cell);
    (moving ? moving : tes->objRoot)->AttachChild(model, true);
    UpdateNode(model);
    RE::BSVisit::TraverseScenegraphObjects(model, [](RE::NiAVObject* part) {
        part->previousWorld = part->world;
        return RE::BSVisitControl::kContinue;
    });
    CrossingVisibility(model, true);
}

void DetachCrossingModel(RE::NiNode* model)
{
    if (model && model->parent) {
        CrossingVisibility(model, false);
        model->parent->DetachChild(model);
    }
}

// The vehicle's own model takes over from the copy a crossing showed.
void ShowOwnModel()
{
    if (auto* root = trip.vehicle->Get3D()) {
        root->SetAppCulled(false);
        if (auto* fade = root->IsFadeNode())
            fade->currentFade = fade->currentDecalFade = fade->previousMaxA = 1.0F;
    }
    DetachCrossingModel(trip.model.get());
    trip.model.reset();
}

void ClearTrip()
{
    if (trip.positioned && !trip.resumed) ShowOwnModel();
    auto* player = trip.crossing && !trip.resumed ? RE::PlayerCharacter::GetSingleton() : nullptr;
    if (auto* controller = player ? ControllerOf(*player) : nullptr) controller->fakeSupport = false;
    DetachCrossingModel(trip.model.get());
    trip = {};
}

// The seat of the vehicle a crossing shows. Until the engine reports its rider seated, its own update can still let them
// fall or put them in the driver's seat after Seat has placed them, so the camera goes by the vehicle.
std::optional<Vec3> CrossingSeat()
{
    if (!trip.crossing || !drive) return std::nullopt;
    const RE::NiAVObject* shown = trip.model && trip.model->parent ? trip.model.get() : trip.positioned ? trip.vehicle->Get3D() : nullptr;
    if (!shown) return std::nullopt;
    return ToVec(shown->world.translate) + FromNi(shown->world.rotate).Apply(drive->seatOnRoot);
}

// The engine unloads the reference's 3D before it streams the destination cell. Carry only the
// visible meshes, including the current paint and gear pose, without a second reference or chassis.
RE::NiPointer<RE::NiNode> CrossingModel(RE::NiAVObject& root)
{
    RE::NiCloningProcess cloning{};
    cloning.copyType = RE::NiCloningProcess::CopyType::kCopyExact;
    cloning.scale = {1, 1, 1};
    RE::NiPointer<RE::NiObject> copy{root.CreateClone(cloning)};
    if (!copy || !copy->IsNode()) return {};
    root.ProcessClone(cloning);
    RE::NiPointer<RE::NiNode> model(copy->IsNode());
    RE::BSVisit::TraverseScenegraphObjects(model.get(), [](RE::NiAVObject* part) {
        part->collisionObject.reset();
        if (auto* fade = part->IsFadeNode()) {
            fade->currentFade = fade->currentDecalFade = fade->previousMaxA = 1.0F;
            fade->flags.flags |= 0x8000 | 0x2000000000;
        }
        return RE::BSVisitControl::kContinue;
    });
    model->local = root.world;
    return model;
}

// What each frame draws from the arrival over a border until the vehicle has been driven on for a while.
void LogCrossingFrame()
{
    constexpr double kSeconds = 2.5;
    static double until = 0, last = 0;
    const double now = playSeconds.load(std::memory_order_relaxed);
    if (trip.crossing && trip.world) until = now + kSeconds;
    // In a menu frames are still drawn, but the time stands still.
    if (now >= until || !drive || !spdlog::should_log(spdlog::level::debug) || std::exchange(last, now) == now) return;
    const auto ref = drive->handle.get();
    const auto* player = RE::PlayerCharacter::GetSingleton();
    const auto* camera = RE::PlayerCamera::GetSingleton();
    if (!ref || !player || !camera || !camera->cameraRoot) return;
    const auto* own = ref->Get3D();
    const bool copy = trip.model && trip.model->parent;
    const RE::NiAVObject* shown = copy ? trip.model.get() : own;
    if (!shown) return spdlog::debug("vehicles: border frame, no model shown");
    const auto degrees = [](const Basis& axes) { return Heading(axes.c1) / kDegToRad; };
    const auto& eye = camera->cameraRoot->world;
    const Basis view = FromNi(eye.rotate), hull = FromNi(shown->world.rotate);
    const Vec3 at = ToVec(shown->world.translate), rider = ToVec(player->data.location);
    const Vec3 inSeat = hull.ApplyInverse(ToVec(eye.translate) - at) - drive->seatOnRoot;
    const Vec3 riderOff = hull.ApplyInverse(rider - at) - drive->seatOnRoot;
    const auto* cell = ref->GetParentCell();
    float bodyOff = 0;
    if (const auto& b = drive->built; b && own && LiveChassis(*b))
        bodyOff = (b->refOrigin + (FrameOf(BodyOf(*b)).translation - b->bodyOrigin) * kHavokToGame - ToVec(own->world.translate)).Length();
    spdlog::debug("vehicles: border frame, {} shown, camera {:.1f} {:.1f} {:.1f} yaw {:.1f} pitch {:.1f}, {:.1f} {:.1f} {:.1f} from the seat, "
                  "rider {:.1f} {:.1f} {:.1f} heading {:.1f}, {:.1f} {:.1f} {:.1f} from the seat, sit state {}, "
                  "vehicle {:.1f} {:.1f} {:.1f} heading {:.1f}, body {:.1f} off, cell {:08X} state {}, moved with its body {}, collision flags {:X}",
        copy ? "copy" : own->GetAppCulled() ? "nothing" : "own model", eye.translate.x, eye.translate.y, eye.translate.z, degrees(view),
        std::asin(std::clamp(view.c1.z, -1.0F, 1.0F)) / kDegToRad, inSeat.x, inSeat.y, inSeat.z, rider.x, rider.y, rider.z,
        player->GetHeading() / kDegToRad, riderOff.x, riderOff.y, riderOff.z, std::to_underlying(player->DoGetSitSleepState()), at.x, at.y, at.z,
        degrees(hull), bodyOff, cell ? cell->GetFormID() : 0, cell ? std::to_underlying(cell->cellState) : 0,
        cell && own && own->parent == MovingNode(*cell), drive->built ? drive->built->collision->flags.flags : 0);
}

bool StartTaxi(std::monostate, RE::TESObjectREFR* hub, RE::TESObjectREFR* door)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* here = player ? player->GetParentCell() : nullptr;
    if (!here || !here->worldSpace || !hub || !door || !door->extraList || RE::PowerArmor::PlayerInPowerArmor()) return false;
    if (voyage && voyage->taxi) return true;
    if (drive || trip.vehicle || voyage || player->DoGetSitSleepState() != RE::SIT_SLEEP_STATE::kNormal) return false;
    auto* extra = door->extraList->GetByType<RE::ExtraTeleport>();
    const auto* data = extra ? extra->teleportData : nullptr;
    if (!data) return false;
    const auto target = data->linkedDoor.get();
    auto* cell = target ? target->GetParentCell() : nullptr;
    if (!cell && target) cell = target->GetSaveParentCell();
    if (!cell || !cell->worldSpace) cell = data->transitionCell;
    if (!cell || !cell->worldSpace) return false;
    const auto destination = cell->worldSpace->GetFormID();
    if (!taxi::Next(FlightRegions(), here->worldSpace->GetFormID(), destination)) return false;
    auto* base = fusionframework::forms::LookupForm<RE::TESFurniture>(0x920, "B21_Vehicles.esp");
    // Owned vehicles are promoted on boarding. An unowned cab must survive unloading its departure world too.
    const auto ship = Place(base, *player, ToVec(hub->data.location) + kUp * 650.0F, {0, 0, hub->data.angle.z}, true).get();
    if (!ship) return false;
    if (!ConfigOf(ship.get()) || !RoutedRotor(*ConfigOf(ship.get()))) {
        Remove(ship->GetHandle());
        return false;
    }
    auto& v = voyage.emplace();
    v.ship = ship->GetFormID();
    v.to = {.world = destination, .x = data->position.x, .y = data->position.y, .z = data->position.z,
        .name = std::string(RE::TESFullName::GetFullName(*cell->worldSpace))};
    v.taxi = true;
    spdlog::info("vehicles: taxi {:08X} to {:08X} at {:.0f} {:.0f} {:.0f}", v.ship, destination, v.to.x, v.to.y, *v.to.z);
    return true;
}

void StepTaxi(RE::PlayerCharacter& player, RE::TESObjectREFR& ship, Voyage& v, float delta)
{
    if (trip.vehicle) return;
    const bool arrived = v.leg == airship::Leg::kDescend;
    if (drive && drive->handle == ship.GetHandle()) {
        if (!drive->standing && arrived) GetOut(*drive, player, ship, Vec3{v.to.x, v.to.y, *v.to.z}, true);
        v.arriving = 0;
        v.boarding = true;
        return;
    }
    if (arrived || (v.arriving += delta) > 12.0F) {
        EndVoyage(arrived ? i18n::Format("Arrived at {}.", v.to.name) : i18n::Text("Vertibird taxi cancelled."));
        fuel::ForgetEngine(ship.GetFormID());
        Remove(ship.GetHandle());
    } else if (!v.boarding && !drive && ship.Get3D()) {
        v.boarding = true;
        ship.ActivateRef(&player, nullptr, 1, false, false, false);
    }
}

// An aircraft keeps its altitude between worldspaces, at least this far over the ground it comes out above (game units).
constexpr float kCrossingClearance = 2000.0F;

bool PrepareCrossing(std::uint32_t destination)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player || !drive || drive->standing || !drive->built || trip.vehicle || drive->joint || drive->config->rail ||
        drive->config->airship || !LiveChassis(*drive->built)) return false;
    auto vehicle = drive->handle.get();
    if (!vehicle || !vehicle->GetParentCell() || Destroyed(*vehicle) || FerryConfig(*vehicle) ||
        MooringOf(*vehicle) || CargoOf(*vehicle)) return false;
    auto& b = *drive->built;
    const auto& body = BodyOf(b);
    const auto& velocity = MotionOf(b.np, body)->linearVelocity;
    const auto at = ToVec(vehicle->data.location);
    const auto airborne = (drive->config->plane || drive->config->rotor) && Airborne(*drive);
    const auto heading = Heading(FrameOf(body).rotation.c1);
    const Vec3 speed{velocity.x, velocity.y, velocity.z};
    if (!vehicle->GetParentCell()->worldSpace || !std::isfinite(heading) || !std::isfinite(speed.Length())) return false;
    trip.vehicle = vehicle;
    trip.departure = vehicle->GetParentCell()->worldSpace;
    trip.origin = at;
    trip.crossing = destination;
    trip.heading = heading;
    trip.velocity = speed;
    trip.running = havok::RunningOf(*b.objects);
    trip.dived = Dived(*drive);
    if (auto* camera = RE::PlayerCamera::GetSingleton(); drive->chase && camera && camera->cameraRoot)
        trip.chaseOffset = ToVec(camera->cameraRoot->world.translate) - ToVec(player->data.location);
    if (const auto* look = LookOfSeat(); look && FirstPerson()) trip.look = *look;
    if (auto* root = vehicle->Get3D()) trip.model = CrossingModel(*root);
    // Past a worldspace's last LAND nothing is under an aircraft: it is in the air all the same.
    if (airborne) trip.clearance = std::max(1.0F, at.z - GroundTop(*vehicle->GetParentCell(), at).value_or(at.z - kCrossingClearance));
    trip.landing = FrameOf(body).rotation;
    // A rotorcraft skimming a ridge can touch down just as the next region opens over water.
    if (drive->powered && RoutedRotor(*drive->config)) {
        const float minimum = drive->routed ? npcflight::RouteHeight(drive->config->rotor->flight) : rotor::kGearUpHeight * kHavokToGame;
        trip.clearance = std::max(trip.clearance, minimum);
    }
    spdlog::info("vehicles: crossing {:08X} to {:08X}, heading {:.2f}, speed {:.1f} m/s, clearance {:.0f}",
        vehicle->GetFormID(), destination, trip.heading, trip.velocity.Length(), trip.clearance);
    // Physics belongs to the departing world. The driver, view, controls and HUD belong to the trip.
    if (const auto* root = vehicle->Get3D()) HoldEngine(*drive, *root);
    StopEffects(*drive, drive->loopsHeld);
    // While its cell is still loaded: afterwards the light can no longer be found to remove it.
    LeaveLight(*vehicle);
    Unbuild(*drive);
    RestoreGroup(*drive, vehicle.get());
    return true;
}
bool ResumeDrive(RE::PlayerCharacter& player, float delta);

// The engine put the player somewhere (a door, fast travel), however near: for TeamAboard, and HoldOnDeck.
std::atomic<bool> playerPlaced{}, deckPlaced{};
struct PlacedSink : RE::BSTEventSink<RE::PositionPlayerEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::PositionPlayerEvent& event, RE::BSTEventSource<RE::PositionPlayerEvent>*) override
    {
        using Event = RE::PositionPlayerEvent;
        if (event.type == Event::kPrePositionPlayer && (!trip.crossing || trip.world)) ClearTrip();
        // Only PlayerCharacter::FastTravel sends the package events. The engine has already cleared
        // the chair, but the old cell and its Havok world are still here until it moves the player.
        if (event.type == Event::kPositionPlayerPreUpdatePackages && drive && !drive->standing) {
            trip.vehicle = drive->handle.get();
            End();
            // Stepping away from a helm normally leaves the ship moving. It may have to stay here.
            if (trip.vehicle && drifter && drifter->ship == trip.vehicle->GetFormID()) EndDrift();
            if (trip.vehicle && FerryConfig(*trip.vehicle)) HaltFerry(*trip.vehicle);
        }
        if (event.type == Event::kFinishPositionPlayer) {
            playerPlaced = deckPlaced = true;
            if (trip.vehicle || (voyage && voyage->model)) {
                auto* player = RE::PlayerCharacter::GetSingleton();
                auto* cell = player ? player->GetParentCell() : nullptr;
                if (cell && cell->IsExterior() && cell->worldSpace) {
                    if (voyage && voyage->model && voyage->crossing == cell->worldSpace->GetFormID())
                        AttachCrossingModel(voyage->model.get(), *cell);
                    if (!trip.vehicle) return RE::BSEventNotifyControl::kContinue;
                    trip.world = cell->worldSpace;
                    trip.arrival = ToVec(player->data.location);
                    if (trip.model && drive && trip.crossing == trip.world->GetFormID()) {
                        trip.model->local.translate = ToNi(trip.arrival - trip.landing.Apply(drive->seatOnRoot));
                        AttachCrossingModel(trip.model.get(), *cell);
                    }
                } else ClearTrip();
            }
        }
        return RE::BSEventNotifyControl::kContinue;
    }
};
// Seconds since, while the team may be due aboard.
std::optional<float> teamDue;
int teamTries = 0;

// The player set down aboard, on deck or in the Quarters, has the team brought to them. On deck the engine's own
// followers fall past the hull before it loads, and B21_Teams leaves members of the same worldspace where they are.
void TeamAboard(RE::PlayerCharacter& player, RE::TESObjectREFR& ship, const Airship& a, const RE::TESObjectREFR& quartersExit, float delta)
{
    // The engine brings whom it will first.
    constexpr float kEngineSeconds = 2.0F, kOnDeck = 400.0F;
    if (playerPlaced.exchange(false)) teamDue = 0.0F, teamTries = 3;
    if (!teamDue || (*teamDue += delta) < kEngineSeconds) return;
    const auto* cell = player.GetParentCell();
    const bool waiting = !cell || homeHeld || (!cell->IsInterior() && !ship.Get3D());
    if (waiting && *teamDue < kJumpWaitSeconds) return;
    teamDue.reset();
    if (waiting || (voyage && voyage->riding)) return;
    const bool aboard = cell->IsInterior() ? cell == quartersExit.GetParentCell()
                                           : ship.GetParentCell() && ship.GetParentCell()->worldSpace == cell->worldSpace &&
            Aboard(player, a, ToVec(ship.data.location), RotateZ(-ship.data.angle.z));
    if (!aboard) return;
    static const Drive nobody;
    std::vector<std::uint32_t> crew;
    // Fallen from a ship high up, they are on the ground out of any near range.
    for (const auto* companion : FindCompanions(nobody, player, true)) crew.push_back(companion->GetFormID());
    // One from an unloaded cell is put on the ground as their 3D loads: looked for again.
    if (BringTeam(player, std::move(crew), kOnDeck) && --teamTries > 0) teamDue = 0.0F;
}

void StepWheel(RE::PlayerCharacter& player, RE::TESObjectREFR& ship, RE::TESObjectREFR& door, RE::TESObjectREFR& exit, float delta)
{
    constexpr float kRetrySeconds = 1.0F;
    const auto* cell = player.GetParentCell();
    const bool outside = cell && !cell->IsInterior();
    const auto use = [&](RE::TESObjectREFR& ref) { ref.ActivateRef(&player, nullptr, 1, false, false, false); };
    const auto tries = static_cast<int>(wheelTimer / kRetrySeconds);
    wheelTimer += delta;
    switch (wheel) {
    case Wheel::kNone: return;
    case Wheel::kAsked:
        wheel = Wheel::kOut;
        wheelTimer = 0;
        return use(exit);
    case Wheel::kOut:
        if (drive) wheel = drive->handle == ship.GetHandle() ? Wheel::kSteering : Wheel::kNone;
        else if (wheelTimer > kJumpWaitSeconds) wheel = Wheel::kNone;
        else if (outside && !homeHeld && ship.Get3D() && static_cast<int>(wheelTimer / kRetrySeconds) != tries) use(ship);
        return;
    case Wheel::kSteering:
        if (drive) return;
        wheel = Wheel::kNone;
        // Inside, the ship on its route would wait.
        if (outside && !voyage && Aboard(player, *ConfigOf(&ship)->airship, ToVec(ship.data.location), RotateZ(-ship.data.angle.z))) use(door);
    }
}

using Place3DFn = void (*)(RE::PlayerCharacter*);
Place3DFn originalPlace3D = nullptr;

// Only the drawn height: on a keyframed body the engine places no feet, and draws the controller's own height with every
// jump it makes at the seams of the deck's collision. First person's camera goes by that height on any floor: its arms stay
// with it.
void Place3D(RE::PlayerCharacter* player)
{
    static airship::Footing footing;
    const auto* ship = FirstPerson() ? nullptr : HomeShip();
    const auto* hull = ship ? Chassis(ship->Get3D()) : nullptr;
    const auto* controller = hull ? ControllerOf(*player) : nullptr;
    const float height = player->data.location.z;
    player->data.location.z = footing.Drawn(height, controller && controller->supportBody.get() == hull, FrameStepTime());
    originalPlace3D(player);
    player->data.location.z = height;
}

void HomeAboard(RE::PlayerCharacter& player, float delta)
{
    const bool teleported = Teleported(player);
    TendShipHomes(player, teleported, delta);
    for (const auto& way : WaysOut()) AimExit(way);
    auto* ship = HomeShip();
    auto* door = HomeRef(kHomeDoor);
    auto* exit = HomeRef(kHomeExit);
    auto* marker = HomeRef(kHomeMarker);
    auto* arrival = HomeRef(kHomeArrival);
    if (!ship || !door || !exit || !marker || !arrival) {
        wheel = Wheel::kNone;
        return;
    }
    auto* command = InteriorForm(kCommandExit);
    auto* foreDoor = InteriorForm(kForeDoor);
    auto* noseDoor = HomeRef(kNoseDoor);
    const auto& a = *ConfigOf(ship)->airship;
    // Flown on out of sight (FlyUnseen), the ship's cell may be unloaded: its door, markers and the hold still go with it.
    const auto* cell = airship::DoorCell(ship->GetParentCell(), ship->GetSaveParentCell());
    if (auto* world = cell ? cell->worldSpace : nullptr) {
        HoldOnDeck(player, *ship, a, deckPlaced.exchange(false) || teleported, delta);
        const HomePlace now{ship->GetFormID(), world->GetFormID(), ToVec(ship->data.location), ship->data.angle.z};
        const HomePlace before = homeDoorAt.value_or(now);
        CarryFixtures(*world, a.home->fixtures, before, now);
        CarrySeated(player, a, before, now);
        // Mid-jump the armor is sent ahead of the ship: it is not to be carried back.
        const bool jumping = voyage && voyage->riding;
        if (before != now && (!jumping || now.world == voyage->to.world)) CarryDeckArmor(*world, before, now);
        if (!jumping) FindDeckArmor(*ship, a, now, delta);
        if (homeDoorAt != now) {
            PlaceOnShip(*door, *world, now, a.home->door);
            if (foreDoor && a.home->foreDoor) PlaceOnShip(*foreDoor, *world, now, *a.home->foreDoor);
            if (noseDoor && a.home->noseDoor) PlaceOnShip(*noseDoor, *world, now, *a.home->noseDoor);
            homeDoorAt = now;
        }
        if (homeMarkersAt != now && (homeMarkerTimer -= delta) <= 0) {
            homeMarkerTimer = kHomeMarkerSeconds;
            const bool newWorld = !homeMarkersAt || homeMarkersAt->world != now.world;
            PlaceOnShip(*marker, *world, now, {});
            PlaceOnShip(*arrival, *world, now, a.home->arrival);
            if (newWorld) AddToMap(*marker);
            owned::HomeMarkerMoved();
            homeMarkersAt = now;
        }
    }
    // Renamed or repainted, a ship at rest is called otherwise.
    if (auto* data = marker->GetMapMarkerData()) {
        const auto name = garage::DisplayName(*ship);
        if (const char* old = data->fullName.c_str(); !old || name != old) data->fullName = std::string_view(name);
    }
    TeamAboard(player, *ship, a, *exit, delta);
    if (command) StepWheel(player, *ship, *door, *command, delta);
}

void RevertVoyage()
{
    ResetShipHomes();
    if (voyage) DetachCrossingModel(voyage->model.get());
    voyage.reset();
    drifter.reset();
    homeDoorAt.reset();
    homeMarkersAt.reset();
    homeLastPlayer.reset();
    homeHeld.reset();
    deckDue = false;
    teamDue.reset();
    playerPlaced = deckPlaced = false;
    benchSeat.reset();
    deckArmor.clear();
    wheel = Wheel::kNone;
}

const RE::NiAVObject* TopOf(const RE::NiAVObject* node)
{
    while (node && node->parent) node = node->parent;
    return node;
}

// A cell still loading as the vehicle crosses into it takes the reference but not its 3D, which stays under the last
// cell's node and leaves the scene with that cell: the vehicle drives on unseen. Added to its attached cell again, the
// engine hangs the 3D there.
void RejoinScene(Built& b, const Config& config, RE::NiAVObject& root)
{
    static REL::Relocation<RE::TESObjectREFR* (*)(RE::NiAVObject*)> referenceOf{ids::FindReferenceFor3D};
    static REL::Relocation<void (*)(RE::TESObjectCELL*, RE::TESObjectREFR*, bool)> add{ids::CellAddReference};
    const auto* tes = RE::TES::GetSingleton();
    if (!tes || !tes->objRoot) return;
    const bool inScene = TopOf(&root) == TopOf(tes->objRoot);
    const bool hidden = root.GetAppCulled() && drive && drive->built && &*drive->built == &b;
    const bool visible = inScene && !hidden;
    const RE::NiPointer<RE::TESObjectREFR> ref{visible ? nullptr : referenceOf(&root)};
    auto* cell = ref && ref->Get3D() == &root && !ref->IsDisabled() && !ref->IsDeleted() && !Destroyed(*ref) ? ref->GetParentCell() : nullptr;
    if (!RejoinsScene(b.unseen, visible, cell && cell->IsAttached(), FrameStepTime())) return;
    if (hidden) {
        spdlog::warn("vehicles: restoring hidden driver vehicle {:08X} in cell {:08X}", ref->GetFormID(), cell->GetFormID());
        root.SetAppCulled(false);
        if (inScene) return;
    }
    spdlog::warn("vehicles: {} was out of the drawn scene at {:.0f} {:.0f}; added to its cell again", config.editorId, ref->data.location.x, ref->data.location.y);
    add(cell, ref.get(), false);
}

// Havok moves the shapes, but unanimated groups (doors, crane, etc.) can keep their takeoff
// bounds. The fade node then measures distance to a point halfway back along the flight.
void RefreshVehicleBounds(RE::NiNode& node)
{
    for (const auto& child : node.children)
        if (auto* group = child ? child->IsNode() : nullptr) RefreshVehicleBounds(*group);
    node.UpdateWorldBound();
}

// Crossing into another cell can leave the drawn vehicle, and the riders seated on it, where it was while its body goes
// on, until a later crossing puts the body back there. The engine does not draw it at its body again by itself, and the
// next crossing can be any distance off: from then on it is drawn there every frame.
void RejoinBody(Built& b, const Config& config, RE::NiAVObject& root, const Basis& chassis, Vec3 origin)
{
    RejoinScene(b, config, root);
    if (auto* node = root.IsNode()) RefreshVehicleBounds(*node);
    // The drawn vehicle is normally up to a few frames off its body.
    constexpr float kApart = 60.0F, kApartSeconds = 0.1F;
    const auto& body = BodyOf(b);
    const float apart = (ToVec(root.world.translate) - origin).Length();
    if (!b.adrift && apart < kApart + Length(MotionOf(b.np, body)->linearVelocity) * kHavokToGame * kApartSeconds) return;
    const auto& motion = *MotionOf(b.np, body);
    const auto linear = motion.linearVelocity;
    const auto& q = motion.orientation;
    const Vec3 spin = QuatRotate({q.x, q.y, q.z}, q.w, {motion.angularVelocity.x, motion.angularVelocity.y, motion.angularVelocity.z});
    if (!std::exchange(b.adrift, true)) {
        const auto cell = ExteriorCell(origin);
        std::string parents;
        for (const auto* up = root.parent; up; up = up->parent) parents += std::format(" <- '{}'", up->name.c_str());
        spdlog::warn("vehicles: {} is drawn {:.0f} from its body, now in cell {} {} (inverse mass {}, collision flags {:X}, parents{})", config.editorId, apart,
            cell[0], cell[1], havok::FromHalf(motion.inverseInertia[3]), b.collision->flags.flags, parents);
    }
    root.local.translate = ToNi(origin);
    root.local.rotate = ToNi(chassis);
    UpdateNode(&root);
    b.collision->SetMotionType(Preset::kDynamic);
    if (havok::FromHalf(MotionOf(b.np, BodyOf(b))->inverseInertia[3]) <= 0.0F) SetBodyMass(b.np, b.body, config.physics.mass);
    // Moving the node can stop the body.
    b.np->SetBodyVelocity(BodyId(b.body), RE::hkVector4f{linear.x, linear.y, linear.z, 0}, RE::hkVector4f{spin.x, spin.y, spin.z, 0});
}

Vec3 BodySpin(const Built& b)
{
    const auto& motion = *MotionOf(b.np, BodyOf(b));
    const auto& q = motion.orientation;
    return QuatRotate({q.x, q.y, q.z}, q.w, {motion.angularVelocity.x, motion.angularVelocity.y, motion.angularVelocity.z});
}

// On a kerb the suspension rays can alternate between full compression and no contact. The idle brake locks
// the tyres but leaves those small impulses rocking the chassis and feeding acceleration into the rider's head.
void SteadyGroundRide(Drive& d, const Built& b, const Basis& chassis, float pedal, float speedKmh, float delta)
{
    const float parked = std::exchange(b.objects->parkedSeconds, 0.0F);
    const bool moving = pedal != 0 || speedKmh >= 2.0F * kParkedKmh;
    if (moving && (!b.lean || !havok::RayCast(*b.objects))) return;
    if (d.burnout.held || d.boosting || d.verticalBoosting || d.hopHeld || d.pivoting || chassis.c2.z < 0.8F) return;
    bool front = false, rear = false;
    for (std::size_t i = 0; i < b.wheels.size(); ++i)
        if (WheelDown(b, i)) (d.config->wheels[i].axle == 0 ? front : rear) = true;
    if (moving) {
        if (!front && !rear) return;
        // Dampen suspension kick on the bike frame. Steering yaw and the rider's commanded lean are independent.
        constexpr float kBikeDamping = 60.0F;
        Push(b, chassis, {}, 1.0F - std::exp(-kBikeDamping * FrameStepTime()));
        return;
    }
    if (!front || !rear || BodySpin(b).Length() >= 0.8F) return;
    const auto& motion = *MotionOf(b.np, BodyOf(b));
    // Holding just the cab at a fixed height cancels its springs before the joint pushes the fifth wheel down.
    const bool towing = d.trailer && !d.config->trailer->dog;
    if (!towing) {
        if (parked < kParkSettleSeconds) b.objects->parkedZ = motion.centerOfMassAndMassFactor.z;
        b.objects->parkedSeconds = parked + delta;
    }
    const float hold = 1.0F - roll::Ramp(speedKmh, kParkedKmh, 2.0F * kParkedKmh);
    const auto& v = motion.linearVelocity;
    Push(b, chassis, Vec3{v.x, v.y, towing ? 0.0F : v.z} * -hold, towing ? 0.0F : hold);
    d.felt = d.felt * (1.0F - hold);
}

void DriveTracks(Drive& d, Built& b, const Basis& chassis, float pedal, float alongKmh, float speedKmh, float topSpeedKmh)
{
    const auto lost = vats::LostTracks(b.objects->ref);
    const float slew = lost ? ballistics::BrokenTrackTurn(lost, pedal, d.steer) : d.steer;
    // Havok holds each wheel against sliding sideways, so let go of the ground while pivoting.
    const bool pivot = d.powered && !d.keys.handbrake && (lost ? slew != 0 && speedKmh < kPivotMaxKmh : Pivoting(d.config->pivotDegPerS, pedal, d.steer, speedKmh));
    if (pivot != std::exchange(d.pivoting, pivot)) havok::SetGrip(*b.objects, *d.config, pivot ? kPivotGrip : 1.0F);
    if (pivot) {
        b.objects->status.positionX = 0;
        b.objects->status.handbrakeButtonPressed = false;
        // One track drags the hull round the broken one, slower than two.
        const float rate = lost ? std::max(d.config->pivotDegPerS, 20.0F) * 0.4F : d.config->pivotDegPerS;
        if (lost) b.objects->status.positionY = 0;
        const Vec3 turn = chassis.c2 * (-slew * rate * kDegToRad);
        const float rise = MotionOf(b.np, BodyOf(b))->linearVelocity.z;
        b.np->SetBodyAngularVelocity(BodyId(b.body), RE::hkVector4f{turn.x, turn.y, turn.z, 0});
        b.np->SetBodyLinearVelocity(BodyId(b.body), RE::hkVector4f{0, 0, rise, 0});
    } else if (lost) {
        b.objects->status.positionX = 0;
        b.objects->status.positionY = 0;
        b.objects->status.handbrakeButtonPressed = true;
    } else if (d.config->skidSteer) {
        // Keep the wheels straight and turn the hull at the tracks' rate, leaving pitch and roll to the suspension.
        b.objects->status.positionX = 0;
        b.objects->status.positionY = LimitedPedal(pedal, alongKmh, SkidTopSpeed(topSpeedKmh, d.steer));
        if (d.steer != 0.0F && d.powered && !d.keys.handbrake && OnWheels(b)) {
            const Vec3 spin = BodySpin(b);
            const Vec3 turn = spin - chassis.c2 * (Dot(spin, chassis.c2) + SkidYawRate(d.steer, d.config->pivotDegPerS, alongKmh / 3.6F));
            b.np->SetBodyAngularVelocity(BodyId(b.body), RE::hkVector4f{turn.x, turn.y, turn.z, 0});
        }
    }
}

#include "WreckFall.inl"

#include "NpcDrive.inl"
#include "VehicleTrader.inl"

#include "Ferry.inl"

#include "Lift.inl"

#include "Tow.inl"

#include "Carrier.inl"

std::uint32_t BayKind(const RE::TESObjectREFR& ref);

#include "GarageDoors.inl"

// A first-person body mod (Full Body First Person) ends the engine's camera update with the view where it keeps it, eased
// after the player, and the body moved under that: in a moving vehicle both trail the seat. The view goes back to the
// vehicle's eye, and the body with it, so the head stays where that mod had it from the view. Returns the body's place
// from the player's, none where nothing moved the view.
std::optional<RE::NiPoint3> TakeBackView(RE::PlayerCharacter& player)
{
    constexpr float kMoved = 0.1F;
    auto* camera = FirstPerson() ? RE::PlayerCamera::GetSingleton() : nullptr;
    auto* node = camera ? camera->cameraRoot.get() : nullptr;
    const auto* body = player.Get3D(false);
    if (!node || !body) return std::nullopt;
    // Only the node's world was moved: its local still has the engine's place.
    const auto shown = node->world.translate;
    UpdateNode(node);
    const auto back = node->world.translate - shown;
    if (back.Length() < kMoved) return std::nullopt;
    static std::once_flag said;
    std::call_once(said, [&] { spdlog::info("vehicles: a camera mod moves the first-person view ({:.1f} off the seat's eye): put back while driving", back.Length()); });
    return body->world.translate + back - player.data.location;
}

void CheckLoading(Drive& d, const RE::PlayerCharacter& player, float speedKmh, float delta);

// --- Getting on and off a two-wheeler (MountRules.h) ---
// The player steps up to the bike's left side, takes the left grip, swings the right leg over and sits (B21_Veh_BikeMount);
// getting off reverses it (B21_Veh_BikeDismount). Both clips play in place: the player is carried between the stand spot
// and the seat marker, and the hands and feet are taken onto this bike's own grips, pegs or pedals over the clip
// (pose::Pose::mounting). First person follows the same beats with the camera and the arms.

// A parked vehicle's seat: its origin and the driver marker's place (world), the chassis' axes, the seat's (the chassis
// turned by the marker's heading) and the heading a seated rider faces (Place's).
struct SeatFrame {
    Vec3 origin, seat;
    Basis chassis, seated;
    float heading = 0;
};

std::optional<SeatFrame> SeatOf(RE::TESObjectREFR& ref)
{
    const auto* root = ref.Get3D();
    const auto* furniture = ref.GetObjectReference() ? ref.GetObjectReference()->As<RE::TESFurniture>() : nullptr;
    if (!root || !furniture || furniture->markersArray.empty()) return std::nullopt;
    const auto& marker = furniture->markersArray[0];
    const Basis chassis = FromNi(root->world.rotate);
    const Vec3 origin = ToVec(root->world.translate);
    return SeatFrame{origin, origin + chassis.Apply(ToVec(marker.position)), chassis, Compose(chassis, RotateZ(-marker.heading)), Heading(chassis.c1) + marker.heading};
}

RE::NiAVObject* SteeringOf(RE::TESObjectREFR& ref, const Config& config)
{
    auto* root = ref.Get3D();
    return root && !config.rider.steeringNode.empty() ? root->GetObjectByName(RE::BSFixedString(config.rider.steeringNode)) : nullptr;
}

// The stand spot (MountRules.h StandSpot) on the ground, world; none without room there: ExitSpot's test, a floor no
// higher than a knee over the ground under the seat and nothing at waist height between it and the seat.
std::optional<Vec3> StandWorld(RE::TESObjectREFR& ref, const Config& config, const SeatFrame& s)
{
    constexpr float kAbove = 120.0F, kBelow = 200.0F, kKnee = 30.0F, kWaist = 60.0F;
    auto* cell = ref.GetParentCell();
    auto* steering = SteeringOf(ref, config);
    if (!cell || !cell->GetbhkWorld() || !steering) return std::nullopt;
    const Vec3 grip = ToVec(steering->world.translate) + s.chassis.Apply(config.rider.hands[0]);
    const Vec3 spot = s.seat + s.seated.Apply(mount::StandSpot(Dot(grip - s.seat, s.seated.c1), Dot(s.seat - s.origin, s.chassis.c2)));
    const auto floor = ExitPick(*cell, spot + kUp * kAbove, spot - kUp * kBelow);
    if (!floor || floor->z > spot.z + kKnee) return std::nullopt;
    if (ExitPick(*cell, Vec3{s.seat.x, s.seat.y, floor->z + kWaist}, *floor + kUp * kWaist)) return std::nullopt;
    return floor;
}

// PoseRider's pose on a parked two-wheeler, the steering straight and the left foot down, offsets from the player's origin
// `at` (facing `heading`): what getting on goes to and getting off comes from.
pose::Pose ParkedPose(const Config& config, RE::TESObjectREFR& ref, const SeatFrame& s, Vec3 at, float heading)
{
    const auto& rider = config.rider;
    pose::Pose asked;
    asked.tilt = Compose(s.seated, Transposed(Stood(heading, 0.0F)));
    asked.forward = s.seated.c1;
    asked.right = s.seated.c0;
    if (auto* steering = SteeringOf(ref, config)) {
        asked.grip = asked.steady = true;
        asked.gripRadius = rider.gripRadius;
        asked.armReach = rider.armReach;
        for (std::size_t side = 0; side < 2; ++side) {
            asked.hands[side] = ToVec(steering->world.translate) + s.chassis.Apply(rider.hands[side]) - at;
            asked.grips[side] = s.chassis.Apply(GripAxis(rider.grips[side], Unit(rider.steeringAxis), rider.hands[side]));
        }
    }
    RE::NiAVObject* pedals[2]{};
    if (auto* root = ref.Get3D(); root && rider.pedals)
        for (std::size_t side = 0; side < 2; ++side) pedals[side] = root->GetObjectByName(RE::BSFixedString(rider.pedals->pedals[side]));
    if (pedals[0] && pedals[1]) {
        pose::CrankFeet(asked, s.seated, ToVec(pedals[0]->world.translate) - at, ToVec(pedals[1]->world.translate) - at);
    } else if (rider.feet) {
        asked.pedal = true;
        asked.feet[1] = s.origin + s.chassis.Apply((*rider.feet)[1]) - at + s.seated.Apply(kAnkleOverPedal);
        const Planted planted = PlantFoot((*rider.feet)[0], 0.0F, 1.0F);
        asked.feet[0] = s.origin + s.chassis.Apply(planted.ankle) - at;
        asked.groundUp = s.chassis.Apply(planted.up);
        asked.footFlat = 1;
        asked.leanRoll = -kCounterLean * kStandLean;
    }
    return asked;
}

struct Mounting {
    RE::ObjectRefHandle handle;
    const Config* config = nullptr;
    bool off = false, playing = false, grouped = false, first = false;
    float fromPitch = 0;
    Vec3 cameraOffset;
    Vec3 eyeShift;
    std::optional<float> armsFov;
    float time = 0, wait = 0;
    // The stand spot from the seat marker, the seat's axes.
    Vec3 stand;
    // Getting on: where the player stood and the way they faced, glided from onto the stand spot (kGlideSeconds).
    Vec3 from;
    float fromHeading = 0;
    std::uint32_t savedGroup = 0xFFFF'FFFF, savedPlayerGroup = 0xFFFF'FFFF;
};
std::optional<Mounting> mounting;

RE::TESIdleForm* MountIdle(bool off) { return fusionframework::forms::LookupForm<RE::TESIdleForm>(off ? 0x000994 : 0x000993, "B21_Vehicles.esp"); }

// While the clip plays the player neither moves, fights, activates nor changes the view (an input-enable layer of its own).
void HoldStill(bool on)
{
    static RE::BSTSmartPointer<RE::BSInputEnableLayer> layer;
    auto* inputs = RE::BSInputEnableManager::GetSingleton();
    if (!inputs || (!layer && !inputs->AllocateNewLayer(layer, "B21_Vehicles mount")) || !layer) return;
    using Flag = RE::UserEvents::USER_EVENT_FLAG;
    for (const auto flag : {Flag::kMovement, Flag::kActivate, Flag::kPOVSwitch, Flag::kFighting, Flag::kSneaking, Flag::kJumping, Flag::kVATS})
        inputs->EnableUserEvent(layer->layerID, flag, !on, RE::UserEvents::SENDER_ID::kScript);
}

// The player and the bike ignore each other while one is carried onto the other, as a seated rider and the chassis do
// (Begin; getting off, GetOut has given both their own groups back already).
void GroupWithBike(Mounting& m, RE::PlayerCharacter& player, RE::TESObjectREFR* ref, bool on)
{
    if (on == m.grouped) return;
    m.grouped = on;
    auto* root = ref ? ref->Get3D() : nullptr;
    if (on) {
        m.savedPlayerGroup = SetRiderGroup(player, kCameraGroup);
        if (auto* collision = Chassis(root); collision && collision->GetBody()) {
            m.savedGroup = collision->GetBody()->m_collisionFilterInfo >> 16;
            RE::bhkWorld::SetCollisionGroup(root, kCameraGroup, true, true);
        }
        return;
    }
    SetRiderGroup(player, std::exchange(m.savedPlayerGroup, 0xFFFF'FFFF));
    if (const auto group = std::exchange(m.savedGroup, 0xFFFF'FFFF); group != 0xFFFF'FFFF && root) RE::bhkWorld::SetCollisionGroup(root, group, true, true);
}

// Getting on, once the clip has played (`finished`) or broken off: seated at once, the drive beginning on the next update.
// Getting off: stood where the clip left the player.
void EndMount(RE::PlayerCharacter& player, RE::TESObjectREFR* ref, bool finished, bool cancel = false)
{
    auto m = std::move(*mounting);
    mounting.reset();
    if (auto* camera = RE::PlayerCamera::GetSingleton(); camera && m.armsFov) camera->firstPersonFOV = *m.armsFov;
    HoldStill(false);
    GroupWithBike(m, player, ref, false);
    if (auto* controller = ControllerOf(player)) controller->fakeSupport = false;
    spdlog::info("vehicles: {} {} {}", m.off ? "got off" : "got on", m.config->editorId, finished ? "" : "(broken off)");
    if (!cancel && !m.off && ref && !ref->IsDeleted() && !Destroyed(*ref) && !player.IsDead(false)) {
        steppedOn = finished;
        // The pose stays until the drive's own (PoseRider) replaces it: both are the seated pose by now.
        if (player.PutActorInChairBedQuick(ref, 0)) return;
        steppedOn = false;
    }
    if (!m.first) StopSeatIdle(player);
    pose::Clear();
}

bool StartMount(RE::PlayerCharacter& player, RE::TESObjectREFR& ref, const Config& config)
{
    const bool first = FirstPerson();
    if ((first && !config.firstPerson) || !config.rider.posed) return false;
    const auto s = SeatOf(ref);
    const auto stand = s ? StandWorld(ref, config, *s) : std::nullopt;
    if (!stand) {
        spdlog::info("vehicles: no room to get on {} from its left; the engine's sit", config.editorId);
        return false;
    }
    const bool ready = player.weaponState == RE::WEAPON_STATE::kSheathed;
    if (!ready) player.DrawWeaponMagicHands(false);
    if (ready && !first && !PlayIdle(player, MountIdle(false))) {
        spdlog::warn("vehicles: the mount clip did not play on {}; the engine's sit", config.editorId);
        return false;
    }
    Mounting m;
    m.handle = ref.GetHandle();
    m.config = &config;
    m.playing = ready;
    m.first = first;
    if (first) m.cameraOffset = settings::CameraFor(config.key).offset;
    m.fromPitch = player.data.angle.x;
    m.stand = s->seated.ApplyInverse(*stand - s->seat);
    m.from = ToVec(player.data.location);
    m.fromHeading = player.GetHeading();
    GroupWithBike(m, player, &ref, true);
    mounting = std::move(m);
    HoldStill(true);
    return true;
}

// Out of the drive (GetOut at once, onto the stand spot) and back onto the seat, where the clip starts: the last pose
// drawn is held over the stand-up's reset (pose::HoldLast).
bool StartDismount(Drive& d, RE::PlayerCharacter& player, RE::TESObjectREFR& ref)
{
    if (player.GetWeaponMagicDrawn() || RE::PowerArmor::PlayerInPowerArmor() || !d.config->rider.posed) return false;
    const auto s = SeatOf(ref);
    const auto stand = s ? StandWorld(ref, *d.config, *s) : std::nullopt;
    const bool first = FirstPerson();
    if (!stand || (!first && !MountIdle(true))) return false;
    if (!first) pose::HoldLast();
    Mounting m;
    m.first = first;
    m.cameraOffset = DriverCamera(d).offset;
    m.fromPitch = player.data.angle.x;
    m.fromHeading = player.GetHeading();
    GetOut(d, player, ref, stand, true);
    player.SetPosition(ToNi(s->seat), true);
    if (!first) player.SetHeading(s->heading);
    m.handle = ref.GetHandle();
    m.config = d.config;
    m.off = true;
    m.playing = first || PlayIdle(player, MountIdle(true));
    m.stand = s->seated.ApplyInverse(*stand - s->seat);
    GroupWithBike(m, player, &ref, true);
    mounting = std::move(m);
    HoldStill(true);
    return true;
}

// Ahead of the engine's player update (PreUpdate), as Seat: the player carried along the path, the pose asked.
void Mount(RE::PlayerCharacter& player, float delta)
{
    // How long a clip may take to start playing (the stand-up's reset can refuse it for a frame).
    constexpr float kIdleWaitSeconds = 0.3F, kHolsterWaitSeconds = 2.0F;
    if (!mounting) return;
    auto& m = *mounting;
    const auto ref = m.handle.get();
    const auto s = ref && !ref->IsDeleted() && !Destroyed(*ref) ? SeatOf(*ref) : std::nullopt;
    if (!s || player.IsDead(false) || FirstPerson() != m.first) return EndMount(player, ref.get(), false);
    if (!m.playing) {
        // The holster animation owns the arms until the graph has finished putting the weapon away.
        m.playing = (m.off || player.weaponState == RE::WEAPON_STATE::kSheathed) && (m.first || PlayIdle(player, MountIdle(m.off)));
        if (!m.playing) {
            if ((m.wait += delta) > (m.off ? kIdleWaitSeconds : kHolsterWaitSeconds)) EndMount(player, ref.get(), false);
            return;
        }
        m.from = ToVec(player.data.location);
        m.fromHeading = player.GetHeading();
        m.fromPitch = player.data.angle.x;
    }
    m.time += delta;
    if (m.time >= (m.off ? mount::kOffSeconds : mount::kOnSeconds)) return EndMount(player, ref.get(), true);
    const auto w = mount::WeightsAt(m.off, m.time);
    Vec3 at = s->seat + s->seated.Apply(mount::OriginAt(m.stand, w));
    float heading = s->heading;
    if (!m.off || m.first) {
        const float turn = Eased(std::min(1.0F, m.time / (m.first ? 0.5F : mount::kGlideSeconds)));
        if (!m.off) at = m.from + (at - m.from) * Eased(std::min(1.0F, m.time / mount::kGlideSeconds));
        heading = m.fromHeading + std::remainder(heading - m.fromHeading, 2.0F * kPi) * turn;
    }
    if (m.first) {
        const auto view = mount::ViewAt(m.off, m.time, m.fromPitch, w);
        player.data.angle.x = view.pitch;
        at = at + s->chassis.Apply((m.config->firstPersonEye + m.cameraOffset) * w.path + view.shift);
        if (auto* camera = RE::PlayerCamera::GetSingleton()) {
            if (!m.armsFov) m.armsFov = camera->firstPersonFOV;
            camera->firstPersonFOV = camera->worldFOV;
        }
    }
    if (HasCellAt(player, at)) player.SetPosition(ToNi(at), true);
    HoldRider(player);
    player.SetHeading(heading);
    auto asked = ParkedPose(*m.config, *ref, *s, at, heading);
    if (m.first) {
        asked.firstPerson = true;
        asked.pedal = false;
        asked.tilt = Compose(s->seated, Transposed(Stood(heading, player.data.angle.x)));
        for (std::size_t side = 0; side < 2; ++side) {
            const auto grip = s->seated.ApplyInverse(asked.hands[side] - m.eyeShift);
            asked.hands[side] = s->seated.Apply(mount::ReachGrip(grip, side, w.hands[side]));
        }
        asked.chest = (asked.hands[0] + asked.hands[1]) * 0.5F - s->seated.c2 * kChestDrop;
    } else {
        asked.mounting = w;
        asked.pinShift = s->seated.Apply(mount::PinShift(m.stand, w));
    }
    pose::Set(player, asked);
    if (auto* arms = m.first ? player.Get3D(true) : nullptr) UpdateNode(arms);
}

// --- A vertibird's planned route (PlanRoute) ---------------------------------------------------------------------
//
// Aboard, the player takes a free door gun, and the companion at it the controls (SwitchSeat); with no companion at a gun,
// the one in the passenger seat changes places with the player. Each frame npcflight's pilot flies to the destination,
// keeping clearance over what is under and ahead of it, and within kRouteLandReach the land key's landing sets it down; landed there,
// the route ends. The player taking the controls back, or the pilot lost, ends it too.

// The companion flying from the passenger seat, if that is where the pilot came from.
Drive::Passenger* SeatedPilot(Drive& d)
{
    if (!d.copilot) return nullptr;
    const auto found = std::ranges::find(d.passengers, d.copilot, &Drive::Passenger::actor);
    return found == d.passengers.end() ? nullptr : &*found;
}

// The player and the passenger change seats. shortcut: the footrests are mirrored across the chassis, as a vertibird's
// two front seats are; a cockpit whose seats are not mirror images would need the driver seat's own.
void SwapWithPilot(Drive& d, Drive::Passenger& p)
{
    std::swap(d.seat, p.seat);
    if (p.footrest) {
        const auto [left, right] = *p.footrest;
        p.footrest = std::array{Vec3{-right.x, right.y, right.z}, Vec3{-left.x, left.y, left.z}};
    }
}

bool TakeRoutePilot(Drive& d, RE::PlayerCharacter& player, RE::TESObjectREFR& ref, float heading)
{
    if (std::ranges::any_of(d.gunners, CanTakeWheel)) {
        for (std::size_t i = 0; i < d.config->gunners.size(); ++i) {
            if (!GunFree(d, ref, i)) continue;
            SwitchSeat(d, player, ref, i, heading);
            return static_cast<bool>(d.copilot);
        }
        return false;
    }
    static auto* person = fusionframework::forms::LookupForm<RE::BGSKeyword>(0x013794, "Fallout4.esm");
    // Seat 1 is beside the driver's (RideOf gives it to the first person aboard).
    const auto seated = std::ranges::find_if(d.passengers, [](const Drive::Passenger& p) {
        const auto actor = ActorOf(p.actor);
        return actor && p.ride == 1 && !p.cart && !actor->IsDead(true) && !IsDog(*actor) &&
            gunner::MayPilot(actor->race && actor->race->HasKeyword(person), RE::PowerArmor::ActorInPowerArmor(*actor), false);
    });
    if (seated == d.passengers.end()) return false;
    d.copilot = seated->actor;
    d.driverSeat = d.seat;
    SwapWithPilot(d, *seated);
    pose::Clear();
    d.keys = {};
    d.climb = d.descend = d.boost = d.boostHeld = false;
    spdlog::info("vehicles: {:08X} takes the controls from the passenger seat", ActorOf(d.copilot)->GetFormID());
    return true;
}

void StepRoute(Drive& d, RE::PlayerCharacter& player, RE::TESObjectREFR& ref, float heading)
{
    const bool routed = voyage && voyage->ship == ref.GetFormID() && RoutedRotor(*d.config);
    if (!d.routed) {
        if (!routed) return;
        if (!TakeRoutePilot(d, player, ref, heading)) {
            if (!voyage->taxi) return EndVoyage(i18n::Format("{} needs a companion along who can fly it.", garage::DisplayName(ref)));
            const auto& seats = d.config->seats;
            if (seats.size() > 1 && !std::ranges::contains(d.passengers, 1u, &Drive::Passenger::ride)) {
                d.driverSeat = d.seat;
                d.seat = d.seat + (seats[1].offset - seats[0].offset) * kHavokToGame;
            }
        }
        d.routed = true;
        d.routeLanding = false;
        d.routePilot = {};
        return;
    }
    if (routed && voyage->taxi) return;
    auto* seated = SeatedPilot(d);
    const auto pilot = d.copilot ? ActorOf(d.copilot) : nullptr;
    if (routed && pilot && !pilot->IsDead(true) && (seated || std::ranges::contains(d.gunners, d.copilot, &Drive::Gunner::actor))) return;
    // Ended: the player at a gun stays there, the driver's seat is taken back from the passenger seat.
    if (seated) SwapWithPilot(d, *seated);
    if (const auto seat = std::exchange(d.driverSeat, std::nullopt)) {
        d.seat = *seat;
        d.copilot = {};
    } else if (!pilot || pilot->IsDead(true)) d.copilot = {};
    d.routed = false;
    if (routed) EndVoyage(i18n::Format("You have the helm: {}'s route is cancelled.", garage::DisplayName(ref)));
}

// The companion's controls on the route, none when there is no route or it has ended.
std::optional<npcflight::Course> RouteCourse(Drive& d, Built& b, RE::TESObjectREFR& ref, const Basis& chassis, Vec3 origin, float delta)
{
    if (!d.routed || !voyage || voyage->ship != ref.GetFormID()) return std::nullopt;
    const bool grounded = OnWheels(b);
    auto* cell = ref.GetParentCell();
    if (!cell || !cell->worldSpace) return npcflight::Course{};
    const auto world = cell->worldSpace->GetFormID();
    Vec3 to{voyage->to.x, voyage->to.y, origin.z};
    const auto& motion = *MotionOf(b.np, BodyOf(b));
    const Vec3 velocity{motion.linearVelocity.x, motion.linearVelocity.y, motion.linearVelocity.z};
    if (voyage->taxi && world == voyage->to.world &&
        taxi::AtPad(voyage->settled, (to - origin).Length(), origin.z - *voyage->to.z, velocity.Length(), delta)) {
        spdlog::info("vehicles: taxi {:08X} settled beside the pad at {:.0f} {:.0f} {:.0f}", ref.GetFormID(), origin.x, origin.y, origin.z);
        voyage->leg = airship::Leg::kDescend;
        return npcflight::Course{};
    }
    if (d.routeLanding) {
        if (!grounded) {
            d.landing = true;
            return npcflight::Course{};
        }
        spdlog::info("vehicles: {:08X} landed at {:.0f} {:.0f} {:.0f}", ref.GetFormID(), origin.x, origin.y, origin.z);
        if (voyage->taxi) {
            voyage->leg = airship::Leg::kDescend;
            return npcflight::Course{};
        }
        EndVoyage(i18n::Format("{} has arrived.", garage::DisplayName(ref)));
        return std::nullopt;
    }
    if (voyage->taxi && world != voyage->to.world) {
        if (voyage->legWorld != world) {
            const auto next = taxi::Next(FlightRegions(), world, voyage->to.world);
            if (!next) {
                EndVoyage(i18n::Text("The taxi route is no longer connected. You have the controls."));
                return std::nullopt;
            }
            voyage->waypoint = *next;
            voyage->legWorld = world;
        }
        to = {voyage->waypoint->x, voyage->waypoint->y, origin.z};
    } else if (!grounded && npcdrive::Level(to - origin).Length() < gunner::kRouteLandReach) {
        d.routeLanding = d.landing = true;
        return npcflight::Course{};
    }
    constexpr float kSight = 60000.0F;
    const float reach = std::min(kSight, npcdrive::Level(to - origin).Length() + rotor::kEdgeRadius);
    return npcflight::StepRoute(d.routePilot, origin, rotor::FlatForward(chassis), velocity, to, d.config->rotor->flight, voyage->taxi, delta,
        [&](Vec3 way) { return RouteAhead(*cell, origin, way, reach); });
}

// A crash hard enough to throw the rider (RiderRules.h ThrownOff): it does its damage now, as getting out ends it; the
// rider lands where a downed one would (DownSpot), knocked down away from the vehicle. The knock is queued: when it runs
// the player sits in no hull (PublishHull), which CanKnockDown would refuse. Getting out leaves the vehicle frozen as it
// lay, on its side or in the air, so it is stood up on clear ground near where it stopped, as Reset vehicle does.
void ThrowOff(Drive& d, RE::PlayerCharacter& player, RE::TESObjectREFR& ref, const Basis& chassis, Vec3 origin, Vec3 velocity)
{
    constexpr float kKnock = 3.0F;
    spdlog::info("vehicles: {} crashed at {:.0f} km/h and threw its rider", d.config->editorId, std::hypot(d.lastVelocity.x, d.lastVelocity.y) * 3.6F);
    Crash(d, ref, velocity, 0.0F, true);
    GetOut(d, player, ref, DownSpot(ref, d), true);
    if (auto* process = player.currentProcess) process->KnockExplosion(&player, ToNi(origin), kKnock);
    F4SE::GetTaskInterface()->AddTask([id = ref.GetFormID(), origin, heading = UprightHeading(chassis)] {
        auto* vehicle = RE::TESForm::GetFormByID<RE::TESObjectREFR>(id);
        const auto* config = ConfigOf(vehicle);
        if (!config || vehicle->IsDeleted() || Destroyed(*vehicle)) return;
        if (const auto place = FindUnstuck(*vehicle, origin, heading)) {
            MoveParked(*vehicle, *config, place->origin, RefAngles(place->axes));
            Ground(*vehicle, *config);
        }
    });
}

#include "Parachute.inl"

// A creature down from too high: hurt by the drop past what it lands from, it goes over backwards and its rider is thrown.
void Tumble(Drive& d, RE::PlayerCharacter& player, RE::TESObjectREFR& ref)
{
    constexpr float kHurt = 0.5F, kKnock = 3.0F;
    const float past = d.walking->leap.dropped - d.config->mech->creature->fall;
    const Vec3 origin = ToVec(ref.data.location);
    spdlog::info("vehicles: {} fell {:.0f} and threw its rider", d.config->editorId, d.walking->leap.dropped);
    if (healthOn) DamageUnresisted(ref, past * kHurt);
    GetOut(d, player, ref, DownSpot(ref, d), true);
    if (auto* process = player.currentProcess) process->KnockExplosion(&player, ToNi(origin), kKnock);
}

void Driving(RE::PlayerCharacter& player, RE::TESObjectREFR& ref, float delta)
{
    auto& d = *drive;
    // The Keybindings page can change a key while the player drives.
    auto& keys = controlProfiles[bindings::ModeOf(*d.config)];
    const auto before = keys.keys;
    settings::ReadKeys(keys, bindings::ModeOf(*d.config));
    if (keys.keys != before) {
        ReleaseControls(d);
        StopFireLoop(d);
    }
    // At 0 health the engine has set off the explosion: the riders get out of the wreck at once, beside it where
    // there is room, and take the blast there; in the air, clear of the wreck as it falls.
    const auto wrecked = [&] {
        auto* root = ref.Get3D();
        const auto place = !root          ? ExitPlace{}
            : d.config->boat || d.swimming || Paddling(d) ? BoatExit(ref, FromNi(root->world.rotate), ToVec(ref.data.location), d)
                             : ExitSpot(ref, FromNi(root->world.rotate), ToVec(ref.data.location), d);
        spdlog::info("vehicles: {} {}", d.config->editorId, IsCreature(*d.config) ? "downed" : "destroyed");
        const Vec3 velocity = d.haveVelocity ? d.lastVelocity : Vec3{};
        const bool falling = LetFall(ref, velocity);
        if ((falling || ((d.config->plane || d.config->rotor) && HeightAboveGround(ref, ToVec(ref.data.location)) > plane::kAloft)) &&
            BailOut(d, player, ref, true)) return;
        const auto clear = falling ? ClearOfFall(ref, velocity) : std::nullopt;
        GetOut(d, player, ref, clear ? clear : place.way == ExitWay::kNone ? std::nullopt : std::optional{place.spot}, true);
    };
    if (d.walking && d.walking->tumbled) return Tumble(d, player, ref);
    if (Destroyed(ref)) return wrecked();
    auto* cell = ref.GetParentCell();
    // Past the last cell Havok can retire the motion before the scene object disappears.
    if (d.built && (!cell || cell->GetbhkWorld() != d.built->world.get() || ref.Get3D() != d.built->collision->sceneObject || !LiveChassis(*d.built))) Unbuild(d);
    const bool loading = HasTrailerRamp(*d.config) && HoldFlatbed(d, ref);
    if (!loading && !d.built && !d.unbuildable && !d.config->airship && !d.config->mech && !FerryConfig(ref) && !MooringOf(ref) && !CargoOf(ref)) {
        Build(d, ref);
    }
    auto* root = ref.Get3D();
    if (!root) return;
    StepEngineOff(d);
    const auto bodyAside = TakeBackView(player);

    float speedKmh = 0;
    float horizontalKmh = 0;
    Basis chassis = FromNi(root->world.rotate);
    Vec3 origin = ToVec(ref.data.location);
    if (d.built && d.crossingSettle > 0) {
        d.crossingSettle -= delta;
        const auto& body = BodyOf(*d.built);
        // A missed rock between the footprint samples can leave a car balanced on its chassis.
        const bool stranded = d.crossingSettle <= 0 && WheelsDown(*d.built) * 2 <= d.built->wheels.size();
        if ((FrameOf(body).rotation.c2.z < 0.8F || stranded) && Length(MotionOf(d.built->np, body)->linearVelocity) < 1.0F) {
            d.crossingSettle = 0;
            Unstuck(d, ref);
        }
    }
    if ((d.built || d.walking) && d.unstuck.Step(delta, kUnstuckHoldSeconds)) {
        if (d.walking) UnstuckMech(d, ref), origin = ToVec(ref.data.location);
        else Unstuck(d, ref);
    }
    if (d.built) {
        auto& b = *d.built;
        const auto& body = BodyOf(b);
        const auto frame = FrameOf(body);
        chassis = frame.rotation;
        origin = b.refOrigin + (frame.translation - b.bodyOrigin) * kHavokToGame;
        RejoinBody(b, *d.config, *root, chassis, origin);
        const auto& moving = MotionOf(b.np, body)->linearVelocity;
        d.felt = chassis.ApplyInverse(d.seatAcceleration.Sample({moving.x, moving.y, moving.z}, FrameStepTime()));
        speedKmh = Length(moving) * 3.6F;
        if (adaptiveHighSpeedLoading) horizontalKmh = std::hypot(moving.x, moving.y) * 3.6F;
        else d.loading.BySpeed(speedKmh);
        const bool inFlight = InFlight(d.config->plane || (d.config->rotor && !d.afloat), OnWheels(b), speedKmh / 3.6F, d.config->rotor && d.powered && d.throttle >= 1.0F);
        if (InWater(d, b, player, ref, chassis, origin, speedKmh, inFlight, delta)) return;
        Crash(d, ref, {moving.x, moving.y, moving.z}, delta);
        // The crash's damage can take the last health: the engine swaps the wreck in at once and frees the chassis
        // body, so nothing below may touch it.
        if (Destroyed(ref)) return wrecked();
        const float lastKmh = d.haveVelocity ? std::hypot(d.lastVelocity.x, d.lastVelocity.y) * 3.6F : 0.0F;
        if (riderStunts && ThrownOff(d.config->rider.crashG, lastKmh, std::hypot(moving.x, moving.y) * 3.6F, d.felt.y, chassis.c2.z))
            return ThrowOff(d, player, ref, chassis, origin, {moving.x, moving.y, moving.z});
        Sinking(d, b, delta);

        auto input = Steered(d);
        const float alongKmh = Dot(Vec3{moving.x, moving.y, moving.z}, chassis.Apply(kForward)) * 3.6F;
        if (d.copilot && !d.config->plane && (!d.config->rotor || d.afloat)) input = d.course.Drive(Heading(chassis.c1), alongKmh / 3.6F);
        const bool road = skid::RoadWheels(*d.config);
        const float spinPedal = !road || d.mine || d.copilot ? 0.0F : skid::BurnoutPedal(d.keys, input.positionY);
        const float load = d.config->plane || d.config->rotor ? d.throttle
            : d.config->boat || d.config->hover ? std::abs(input.positionY)
                                           : std::min(1.0F, fuel::PedalLoad(input.positionY, b.objects->instance.isReversing) + (d.vacuuming ? vacuum::kLoad : 0.0F));
        // A rocket ship's sails burn nothing: its fuel is for the rockets.
        const float burning = RocketShip(*d.config) && d.throttle <= 0.0F ? 0.0F : delta;
        const auto layout = garage::Drive(ref);
        bool planted = false;
        if (spinPedal > 0 || d.burnout.revs > 0 || (road && handling.drifting && (d.keys.handbrake || d.drift.direction))) {
            bool front = false, rear = false;
            for (std::size_t i = 0; i < b.wheels.size(); ++i)
                if (WheelDown(b, i)) (d.config->wheels[i].axle == 0 ? front : rear) = true;
            planted = d.powered && !d.pedalling && !d.copilot && !d.mine && front && rear && chassis.c2.z > 0.6F && (!d.waterZ || *d.waterZ <= origin.z);
            d.burnout.Step(*d.config, layout, spinPedal, speedKmh, planted, delta, handling, input.positionX, alongKmh);
        }
        d.distress.Check(ref, *d.config);
        const float rate = d.config->fuelRate * DriveFuel(*d.config, layout) * d.distress.damage.fuelUse;
        const bool heldUp = d.config->hover || ((d.config->plane || d.config->rotor) && Airborne(d));
        // A boat bobs where it lies: only the way it makes counts.
        const float wayKmh = std::hypot(moving.x, moving.y) * 3.6F;
        if (IsTaxi(ref)) d.powered = true;
        else StepEngine(d, ref, rate, d.burnout.held ? spinPedal : load, burning, fuel::EngineWorks(Controlled(d) || input.positionY != 0, heldUp, wayKmh));
        if (!d.powered) d.burnout = {};
        if (d.burnout.held) input.positionY = -d.burnout.Throttle(spinPedal, speedKmh);
        const auto& pedalled = d.config->pedalFallback;
        d.pedalling = pedalled && !d.powered;
        if (pedalled) b.objects->engine.maxTorque = d.pedalling ? pedalled->maxTorque : d.config->physics.maxTorque;
        const float topSpeedKmh = d.pedalling ? pedalled->topSpeedKmh : d.config->physics.topSpeedKmh;
        // A dead engine: the pedal only brakes, so the vehicle coasts to a stop (an aircraft's throttle closes and it
        // glides); no boost, no lights. A gas bicycle's rider pedals it on instead.
        if (!d.powered) {
            if (PedalNeedsPower(*d.config) && !d.pedalling) input.positionY = fuel::UnpoweredPedal(input.positionY, alongKmh);
            d.boost = d.verticalBoost = d.vacuuming = false;
            SetHeadlights(d, false, root);
        }
        // A stick let go centres at its own pace, not a key's.
        const bool stick = std::abs(d.keys.stickX) > kStickDeadZone;
        if (stick || d.keys.left != d.keys.right) d.stickSteers = stick;
        StepSteer(d.steer, d.steerRate, SteeringCurve(input.positionX, d.config->physics),
            d.stickSteers ? kStickSteerSeconds : d.config->physics.steerSeconds, delta);
        const float gas = std::max(0.0F, -input.positionY);
        const float slip = road ? std::atan2(-Dot(Vec3{moving.x, moving.y, moving.z}, chassis.c0) * 3.6F, std::max(0.1F, alongKmh)) : 0;
        d.drift.Step(handling.drifting && planted && d.powered && !d.burnout.held && DriveChoosable(*d.config),
                     d.keys.handbrake, input.positionX, gas, alongKmh, slip, delta);
        if (d.burnout.donut || (d.drift.amount > 0 && handling.assist > 0)) {
            const Vec3 rotation = BodySpin(b);
            const float yaw = Dot(rotation, chassis.c2);
            const float change = d.burnout.donut
                ? std::clamp(-d.steer * d.burnout.revs * 2.2F - yaw, -6.0F * delta, 6.0F * delta)
                : d.drift.YawChange(d.steer, gas, slip, yaw, handling.assist, delta);
            const Vec3 turn = rotation + chassis.c2 * change;
            b.np->SetBodyAngularVelocity(BodyId(b.body), RE::hkVector4f{turn.x, turn.y, turn.z, 0});
        }
        if ((d.logTimer += delta) >= 1.0F) {
            d.logTimer = 0;
            // The most the drawn rider and the first-person view were off the drawn seat at a draw this last second.
            const auto [riderOff, viewOff] = TakeMisses();
            const auto& gearbox = b.objects->instance;
            spdlog::debug("vehicles: {:.0f} km/h, gear {} {:.0f} rpm, steer {:.2f}, pedal {:.2f}, keys {}{}{}{}, stick {:.2f} {:.2f}, at {:.0f} {:.0f} {:.0f}, lean {:.1f} {:.1f} body {:.1f}, aim {:.0f} {:.0f}, fire {} charge {:.2f}, rider miss {:.2f}, view miss {:.2f}, step {:.1f} ms",
                speedKmh, gearbox.isReversing ? 'R' : char('1' + gearbox.currentGear), gearbox.rpm, d.steer, input.positionY, d.keys.forward ? 'W' : '-', d.keys.left ? 'A' : '-', d.keys.back ? 'S' : '-',
                d.keys.right ? 'D' : '-', d.keys.stickX, d.keys.stickY, origin.x, origin.y, origin.z, d.sway.lean.roll / kDegToRad, d.sway.lean.pitch / kDegToRad,
                d.bodyLean / kDegToRad, d.aim.at.yaw / kDegToRad, d.aim.at.pitch / kDegToRad, d.fireDown, d.power.empty() ? 0.0F : d.power[d.weaponIndex].charge,
                riderOff, viewOff, StepTime() * 1000.0F);
            LogHearing(d, *root);
            if (d.dive)
                spdlog::debug("vehicles: dive keys {}{}, {:.0f} under (chosen {:.0f}, room {:.0f}, rate {:.0f})", d.climb ? "up" : "-", d.descend ? " down" : " -",
                    d.dive->under, d.dive->chosen, d.diveRoom, d.dive->rate);
            if (const auto view = TakeViewTurn(); view.most >= view.least) {
                const auto* look = LookOfSeat();
                spdlog::debug("vehicles: first-person view {:.1f}..{:.1f} degrees off the nose, {:.1f} off its tilt, nose up {:.1f}, view up {:.1f}, look {:.1f} {:.1f}, player turned {:.1f}, camera {}, smooth {}, head sway {}",
                    view.least, view.most, view.tilt, view.nosePitch, view.viewPitch, look ? look->yaw / kDegToRad : 0.0F, look ? look->pitch / kDegToRad : 0.0F,
                    d.headingOffset / kDegToRad, static_cast<int>(cameraMode), smoothCameraOn, headSwayOn);
            }
        }
        const float steer = d.drift.Countersteer(d.steer, slip, handling.assist);
        b.objects->status.positionX = SteeringInputFor(steer, d.config->physics);
        b.objects->status.positionY = LimitedPedal(input.positionY, alongKmh, topSpeedKmh);
        // A rotorcraft has no drive on its wheels, so it only rolls by landing on the move or on a slope: it holds them.
        const bool parkedRotor = d.config->rotor && input.positionY <= 0.0F;
        b.objects->status.handbrakeButtonPressed = Handbrake(d.keys.handbrake || parkedRotor, input.positionY, speedKmh);
        // Like the headlights, the tail lamps need a live core.
        ShowBrakeLamps(d, ref, BrakeLampsLit(d.keys.handbrake || d.burnout.held, input.positionY, alongKmh) && d.powered);
        const bool controlledBrake = road && !handling.skidding && !d.drift.direction;
        if (d.burnout.held) b.objects->status.handbrakeButtonPressed = d.burnout.Locked();
        else if (controlledBrake && d.keys.handbrake && std::abs(alongKmh) > 3.0F) {
            b.objects->status.handbrakeButtonPressed = false;
            b.objects->status.positionY = std::copysign(0.8F, alongKmh);
        }
        for (std::size_t i = 0; i < d.config->wheels.size() && i < havok::kMaxWheels; ++i) {
            const auto& w = d.config->wheels[i];
            auto& o = *b.objects;
            o.torqueRatios[i] = DriveShare(*d.config, i, speedKmh, layout);
            if (!road) continue;
            const bool spin = w.axle == d.burnout.axle && w.driven;
            o.braking[i].isConnectedToHandbrake = d.burnout.Locked() ? !spin : w.handbrake;
            o.braking[i].minPedalInputToBlock = controlledBrake ? 1.1F : w.minPedalInputToBlock;
            float grip = spin ? 1.0F - (d.burnout.rolling ? 0.62F : 0.92F) * d.burnout.revs : 1.0F;
            if (w.axle == 1) grip *= 1.0F - d.drift.amount * (0.32F + 0.36F * gas);
            o.wheelParams[i].friction = w.friction * grip;
            o.wheelParams[i].viscosityFriction = w.viscosityFriction * grip;
            o.wheelParams[i].maxFriction = w.maxFriction * grip;
            if (d.burnout.Locked() && !spin) o.torqueRatios[i] = 0;
        }
        if (const auto& amphibious = d.config->amphibious) {
            const auto depth = d.waterZ ? std::optional(*d.waterZ - origin.z + HeightAboveGround(ref, origin)) : std::nullopt;
            if (const bool swims = boat::Swims(d.swimming, depth, amphibious->draft); swims != std::exchange(d.swimming, swims))
                spdlog::info("vehicles: {} {}", d.config->editorId, swims ? "floats" : "drives ashore");
            if (!d.swimming) d.propellerThrottle = Approach(d.propellerThrottle, 0.0F, delta / plane::kSpoolSeconds);
        }
        // Afloat the boat's rudder turns it (Float), not the tracks.
        if (!d.swimming) DriveTracks(d, b, chassis, input.positionY, alongKmh, speedKmh, topSpeedKmh);
        b.objects->wheelCollide.wheelCollisionFilterInfo = WheelFilter(body.m_collisionFilterInfo);
        b.objects->aerodynamics.extraGravityws = havok::V(ExtraGravity(d.config->physics.extraGravity, chassis, OnWheels(b)));
        if (!vats::LostTracks(b.objects->ref)) Boost(b, d, chassis, origin, delta);
        Hop(b, d, chassis, delta);
        RideHeight(b, d, delta);
        Shift(d, b, chassis, b.objects->status.positionY, speedKmh, delta, root);
        RollAssist(b, d, chassis, delta);
        if (!d.config->plane && !d.config->rotor && !d.config->boat && !d.config->hover && !d.swimming) {
            LogShake(b, d, chassis, speedKmh, delta);
            SteadyGroundRide(d, b, chassis, input.positionY, speedKmh, delta);
        }
        // A ground vehicle's flames, and its jet sound's throttle, follow the accelerator (positionY under 0).
        if (!d.config->plane && !d.config->rotor && !b.flames.empty()) {
            d.flameAsked = d.powered ? std::clamp(-input.positionY, 0.0F, 1.0F) : 0.0F;
            d.throttle = Approach(d.throttle, d.flameAsked, delta / plane::kFlameSeconds);
        }
        if (d.config->plane) Fly(d, b, ref, chassis, origin, input, delta);
        const auto route = d.config->rotor ? RouteCourse(d, b, ref, chassis, origin, delta) : std::nullopt;
        const bool flew = d.config->rotor && FlyRotor(d, b, ref, chassis, origin, input, delta, route ? &route->controls : nullptr, route ? route->speedLimit : rotor::kNoEdge);
        if (d.config->boat && !flew) Sail(d, b, ref, chassis, origin, input, delta, *d.config->boat);
        if (d.swimming) Sail(d, b, ref, chassis, origin, input, delta, *d.config->amphibious);
        Seal(Dived(d), ChaseDistance(d));
        // A flying car that has just landed is on its cushion from this frame.
        if (d.config->hover && !d.config->rotor) Hover(d, b, ref, chassis, origin, input);
        const std::size_t down = WheelsDown(b);
        const bool wheels = !b.wheels.empty() && down == b.wheels.size() && !d.config->hover && !d.config->boat;
        const bool flying = (d.config->plane || d.config->rotor) && down == 0;
        d.trail.Step({origin, Heading(chassis.c1), wheels}, d.config->hover && !d.config->rotor ? d.cushioned : d.config->boat ? d.wet : wheels || flying, chassis.c2.z);
        const auto& motion = *MotionOf(b.np, body);
        const Vec3 v{motion.linearVelocity.x, motion.linearVelocity.y, motion.linearVelocity.z};
        const auto& q = motion.orientation;
        const Vec3 spin = QuatRotate({q.x, q.y, q.z}, q.w, {motion.angularVelocity.x, motion.angularVelocity.y, motion.angularVelocity.z});
        RamActors(d, b, player, chassis, origin, v, delta);
        Impacts(d, ref, origin, v);
        UpdateAudio(d, ref, b, speedKmh, alongKmh, delta);
        WheelDust(d, ref, b, speedKmh, delta);
        ExhaustSmoke(d, ref);
        Skid(d, ref, b, speedKmh, delta);
        if (road && d.logTimer == 0 && !d.config->wheels.empty())
            spdlog::debug("vehicles: tyres {:.2f}/{:.2f}, spin {:.2f} rolling {} donut {}, drift {:.2f} slip {:.1f} steer {:.2f} yaw {:.2f}",
                b.objects->wheelParams[0].friction, b.objects->wheelParams[d.config->wheels.size() - 1].friction, d.burnout.revs,
                d.burnout.rolling, d.burnout.donut, d.drift.amount, slip / kDegToRad, steer, Dot(spin, chassis.c2));
        if (d.boosting != d.boostShown || d.verticalBoosting != d.verticalShown) {
            if ((d.boosting && !d.boostShown) || (d.verticalBoosting && !d.verticalShown)) Bark(d, "engage_boost");
            EndEffects(d.boostEffects);
            if (d.boosting) ThrusterEffects(d, ref, false, -1.0F);
            if (d.verticalBoosting) ThrusterEffects(d, ref, true, -1.0F);
            d.boostShown = d.boosting;
            d.verticalShown = d.verticalBoosting;
        }

        b.np->ActivateBody(BodyId(b.body));
        Tow(d, b, ref, chassis, origin);

        // The reference setters only record the position (saves, cell, AI); the 3D follows the body.
        ref.SetLocationOnReference(ToNi(origin));
        ref.SetAngleOnReference({0, 0, Heading(chassis.c1)});
        FollowCells(ref, d.grid, origin);
        UpdateWheels(b, chassis, *d.config, d.burnout, delta);
        TurnSwingGear(d, b);
        UpdateTracks(d, b, chassis, v, spin, delta);
        UpdateLift(d, b, delta);
        UpdateHook(d, b, ref, delta);
        UpdateVacuum(d, b, ref, chassis, origin, delta);
        UpdateGear(d, b, delta);
        UpdateSurfaces(d, b, delta);
        UpdateFlames(d, b, delta);
        UpdatePropeller(d, b, delta);
        UpdateRotors(d, b, chassis, v, delta);
    }
    if (d.config->airship) {
        FlyAirship(d, ref, *root, chassis, origin, speedKmh, delta);
        UpdateShipHook(d, ref, *root, delta);
    }
    if (FerryConfig(ref)) SailFerry(d, ref, *root, chassis, origin, speedKmh, delta);
    if (d.walking) speedKmh = d.walking->speedKmh;
    if (adaptiveHighSpeedLoading) CheckLoading(d, player, d.built ? horizontalKmh : speedKmh, delta);
    else if (!d.built) d.loading.BySpeed(d.config->airship ? speedKmh : 0.0F);
    DockHint(d, ref, delta);
    StepGunSeat(d, player, ref, RiderHeading(d, FromNi(root->world.rotate)), speedKmh, delta);
    StepRoute(d, player, ref, RiderHeading(d, FromNi(root->world.rotate)));
    StepDrunk(d, IsTaxi(ref), speedKmh, delta);
    // The mount, muzzle and camera are in the current scene pose, which can be between Havok steps.
    UpdateTurret(d, player, ref, FromNi(root->world.rotate), delta);
    UpdateSaws(d, player, ref, delta);
    MoveHeadlight(ref, *d.config, *d.assets, chassis, origin);
    // The seats are on the chassis as this frame draws it (Place).
    const Basis drawn = FromNi(root->world.rotate);
    RiderGun(d, player, ref, drawn, ToVec(root->world.translate), delta);
    // The engine warps a companion left behind to the player, here into the air.
    constexpr float kBoardSeconds = 0.25F;
    const bool aloft = (d.config->plane || d.config->rotor) && (d.built ? Airborne(d) : MooringOf(ref) != nullptr);
    // An airship's companions walk its decks: only its guns take them.
    if ((aloft || d.config->airship) && (d.boardIn -= delta) <= 0) {
        d.boardIn = kBoardSeconds;
        BoardGunners(d, player);
        if (aloft) BoardPassengers(d, player, true);
    }
    CarryPassengers(d, player, ref, drawn, ToVec(root->world.translate), delta);
    CarryGunners(d, player, ref, drawn, ToVec(root->world.translate), delta);
    d.survey = std::max(0.0F, d.survey - delta);

    IdleBark(d, speedKmh, delta);
    ShowHud(d, ref, speedKmh);
    d.unstuckCooldown = std::max(0.0F, d.unstuckCooldown - delta);

    const float heading = RiderHeading(d, drawn);
    // The Pip-Boy goes to first person for its arm animation, and closes only on that graph's pipboyClosed: taken back
    // to third person mid-way, the close never comes and the Pip-Boy stays open.
    const auto* camera = RE::PlayerCamera::GetSingleton();
    if (!d.config->firstPerson && FirstPerson() && !(camera && camera->pipboyMode)) {
        d.forcedThird = true;
        SetCamera(RE::CameraState::k3rdPerson);
    }
    ShowAskedView(d);
    // A driver whose seat is inside the hull is out of sight, so nothing of them shows through it.
    HideDriver(d, player, d.mine ? d.config->gunners[d.mine->index].hidden : d.config->hideDriver);
    HideArms(d, player, TurretView(d));
    // However the view got to third person (entering in it, the POV key), it starts as the chase view, with the
    // driver facing the seat's way again after looking around in first person.
    // The free camera is neither: the view it goes back to is as it was left.
    if (const bool third = FreeCameraUp() ? d.chase : !FirstPerson(); third != std::exchange(d.chase, third) && third) {
        const float faces = d.mine ? Facing(d.config->gunners[d.mine->index], ref) : 0.0F;
        d.headingOffset = d.mine ? faces : d.seatHeading;
        player.SetHeading(heading + d.headingOffset);
        ChaseCamera(d, player, heading + faces);
        d.chaseBlock = {};
        d.steadyEye.reset();
    }
    if (d.chase) EaseChase(d, delta);
    d.frameDelta = delta;

    // First person, keep any turn of the player relative to the rover (the mouse / stick look is LookOfSeat's, apart from
    // it). Third person keeps the seated heading (Seat turns the chase view with the chassis).
    if (FirstPerson() && d.lastChassisHeading) d.headingOffset = player.GetHeading() - *d.lastChassisHeading;
    d.lastChassisHeading = heading;
    // With the fixed camera the view faces the seat's way and looks level in the seat. Fire or aim held (left
    // or right click, RT or LT) frees the look (Input lets it through); let go, it swings back.
    if (FixedView(d) && !d.fireDown && !d.aiming) {
        const float back = 1.0F - std::exp(-kViewReturnRate * delta);
        d.headingOffset += std::remainder(d.seatHeading - d.headingOffset, 2.0F * kPi) * back;
        player.data.angle.x -= player.data.angle.x * back;
        if (auto* look = LookOfSeat()) {
            look->yaw -= look->yaw * back;
            look->pitch += (d.config->firstPersonPitch * kDegToRad - look->pitch) * back;
        }
    }
    // But for the free cam, the engine's level first-person view is tilted by FirstUpdate with the seat, a two-wheeler's
    // lean too.
    const Basis steady = Steadied(drawn, d.steady.up);
    const Basis seated = Compose(steady, Carriage(d));
    const Basis tilt = Compose(seated, Transposed(RotateZ(-heading)));
    // bHeadSway: the first-person head rides its springs in the cab's axes; the seat moves by its shift (Place, so the
    // arms are posed from there) and FirstUpdate turns the view by its nod and roll as well.
    if (headSwayOn && FirstPerson()) {
        const Vec3 felt = HeadFelt(RotateZ(-d.cabYaw).ApplyInverse(d.felt), d.built && d.built->lean);
        d.headSway = StepSway(d.headSway, felt, kHeadDegPerG, d.config->rider.looseness * looseness, delta);
        if (cameraMode == CameraMode::kFreeCam) {
            d.head = HeadOf(d.headSway, d.bodyLean);
            const Basis cab = Compose(steady, RotateZ(-d.cabYaw));
            d.headTurn = Compose(Compose(cab, HeadTurn(d.head)), Transposed(cab));
        } else {
            // The view leans fully with the bike already (tilt).
            d.head = HeadOf(d.headSway, 0.0F);
            const Basis cab = Compose(seated, RotateZ(-d.cabYaw));
            d.headTurn = Compose(Compose(Compose(cab, HeadTurn(d.head)), Transposed(cab)), tilt);
        }
    } else {
        d.headSway = {};
        d.head = {};
        d.headTurn = FirstPerson() && cameraMode != CameraMode::kFreeCam ? tilt : Basis{};
    }
    // Seat placed the player before the engine's update, except on the first frame. A cab that turns
    // (turret.carries_driver) takes its driver round its pivot, facing its way, so after this frame's turn of it the
    // driver goes again; in first person the look turns them and the cab follows it.
    // An airship, a ferry, or what one of them carries, moved on since Seat placed its pilot. The chair a crossing puts
    // its rider back in moved them to the driver's seat.
    if (!std::exchange(d.placed, false) || trip.resumed || d.mine || (d.turret && d.config->turret.carriesDriver) || d.config->airship || MooringOf(ref) || FerryConfig(ref) || CargoOf(ref)) Place(d, player, *root);
    const auto pilot = std::ranges::find(d.gunners, d.copilot, &Drive::Gunner::actor);
    if (pilot != d.gunners.end()) {
        if (auto actor = ActorOf(pilot->actor)) {
            PoseRider(d, *actor, Compose(drawn, Carriage(d)), delta, pilot->poseSlot);
            if (auto* body = actor->Get3D()) UpdateNode(body);
        }
    } else if (!SeatedPilot(d) && !IsTaxi(ref)) PoseRider(d, player, Compose(drawn, Carriage(d)), delta);
    if (d.mine) PoseAtGun(d, player, ref, drawn, ToVec(root->world.translate));
    if (d.idle) KeepIdle(player, d.idle, d.idleWait, delta);
    // The pose applies at the skeleton's next pass. Passed now, the skeleton the frame draws has this frame's pose on
    // this frame's seat whichever of the engine's own passes comes last: each starts from the same seat and pose.
    if (auto* body = player.Get3D(false)) {
        if (bodyAside && FirstPerson()) body->local.translate = player.data.location + *bodyAside;
        UpdateNode(body);
    }
    if (auto* arms = FirstPerson() ? player.Get3D(true) : nullptr) UpdateNode(arms);
    // The pistol is in the posed hand now, so its shot leaves this frame's muzzle.
    if (d.gunAim) ridegun::Trigger(player, d.fireDown, d.reloadPistol);
    d.reloadPistol = false;

    if (d.routeTo) {
        auto to = std::move(*d.routeTo);
        GetOut(d, player, ref, origin + chassis.Apply(d.config->airship->exit), true);
        return StartVoyage(ref, std::move(to));
    }
    if (!d.exitDown) return;
    d.exitHeld += delta;
    // An airship's pilot leaves the helm at any speed and height, onto its deck (`airship.exit`); it flies on (Adrift).
    if (d.config->airship) {
        if (d.exitHeld >= kExitHoldSeconds) GetOut(d, player, ref, origin + chassis.Apply(d.config->airship->exit), true);
        return;
    }
    // So does a ferry's.
    if (const auto* ferry = FerryConfig(ref)) {
        if (d.exitHeld >= kExitHoldSeconds) GetOut(d, player, ref, origin + chassis.Apply(ferry->exit), true);
        return;
    }
    if (const auto* m = MooringOf(ref)) {
        if (d.exitHeld >= kExitHoldSeconds && m->way == 0) GetOutDocked(d, player, ref, *m);
        return;
    }
    if (d.exitHeld >= kExitHoldSeconds && Airborne(d) && BailOut(d, player, ref, false)) return;
    // A hover or the top of a jump can have no forward speed.
    if ((d.config->rotor && Airborne(d)) || (d.walking && (d.walking->jet.airborne || d.walking->leap.airborne))) {
        if (d.exitHeld >= kExitHoldSeconds && !std::exchange(d.exitWarned, true)) Notify(i18n::Text("Land to exit the vehicle.").c_str());
        return;
    }
    if (Dived(d) || (d.config->boat && boat::ExitUnderwater(*d.config->boat, origin, chassis, d.waterZ))) {
        if (d.exitHeld >= kExitHoldSeconds && !std::exchange(d.exitWarned, true)) Notify(i18n::Text("Surface to exit the vehicle.").c_str());
        return;
    }
    const bool heldAndSlow = d.exitHeld >= kExitHoldSeconds && speedKmh <= kExitMaxSpeedKmh;
    const auto place = !heldAndSlow                                ? ExitPlace{}
        : d.config->boat && d.config->cabin && ShipHatch(ref) ? ExitPlace{ExitWay::kRing, origin + chassis.Apply(d.config->cabin->deck.at)}
        : d.config->boat && d.config->boat->dive ? ExitPlace{ExitWay::kRing, origin + chassis.Apply(d.config->boat->dive->exit)}
        : d.config->boat || d.swimming || Paddling(d) ? BoatExit(ref, chassis, origin, d)
                                                 : ExitSpot(ref, chassis, origin, d);
    switch (Exit(d.exitHeld, speedKmh, place.way != ExitWay::kNone)) {
    case ExitVerdict::kHold: break;
    case ExitVerdict::kTooFast:
        if (!std::exchange(d.exitWarned, true)) Notify(i18n::Text("Slow down to exit the vehicle.").c_str());
        break;
    case ExitVerdict::kBlocked:
        if (!std::exchange(d.exitWarned, true)) Notify(i18n::Text("The vehicle is obstructed. Cannot exit.").c_str());
        break;
    case ExitVerdict::kExit:
        // A vehicle with no interior has its driver inside the hull, where standing up ends on its roof: they get
        // out beside it. With no room beside the seat the driver is teleported out. Only a two-wheeler is stepped
        // off with the get-up (Animated); out of the rest the player is on the exit spot at once.
        if (place.way != ExitWay::kBeside) spdlog::info("vehicles: no room beside the seat, out by way {}", std::to_underlying(place.way));
        // One who has been at a gun may not be in the furniture's own sit, which the get-up starts from.
        const bool stepOff = Animated(*d.config) && !d.idle && !d.armoredDriver;
        if (stepOff && StartDismount(d, player, ref)) break;
        GetOut(d, player, ref, place.way == ExitWay::kBeside && d.config->firstPerson && stepOff ? std::nullopt : std::optional{place.spot}, !stepOff);
        break;
    }
}

// --- High-speed loading (VehicleRules.h FastLoading) ---
// DesiredDegradeLevel reads this on loader threads. The grid and restoration list stay on the main thread.
std::atomic<bool> fastLoading = false;
Scenery<RE::TESObjectCELL*> scenery;
using HighSpeedLoadingFn = void (*)(RE::PlayerCharacter*);
HighSpeedLoadingFn originalHighSpeedLoading = nullptr;

void CheckLoading(Drive& d, const RE::PlayerCharacter& player, float speedKmh, float delta)
{
    const auto* tes = RE::TES::GetSingleton();
    const auto* grid = tes && !tes->interiorCell ? tes->gridCells : nullptr;
    if (!grid || grid->dimension < 3 || !tes->worldSpace) {
        d.loading = {};
        return;
    }
    LoadingPressure pressure;
    if (speedKmh > 25) {
        const auto [x, y] = ExteriorCell(ToVec(player.data.location));
        pressure.behind = true;
        const int mid = static_cast<int>(grid->dimension / 2);
        for (int i = -1; i <= 1; ++i)
            for (int j = -1; j <= 1; ++j)
                if (const auto* cell = grid->GetCell(mid + i, mid + j); cell && cell->loadedData) {
                    if (x - i == tes->currentGridX && y - j == tes->currentGridY && cell->IsAttached()) pressure.behind = false;
                    pressure.queued += cell->loadedData->queuedRefCount;
                    pressure.critical += cell->loadedData->criticalQueuedRefCount;
                }
        pressure.restoring = !d.loading.active && !scenery.waiting.empty();
    }
    const bool wasFast = d.loading.active;
    d.loading.Step(speedKmh, pressure, delta);
    if (d.loading.active && !wasFast)
        spdlog::info("vehicles: fast loading requested at {:.0f} km/h, {} queued, {} critical, grid behind {}",
            speedKmh, pressure.queued, pressure.critical, pressure.behind);
}

// The attached cells of the exterior grid and the worldspace's sky cell, the ones UpdateHighSpeedLoadingFlag walks.
std::vector<RE::TESObjectCELL*> AttachedCells()
{
    std::vector<RE::TESObjectCELL*> cells;
    auto* tes = RE::TES::GetSingleton();
    auto* grid = tes && !tes->interiorCell ? tes->gridCells : nullptr;
    if (!grid) return cells;
    cells.reserve(grid->dimension * grid->dimension + 1);
    for (std::uint32_t x = 0; x < grid->dimension; ++x)
        for (std::uint32_t y = 0; y < grid->dimension; ++y)
            if (auto* cell = grid->Get(x, y)->cell; cell && cell->IsAttached()) cells.push_back(cell);
    if (auto* sky = tes->worldSpace ? tes->worldSpace->GetSkyCell() : nullptr; sky && sky->IsAttached()) cells.push_back(sky);
    return cells;
}

void RestoreScenery(const RE::NiPoint3& at)
{
    static REL::Relocation<void (*)(RE::TESObjectCELL*, bool)> queueReferences{ids::CellQueueReferences};
    static REL::Relocation<void (*)(RE::TESObjectCELL*)> queueGrass{ids::CellQueueGrassData};
    scenery.Restore(gradualSceneryRestoration, [&](RE::TESObjectCELL* cell) {
        if (InSky(*cell)) return std::numeric_limits<float>::max();
        const float dx = (cell->GetDataX() + 0.5F) * kExteriorCellUnits - at.x;
        const float dy = (cell->GetDataY() + 0.5F) * kExteriorCellUnits - at.y;
        return dx * dx + dy * dy;
    }, [](const auto& next) {
        queueReferences(next.cell, false);
        if (next.grass) queueGrass(next.cell);
    });
    if (scenery.waiting.empty()) spdlog::debug("vehicles: finished restoring scenery");
}

// The exterior bound follows terrain height. Crossing a cell at altitude can put a flying chassis and its riders above its
// new ceiling, where the engine would move them to a navmesh and zero its velocity. An airship's hull it leaves up there,
// being keyframed, and takes everyone off its decks. Fusion asks this only for a body above the ceiling outdoors.
bool SpareAircraft(const RE::hknpBSWorld* world, std::uint32_t id)
{
    constexpr float kJump = 300.0F;
    const bool flying = drive && (drive->config->plane || drive->config->rotor);
    if (const auto* b = flying && drive->built ? &*drive->built : nullptr; b && b->np == world && b->body == id) {
        const auto* body = b->collision->GetBody();
        return body && body->m_id.m_value == id;
    }
    // The grid shifts after the riders are placed: one moved then is drawn on the ground until the next frame.
    const auto* ref = FindBodyIdRef(const_cast<RE::hknpBSWorld*>(world), id);
    if (!ref) return false;
    if (flying && (ref->IsPlayerRef() || std::ranges::contains(CompanionsAboard(*drive), ref, [](const auto& actor) { return actor.get(); }))) return true;
    return ref->As<RE::Actor>() &&
        std::ranges::any_of(OwnedAirships(), [&](const auto* ship) { return AboardShip(*ref, *ship, *ConfigOf(ship)->airship, kJump); });
}

// PowerArmor::IsExitLocationClear lets nobody out of power armor on a keyframed body, an elevator's floor, and an airship's
// decks are all one. The home ship stands still for it (WaitingShip) and carries the frame from then on (CarryDeckArmor).
using IsBodyKeyframedFn = bool (*)(RE::bhkNPCollisionObject*);
IsBodyKeyframedFn originalFloorKeyframed{};
REL::Trampoline armorExitTrampoline{"B21_Vehicles power armor exit"};

bool FloorKeyframed(RE::bhkNPCollisionObject* floor)
{
    const auto* ship = HomeShip();
    return originalFloorKeyframed(floor) && !(ship && floor == Chassis(ship->Get3D()));
}

bool InstallArmorExit()
{
    const auto site = REL::Relocation<std::uintptr_t>{ids::PowerArmorIsExitLocationClear}.address() + (REX::FModule::IsRuntimeOG() ? 0x1FF : 0x393);
    const auto target = REL::Relocation<std::uintptr_t>{ids::IsBodyKeyframed}.address();
    std::int32_t displacement{};
    std::memcpy(&displacement, reinterpret_cast<const void*>(site + 1), sizeof(displacement));
    if (*reinterpret_cast<const std::uint8_t*>(site) != 0xE8 || site + 5 + displacement != target) return false;
    armorExitTrampoline.create(16);
    originalFloorKeyframed = reinterpret_cast<IsBodyKeyframedFn>(armorExitTrampoline.write_call<5>(site, &FloorKeyframed));
    return true;
}

// PlayerCharacter::UpdateHighSpeedLoadingFlag, at the start of each player update: held set while a vehicle drives
// fast. The engine's own clears it, and finding it set with no flying mount would also release the weather override.
void UpdateHighSpeedLoading(RE::PlayerCharacter* player)
{
    const auto* cell = player->GetParentCell();
    const bool fast = drive && !drive->standing && drive->loading.active && cell && cell->IsExterior();
    const bool wasFast = fastLoading.exchange(fast);
    if (fast || wasFast || !scenery.waiting.empty()) scenery.Track(AttachedCells(), wasFast, fast);
    if (fast) {
        player->useHighSpeedLoading = true;
        return;
    }
    if (wasFast) {
        player->useHighSpeedLoading = false;
        spdlog::info("vehicles: fast loading ended, restoring {} cells", scenery.waiting.size());
    }
    originalHighSpeedLoading(player);
    if (player->useHighSpeedLoading) scenery.waiting.clear();
    else if (!scenery.waiting.empty()) RestoreScenery(player->data.location);
}

using DegradeLevelFn = std::uint32_t (*)(const RE::NiPoint3&, float);
DegradeLevelFn originalDegradeLevel = nullptr;

// GetDesiredDegradeLevel (VehicleRules.h DegradeLevel): by distance while a vehicle holds high-speed loading, the
// engine's own otherwise (a vertibird ride stays as it was).
std::uint32_t DesiredDegradeLevel(const RE::NiPoint3& centre, float radius)
{
    if (!fastLoading.load(std::memory_order_relaxed)) return originalDegradeLevel(centre, radius);
    static REL::Relocation<RE::NiPoint3*> from{ids::TextureDegradeFrom};
    static REL::Relocation<std::array<float, 2>*> distances{ids::TextureDegradeDistances};
    return DegradeLevel(ToVec(centre), radius, ToVec(*from.get()), *distances.get());
}

// --- Aiming at a vehicle the activate pick misses ---

// The parked vehicles near the player (main thread), gathered twice a second.
struct Parked {
    RE::ObjectRefHandle handle;
    bool aloft;
};
std::vector<Parked> parkedNear;
float parkedScan = 0;
// How far off a plane up in the air is got into, and how near its origin the player must be to count as inside a vehicle.
constexpr float kAloftReach = 6000.0F, kInsideReach = 150.0F;

void ScanParked(RE::PlayerCharacter& player, float delta)
{
    if ((parkedScan -= delta) > 0) return;
    parkedScan = 0.5F;
    parkedNear.clear();
    auto* tes = RE::TES::GetSingleton();
    if (drive || !tes) return;
    tes->ForEachReferenceInRange(player.data.location, kAloftReach, [&](RE::TESObjectREFR* ref) {
        const auto* config = ref && !ref->IsDisabled() && !ref->IsDeleted() && !Destroyed(*ref) && !NpcDriven(*ref) ? ConfigOf(ref) : nullptr;
        // A placement preview (FusionTools) has its Havok detached: no body.
        auto* collision = config ? Chassis(ref->Get3D()) : nullptr;
        if (!collision || !collision->GetBody()) return RE::BSContainer::ForEachResult::kContinue;
        const bool aloft = MooringOf(*ref) || ((config->plane || config->airship) && HeightAboveGround(*ref, ToVec(ref->data.location)) > plane::kAloft);
        if (aloft || ref->data.location.GetDistance(player.data.location) < 4.0F * kInsideReach) parkedNear.push_back({ref->GetHandle(), aloft});
        return RE::BSContainer::ForEachResult::kContinue;
    });
}

bool MenuHasInput();
#include "Rails.inl"

void Frame(RE::PlayerCharacter& player, float delta)
{
    if (trip.crossing) {
        if (trip.resumed) {
            // Seat has not measured the smoothed eye height on this side yet as it resumes.
            if (auto* root = trip.vehicle->Get3D(); root && !drive->steady.started) drive->steady.height = root->world.translate.z;
            Driving(player, *trip.vehicle, delta);
        }
        return;
    }
    if (drive && drive->config->rail) return RailFrame(*drive, player, delta);
    if (drive && drive->standing) return Standing(player, delta);
    const auto seated = SeatedVehicle(player);
    if (drive && (!seated || seated->GetHandle() != drive->handle)) End();
    if (!seated) return;
    if (!drive && RE::PowerArmor::PlayerInPowerArmor() && !ConfigOf(seated.get())->allowPowerArmor) {
        player.StopInteractingQuick(true, true, true);
        return;
    }
    if (!drive) Begin(player, *seated);
    if (drive) Driving(player, *seated, delta);
}

void ParkWaiting(float delta);
void StepFloodedKey(float delta);

// Nexus 1192549, the world reloading as a vehicle is left: whether the player jumped or only the loaded cells moved, and when.
void WatchExit(const RE::PlayerCharacter& player, float delta)
{
    constexpr float kWatchSeconds = 10.0F, kJump = 2048.0F;
    static float left = 0;
    static RE::NiPoint3 last;
    static std::array<int, 2> lastGrid{};
    const auto* tes = RE::TES::GetSingleton();
    if (!tes) return;
    const auto at = player.data.location;
    const std::array<int, 2> grid{tes->currentGridX, tes->currentGridY};
    if (drive && !drive->standing) {
        left = kWatchSeconds;
    } else if (left > 0.0F) {
        left -= delta;
        if (at.GetDistance(last) > kJump)
            spdlog::warn("vehicles: after a drive the player was moved from {:.0f} {:.0f} {:.0f} to {:.0f} {:.0f} {:.0f}", last.x, last.y, last.z, at.x, at.y, at.z);
        if (grid != lastGrid)
            spdlog::info("vehicles: after a drive the loaded cells moved from {} {} to {} {}, the player at {:.0f} {:.0f}", lastGrid[0], lastGrid[1], grid[0], grid[1], at.x, at.y);
    }
    last = at;
    lastGrid = grid;
}

// Who sits in which vehicle as of the last frame, for B21Vehicles_Api::riding (any thread).
std::unordered_map<std::uint32_t, B21Vehicles_Riding> riders;

void PublishRiders(RE::PlayerCharacter& player)
{
    std::unordered_map<std::uint32_t, B21Vehicles_Riding> now;
    std::vector<std::uint32_t> hostile;
    const auto add = [&](const RE::ObjectRefHandle& actor, const RE::ObjectRefHandle& vehicle, B21Vehicles_Seat seat) {
        const auto a = actor.get();
        const auto v = vehicle.get();
        if (a && v) now[a->GetFormID()] = {v->GetFormID(), seat};
    };
    const auto aboard = [&](const Drive& d) {
        for (const auto& rider : d.passengers) add(rider.actor, d.handle, B21Vehicles_Passenger);
        for (const auto& gunner : d.gunners)
            add(gunner.actor, d.handle, gunner.actor == d.copilot ? B21Vehicles_Driver :
                d.mine && d.mine->index == gunner.index ? B21Vehicles_Passenger : B21Vehicles_Gunner);
    };
    if (drive) {
        if (!drive->standing) add(player.GetHandle(), drive->handle, drive->mine ? B21Vehicles_Gunner : B21Vehicles_Driver);
        aboard(*drive);
    }
    for (const auto& n : npcDrives) {
        add(n.rider, n.d.handle, B21Vehicles_Driver);
        aboard(n.d);
        if (n.follows) continue;
        const auto rider = ActorOf(n.rider);
        const auto vehicle = n.d.handle.get();
        if (vehicle && rider && rider->GetHostileToActor(&player)) hostile.push_back(vehicle->GetFormID());
    }
    std::vector<std::uint32_t> crew;
    for (const auto& n : npcDrives) {
        const auto vehicle = n.d.handle.get();
        if (!vehicle || Destroyed(*vehicle) || n.d.config->armor < 1.0F) continue;
        for (const auto& [id, seat] : now)
            if (seat.vehicle == vehicle->GetFormID()) crew.push_back(id);
    }
    const auto self = drive ? drive->handle.get() : nullptr;
    const auto seat = now.find(player.GetFormID());
    std::lock_guard lock(ridersMutex);
    playerHull = self ? self->GetFormID() : seat != now.end() ? seat->second.vehicle : 0;
    riders = std::move(now);
    hostileHulls = std::move(hostile);
    shieldedCrew = std::move(crew);
}

#include "DriverDown.inl"

#include "Follow.inl"

// Ahead of the engine's update, which moves the camera to the player and passes the skeleton (Seat).
void PreUpdate(RE::PlayerCharacter* player, float delta)
{
    if (!player || delta <= 0.0F || !player->GetParentCell()) return;
    if (drive || mounting) {
        const auto life = RE::ACTOR_LIFE_STATE(player->lifeState);
        if (life == RE::ACTOR_LIFE_STATE::kEssentialDown || life == RE::ACTOR_LIFE_STATE::kBleedout || player->IsDead(false))
            return PreparePlayerDown();
    }
    // A vehicle driven on over a border moves before the engine has its rider seated again.
    Seat(*player, trip.resumed ? trip.vehicle : SeatedVehicle(*player), delta);
    Mount(*player, delta);
}

// The game stops simulating a seated actor's cloth, which would freeze a rider's hair.
using SetClothLodFn = void (*)(RE::BSClothExtraData*, int);
SetClothLodFn originalSetClothLod = nullptr;
void SetClothLod(RE::BSClothExtraData* data, int simulated) { originalSetClothLod(data, simulated || cloth::Ridden(*data) ? 1 : 0); }

// The hair of everyone on an open vehicle streams back as it goes. Their clothes keep the game's wind alone.
void BlowRidersHair(RE::PlayerCharacter& player, float delta)
{
    const auto blow = [delta](RE::Actor& actor) {
        const auto* body = actor.Get3D(false);
        if (auto* face = body ? actor.GetFaceNodeSkinned() : nullptr) cloth::BlowHair(*face, cloth::Place(*body), actor.GetFormID(), delta);
    };
    const auto companions = [&](const Drive& d) {
        for (const auto& actor : CompanionsAboard(d)) blow(*actor);
    };
    if (drive && !drive->standing && !drive->config->enclosed) {
        blow(player);
        companions(*drive);
    }
    for (const auto& n : npcDrives) {
        if (n.d.config->enclosed) continue;
        if (const auto rider = ActorOf(n.rider)) blow(*rider);
        companions(n.d);
    }
}

void StepWaitingDoor(RE::PlayerCharacter& player);

void Update(RE::PlayerCharacter* player, float delta)
{
    playSeconds.store(playSeconds.load(std::memory_order_relaxed) + std::max(delta, 0.0F), std::memory_order_relaxed);
    // A cell-less player (moved off the edge of the world) has nothing our picks, casts and moves can trust.
    if (!player || delta <= 0.0F || !player->GetParentCell()) return;
    static PlacedSink sink;
    static RE::PlayerCharacter* watched = nullptr;
    if (std::exchange(watched, player) != player) static_cast<RE::BSTEventSource<RE::PositionPlayerEvent>&>(*player).RegisterSink(&sink);
    // Let all arrival listeners, including Fusion Map's payment check, see the engine's landing point first.
    if (trip.crossing && !trip.world && (player->IsDead(false) || (trip.waited += delta) > kGroundWaitSeconds)) ClearTrip();
    if (trip.world && ResumeDrive(*player, delta)) ClearTrip();
    // In a docked vehicle, or one aboard a ferry, the ship moves first, then the driver with it; at the helm the driver moves the ship.
    const auto vehicle = drive && !drive->standing ? drive->handle.get() : nullptr;
    const bool docked = vehicle && (MooringOf(*vehicle) || CargoOf(*vehicle));
    if (!docked) Frame(*player, delta);
    SteerMissiles(delta);
    // Climbing into power armor takes a few seconds; a state that never ends must not keep the ship for good.
    constexpr float kLongestWait = 15.0F;
    static float waited = 0;
    const auto* waiting = WaitingShip(*player);
    if (waiting && waited == 0.0F) spdlog::info("vehicles: {:08X} waits while the player gets on or off furniture aboard", waiting->GetFormID());
    waited = waiting ? waited + delta : 0.0F;
    if (waiting && waited < kLongestWait) {
        PushHull(*waiting, {}, 0.0F);
    } else {
        Voyaging(*player, delta);
        ShowCountdown();
        Adrift(delta);
        Berth(delta);
    }
    Ferries(*player, delta);
    Moorings(delta);
    StepFlatbeds(delta);
    CarryLoads();
    StepGarageDoors(*player, delta);
    if (docked) Frame(*player, delta);
    // The first driven frame takes the held sounds over (UpdateAudio). After a trip that ended otherwise nothing does.
    if (drive && drive->loopsHeld && !trip.crossing) StopEffects(*drive);
    StepFloodedKey(delta);
    StepParachute(*player, delta);
    WatchExit(*player, delta);
    StepCoasting(delta);
    StepVehicleTrader(*player, delta);
    NpcDrives(*player, delta);
    Following(*player, delta);
    ScanParked(*player, delta);
    HomeAboard(*player, delta);
    StepWaitingDoor(*player);
    KeepShipsInSight();
    SeeAirships(*player, delta);
    marks::Tick(delta);
    fire::Frame(*player, delta);
    if (const auto seated = SeatedVehicle(*player))
        shelter::Frame(*player, seated.get(), ConfigOf(seated.get()), drive && !drive->standing && drive->handle.get().get() == seated.get() && EngineRuns(*drive));
    else shelter::Frame(*player, nullptr, nullptr, false);
    drink::Frame(*player, delta);
    vats::Frame(delta);
    armor::Frame(delta);
    healthbar::Frame();
    Shield(*player);
    // The rider's raised pistol (RiderGun) flashes the engine's way, at its own muzzle.
    playerDrives.store(drive && !drive->standing && !drive->gunAim, std::memory_order_relaxed);
    SeeThrough(*player);
    PublishHull(*player);
    PublishDrawn(*player);
    KeepLights();
    PublishRiders(*player);
    ScanTrailers(*player, delta);
    StepCreatures(*player, delta);
    StepFalls(delta);
    StepLifts(delta);
    ScanWrecks(*player, delta);
    ParkWaiting(delta);
    owned::Update(*player, SeatedVehicle(*player).get(), traderOnMap ? TraderPickup().get().get() : nullptr, delta);
    fuel::Prune();
    ammo::Prune();
    mods::Update(delta);
    BlowRidersHair(*player, delta);
    garage::Update();
    repair::UpdateBayModel();
}

// In the free camera the engine leaves PlayerCharacter::Update out, but the world and its NPCs go on: the drivers' vehicles
// rolled away from under them, the player's own did too (an aircraft fell), and an aircraft shot down hung in the air.
using FreeCameraUpdateFn = void (*)(RE::PlayerCharacter*, float, bool);
FreeCameraUpdateFn originalFreeCameraUpdate = nullptr;
void FreeCameraUpdate(RE::PlayerCharacter* player, float delta, bool frozen)
{
    const auto* main = RE::Main::GetSingleton();
    const bool runs = !frozen && delta > 0.0F && main && !main->inMenuMode && player->GetParentCell();
    const auto vehicle = runs && drive && !drive->standing && !trip.crossing ? drive->handle.get() : nullptr;
    // The ship that carries a docked vehicle stands still here.
    const bool drives = vehicle && !MooringOf(*vehicle) && !CargoOf(*vehicle);
    if (drives) Seat(*player, SeatedVehicle(*player), delta);
    originalFreeCameraUpdate(player, delta, frozen);
    if (!runs) return;
    if (drives) {
        Frame(*player, delta);
        PublishDrawn(*player);
    }
    NpcDrives(*player, delta);
    StepFalls(delta);
    mods::Update(delta);
    BlowRidersHair(*player, delta);
}

// The trigger on a gun with an empty magazine and none of its rounds left to load: it clicks dry.
void DryFire(const Drive& d)
{
    const auto& gun = d.mine ? d.assets->doorGuns[d.mine->index] : d.assets->guns[d.weaponIndex];
    auto* player = RE::PlayerCharacter::GetSingleton();
    const auto ref = d.handle.get();
    if (auto* rounds = RoundsOf(gun); rounds && player && ref && (d.mine || GunUp(d)))
        ammo::Trigger(*ref, *rounds, gun.config, d.mine ? d.mine->power : d.power[d.weaponIndex], player->data.location);
}

// A creature with a leap: the key others stomp with is its jump, and the fire key kicks.
bool Leaps(const Drive& d) { return IsCreature(*d.config) && mech::Has(*d.assets->rig, mech::Gait::kHop); }

void Press(Control control, bool down, bool pressed)
{
    auto& d = *drive;
    if (d.config->rail) {
        if (!RailButton(control)) return;
        if (control == Control::kVerticalBoost) {
            d.keys.handbrake = down;
            return;
        }
    }
    switch (control) {
    case Control::kForward: d.keys.forward = down; break;
    case Control::kBack: d.keys.back = down; break;
    case Control::kLeft: d.keys.left = down; break;
    case Control::kRight: d.keys.right = down; break;
    case Control::kBoost:
        d.boost = down && BoostsAhead(*d.config) && d.powered;
        d.boostHeld = down;
        break;
    case Control::kExit:
        d.exitDown = ExitDown(d.exitDown, down, pressed);
        if (!down) {
            d.exitHeld = 0;
            d.exitWarned = false;
        }
        break;
    case Control::kVerticalBoost:
        if (auto ref = d.handle.get(); ref && pressed) CastOff(d, *ref);
        if (pressed && std::exchange(d.landing, false)) Notify(i18n::Text("Landing called off").c_str());
        if (d.walking && Leaps(d)) d.walking->jumpAsked |= pressed;
        else if (d.walking && (BoostsUp(*d.config) ? d.walking->jet.Press(down) : pressed)) d.walking->stompAsked = true;
        d.climb = down;
        d.verticalBoost = down && BoostsUp(*d.config) && d.powered;
        d.keys.handbrake = down && HasHandbrakeKey(*d.config);
        break;
    case Control::kTogglePov:
        d.gunKey.Press(down && d.gamepad);
        if (pressed) d.pov.Press();
        else if (!down && d.pov.Release()) {
            if (FirstPerson() || d.config->firstPerson) {
                const bool third = FirstPerson();
                d.heldView.Ask(third);
                spdlog::info("vehicles: POV key: {} person", third ? "third" : "first");
                third ? SetCamera(RE::CameraState::k3rdPerson) : ShowFirstPerson(d);
            } else Notify(i18n::Text("This vehicle has no first-person view.").c_str());
        }
        break;
    case Control::kZoomIn:
    case Control::kZoomOut:
        if (pressed && SightUp(d)) StepSight(d, control == Control::kZoomIn);
        else if (pressed && !FirstPerson() && d.pov.Wheel()) ZoomChase(d, control == Control::kZoomIn);
        break;
    case Control::kSightIn:
    case Control::kSightOut:
        if (pressed) StepSight(d, control == Control::kSightIn);
        break;
    case Control::kShell: {
        if (!pressed || d.assets->guns.empty() || HookUp(d)) break;
        const auto& gun = d.assets->guns[d.weaponIndex];
        if (gun.config.lob || gun.config.warheads.size() < 2) break;
        d.warhead = (d.warhead + 1) % gun.config.warheads.size();
        Notify(GunLabel(gun, d.warhead).c_str());
        break;
    }
    case Control::kTurretLock:
        if (!pressed || !turretLockOn || d.mine || !LocksAim(*d.config)) break;
        d.turretLocked = !d.turretLocked;
        Notify((d.turretLocked ? i18n::Text("Turret locked") : i18n::Text("Turret unlocked")).c_str());
        break;
    case Control::kSurvey:
        if (pressed && d.config->survey) Survey(d, *RE::PlayerCharacter::GetSingleton());
        break;
    case Control::kFire: {
        const bool released = std::exchange(d.fireDown, down) && !down;
        if (d.walking && Leaps(d)) d.walking->stompAsked |= pressed;
        if (d.mine) {
            if (pressed) DryFire(d);
            break;
        }
        if (HookUp(d)) {
            if (pressed) d.hookAsked = true;
            break;
        }
        // A broadside fires on the press, but on the release in first person with the fixed camera, where fire held looks round.
        if (FirstPerson() && cameraMode == CameraMode::kFixedCam ? released : pressed) d.broadsideAsked = true;
        if (pressed && !d.assets->guns.empty()) DryFire(d);
        if (pressed && d.config->vacuum.reach > 0 && d.powered) {
            d.vacuuming = !d.vacuuming;
            d.vacuumFull = false;
            Notify((d.vacuuming ? i18n::Text("Vacuum on") : i18n::Text("Vacuum off")).c_str());
        }
        break;
    }
    case Control::kAimDownSights:
        if (d.config->mech) {
            if (d.walking && pressed) d.walking->hurlAsked = true;
            break;
        }
        SetAiming(d, down);
        if (pressed) Bark(d, "aim_mounted_weapon");
        break;
    case Control::kChangeWeapon: {
        const auto& guns = d.assets->guns;
        if (!pressed || guns.empty()) break;
        if (!d.hookSelected && guns[d.weaponIndex].config.lob && d.warhead + 1 < guns[d.weaponIndex].config.warheads.size()) {
            ++d.warhead;
            Notify(GunLabel(guns[d.weaponIndex], d.warhead).c_str());
            break;
        }
        // The hook comes after the last gun; from it the switch starts over.
        const auto next = NextGun(guns, d.hookSelected ? guns.size() - 1 : d.weaponIndex);
        const bool toHook = !d.config->hook.node.empty() && !d.hookSelected && (!next || *next <= d.weaponIndex);
        if (!toHook && !next) break;
        // The last weapon's burst loop is not this one's sound.
        StopFireLoop(d);
        d.hookSelected = toHook;
        if (toHook) {
            Notify((d.config->hook.beam ? i18n::Text("Beam") : i18n::Text("Hook")).c_str());
            break;
        }
        d.weaponIndex = *next;
        d.warhead = 0;
        d.sightZoom = 0;
        d.lockedHullAim.reset();
        const std::string name = GunLabel(guns[d.weaponIndex], d.warhead);
        Notify(name.empty() ? i18n::Text("Mounted weapon").c_str() : name.c_str());
        break;
    }
    case Control::kHeadlights:
        if (pressed && d.aiming && rideGunOn && !d.mine && RiderPistol(*d.config)) {
            d.reloadPistol = true;
        } else if (pressed) {
            // Without lamps (Liberty Prime unmodded) the key does nothing; a lit one whose lamps came off still goes dark.
            auto ref = d.handle.get();
            if (ref && d.config->railLights) {
                const auto id = ref->GetFormID();
                railLights.toggle(id);
                PlayOnce(d, RailLit(id) ? "headlight_on" : "headlight_off", ref->Get3D());
            } else if (ref && (HasHeadlights(*d.config) || Lit(*ref))) SetHeadlights(d, !Lit(*ref) && d.powered, ref->Get3D());
        }
        break;
    case Control::kHorn:
        // One honk a press: the horns are one-shots. Customize may have picked another. The AI hears it.
        if (auto ref = d.handle.get(); ref && pressed && d.walking && !d.config->mech->voice.empty()) {
            if (Speak(d)) HornAlert(*ref);
        } else if (ref && pressed) {
            if (d.walking) d.walking->rearAsked = true;
            auto* horn = garage::Horn(*ref);
            if (horn) StartSound(horn, ref->Get3D(), true);
            else PlayOnce(d, "horn", ref->Get3D());
            if (horn || SoundOf(d, "horn")) HornAlert(*ref);
        }
        break;
    case Control::kGunSeat:
        if (pressed) d.gunAsked = true;
        break;
    case Control::kEngine:
        if (!pressed) break;
        // Stopped by itself it sounds off, so the key starts it.
        if (d.powered && !EngineRuns(d)) {
            d.still = 0;
            break;
        }
        // Switched off in the air an aircraft would fall and an airship drift: it has to be down, or berthed, first.
        if (auto ref = d.handle.get(); !d.engineOff && ref &&
            (((d.config->plane || d.config->rotor) && Airborne(d)) || (d.config->airship && !(berthing && berthing->ship == ref->GetFormID())))) {
            Notify((d.config->airship ? i18n::Text("Berth the airship before you switch the engine off.") : i18n::Text("Land before you switch the engine off.")).c_str());
            break;
        }
        d.engineOff = !d.engineOff;
        break;
    case Control::kLift:
        if (auto ref = d.handle.get(); ref && pressed && HasRamps(*d.config)) ToggleRamps(*ref);
        if (LiftsByHand(*d.config)) d.lift.Press(down);
        break;
    case Control::kHop:
        d.hopHeld = down;
        if (pressed && !Wheelies(*d.config)) d.hopAsked = true;
        break;
    case Control::kUnstuck: d.unstuck.Press(down); break;
    case Control::kDescend: d.descend = down; break;
    case Control::kRudderLeft: d.rudderLeft = down; break;
    case Control::kRudderRight: d.rudderRight = down; break;
    case Control::kStop:
        if (pressed) {
            d.landing = false;
            d.stopping = true;
            Notify(i18n::Text("Emergency stop").c_str());
        }
        break;
    case Control::kThrottle:
    case Control::kBrake: break;  // analog: Consume reads them
    case Control::kRoute:
        if (auto ref = d.handle.get(); ref && pressed) {
            if (IsTaxi(*ref)) break;
            if (maplink::Installed()) PlanRoute(*ref);
            else Notify(i18n::Text("Planning a route needs Fusion Map.").c_str());
        }
        break;
    case Control::kLand:
        if (const auto ref = d.handle.get(); ref && IsTaxi(*ref)) break;
        if (auto ref = d.handle.get(); ref && pressed && d.config->dock && d.config->dock->davit && MooringOf(*ref)) {
            CastOff(d, *ref);
            break;
        }
        if (auto ref = d.handle.get(); ref && pressed && d.config->airship && !d.landing && StartBerth(*ref)) break;
        if (auto ref = d.handle.get(); ref && pressed && d.config->dock && d.built && !d.landing && !OnWheels(*d.built) && DockNear(d, *ref)) break;
        if (auto ref = d.handle.get(); ref && pressed && (ParkOnTrailer(d, *ref) || ParkNear(d, *ref))) break;
        if (auto ref = d.handle.get(); ref && pressed && d.built && d.powered && d.config->hover && d.config->hover->flight && !d.config->rotor) {
            SetFlightMode(d, *ref, true);
            break;
        }
        // A rocket ship comes down only onto water.
        if (pressed && Airborne(d) && !d.landing && !rotor::MayLand(RocketShip(*d.config), d.overWater)) {
            Notify(i18n::Text("Land on water.").c_str());
            break;
        }
        // In the air only: on its wheels it has landed. An airship lands from wherever it is.
        if (pressed && (d.config->airship || (d.config->rotor && Airborne(d)))) {
            d.landing = !d.landing;
            Notify(d.landing ? i18n::Text("Landing").c_str() : i18n::Text("Landing called off").c_str());
        }
        break;
    case Control::kNone: break;
    }
}

void Consume(const RE::InputEvent& event)
{
    if (const auto* stick = event.As<RE::ThumbstickEvent>()) {
        drive->gamepad = true;
        const std::uint32_t motion = Bindings(*drive).swapSticks ? RE::ThumbstickEvent::kRight : RE::ThumbstickEvent::kLeft;
        if (stick->QIDCode() == motion && !drive->mine) {
            drive->keys.stickX = stick->xValue;
            drive->keys.stickY = stick->yValue;
        }
        return;
    }
    const auto* button = event.As<RE::ButtonEvent>();
    if (!button) return;
    Device device;
    switch (event.device.get()) {
    case RE::INPUT_DEVICE::kKeyboard: device = Device::kKeyboard; break;
    case RE::INPUT_DEVICE::kMouse: device = Device::kMouse; break;
    case RE::INPUT_DEVICE::kGamepad: device = Device::kGamepad; break;
    default: return;
    }
    drive->gamepad = device == Device::kGamepad;
    const auto code = Bindings(*drive).Route(device, static_cast<std::uint32_t>(button->GetBSButtonCode()));
    const auto layout = Layout(*drive);
    const bool flown = drive->config->plane || drive->config->rotor || drive->config->airship;
    auto control = flown ? plane::MapPlaneButton(device, code, drive->config->plane)
                         : HopsOn(*drive->config, drive->gamepad, layout) ? hop::MapHopButton(device, code) : MapButton(device, code);
    if (drive->config->airship) control = airship::MapAirshipButton(device, code, control);
    if (drive->config->boat && drive->config->boat->dive) control = MapDiveButton(device, code, control);
    if (HandbrakeOnRB(*drive->config) || drive->config->rail) control = MapHandbrakeButton(device, code, control);
    Repedal(*drive);
    if (layout == PadLayout::kTriggers) control = MapTriggerButton(device, code, control, TriggerBinds(*drive->config));
    control = MapLiftButton(device, code, control, *drive->config);
    if ((drive->mine || drive->copilot) && !gunner::WorksAtGun(control)) return;
    if (control == Control::kThrottle) drive->keys.gas = button->QAnalogValue();
    if (control == Control::kBrake) drive->keys.brake = button->QAnalogValue();
    // A let go in a menu that opened over it is no tap.
    const bool tapped = device == Device::kGamepad && control == Control::kExit && !MenuHasInput() && ExitTapped(drive->exitDown, button->QPressed(), drive->exitHeld);
    Press(control, button->QPressed(), button->QJustPressed());
    if (tapped && drive && !drive->mine && !drive->copilot) Press(Control::kLand, true, true);
}

// While driving the player's own handlers see no events: the queue is consumed here and the original runs on an
// empty one (it still zeroes movement and look and runs PlayerCamera's input). Menus read MenuControls, not this.
bool LookEvent(const RE::InputEvent& event)
{
    if (event.As<RE::MouseMoveEvent>()) return true;
    const auto* stick = event.As<RE::ThumbstickEvent>();
    const std::uint32_t look = Bindings(*drive).swapSticks ? RE::ThumbstickEvent::kLeft : RE::ThumbstickEvent::kRight;
    return stick && stick->QIDCode() == look;
}

// `handle` sees only the events `keep` lets through: they are relinked into their own chain for the call and the
// queue's links restored after.
template <class Handle>
void Through(const RE::InputEvent* head, bool (*keep)(const RE::InputEvent&), Handle&& handle)
{
    std::vector<std::pair<RE::InputEvent*, RE::InputEvent*>> links;
    for (auto* event = const_cast<RE::InputEvent*>(head); event; event = event->next) {
        if (keep(*event)) links.emplace_back(event, event->next);
    }
    for (std::size_t i = 0; i < links.size(); ++i) links[i].first->next = i + 1 < links.size() ? links[i + 1].first : nullptr;
    handle(links.empty() ? nullptr : links.front().first);
    for (auto& [event, next] : links) event->next = next;
}

void InputThrough(RE::PlayerControls* controls, const RE::InputEvent* head, bool (*keep)(const RE::InputEvent&))
{
    Through(head, keep, [controls](const RE::InputEvent* kept) { originalInput(controls, kept); });
}

// FO4's own view switch and zoom: the camera states' TogglePOV, ZoomIn and ZoomOut (ThirdPersonState::HandleEvent).
bool CameraKey(const RE::InputEvent& event)
{
    const auto* button = event.As<RE::ButtonEvent>();
    if (!button) return false;
    const std::string_view name{button->QUserEvent().c_str()};
    return name == "TogglePOV" || name == "ZoomIn" || name == "ZoomOut";
}

// PlayerCamera takes its input from the event queue itself (PlayerControls::PerformInputProcessing calls
// BSInputEventQueue::StartInputProcessing for it), not from the chain the player's handlers get. While driving, the
// POV key and the wheel are the drive's (Press), so the camera's own view switch and zoom are taken out here: with
// both, a tap goes to first person and straight back, and the wheel's zoom is clamped to FO4's on-foot range.
void CameraInput(RE::BSInputEventReceiver* camera, const RE::InputEvent* head)
{
    if (!drive || drive->standing) return originalCameraInput(camera, head);
    Through(head, [](const RE::InputEvent& event) { return !CameraKey(event); },
        [camera](const RE::InputEvent* kept) { originalCameraInput(camera, kept); });
}

// The third-person camera's pivot as ThirdPersonState::UpdateTranslation takes it: the target's 3D raised by
// Actor::GetEyeLevel, which for the player is PlayerCamera::Get3rdPersonCameraEyeHeight, the third-person camera node's
// local height times the scale.
std::optional<Vec3> ChaseEye(RE::PlayerCharacter& player, const RE::ThirdPersonState& third)
{
    auto* body = player.Get3D(false);
    if (!body || !third.thirdPersonCameraObj) return std::nullopt;
    return ToVec(body->world.translate) + kUp * (third.thirdPersonCameraObj->local.translate.z * body->world.scale);
}

// Whether a base object is a tree or bush (IsTreeModel of its STAT's model), asked once per base.
bool TreeBase(RE::TESBoundObject& base)
{
    static std::unordered_map<const RE::TESBoundObject*, bool> known;
    const auto [place, fresh] = known.try_emplace(&base, false);
    if (fresh)
        if (const auto* stat = base.As<RE::TESObjectSTAT>(); stat && stat->GetModel()) place->second = IsTreeModel(stat->GetModel());
    return place->second;
}

// Every tree and bush the chase camera's line of `reach` from `eye` may meet, from the loaded cells' references:
// precombined ones are there too, only their 3D is not. Gathered again when the eye has gone far enough that the line
// could leave what was gathered.
void RefreshTrees(Drive& d, Vec3 eye, float reach)
{
    constexpr float kSlack = 800.0F;
    auto* tes = RE::TES::GetSingleton();
    if (!tes || (d.treesRadius >= 0 && (eye - d.treesFrom).Length() + reach <= d.treesRadius)) return;
    d.trees.clear();
    d.treesFrom = eye;
    d.treesRadius = reach + kSlack;
    tes->ForEachReferenceInRange(ToNi(eye), d.treesRadius, [&](RE::TESObjectREFR* ref) {
        auto* base = ref && !ref->IsDisabled() && !ref->IsDeleted() ? ref->GetObjectReference() : nullptr;
        if (base && TreeBase(*base)) d.trees.push_back({ToVec(ref->data.location), ref->data.angle.z, ref->refScale ? ref->refScale / 100.0F : 1.0F, BoundsOf(*base)});
        return RE::BSContainer::ForEachResult::kContinue;
    });
    spdlog::debug("vehicles: chase camera lets {} trees and bushes through within {:.0f}", d.trees.size(), d.treesRadius);
}

// Each third-person frame while driving, after the engine has turned the look (ThirdPersonState::Update calls
// HandleLookInput before UpdateRotation and UpdateTranslation), the camera is put where ChaseCameraAt has it for the look
// pitch, never below the driver's eye and all the way out. UpdateTranslation adds the shoulder offset along the camera's
// axes, so that is where it is written, target and current both, leaving UpdateOffsets nothing to ease; what comes
// of it is StateUpdate's to pull in. The player's fOverShoulder offsets are replaced meanwhile (the vehicle is centred)
// and come back on exit, as does kCameraNodeAnimations, off so the view looks along the look pitch from wherever the
// camera is put (the crosshair in the middle and the guns on it at any pitch they reach, like Starfield's vehicle
// camera).
void PlaceChase(Drive& d, RE::ThirdPersonState& third)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    const auto* nearest = RE::GetINISetting("fVanityModeMinDist:Camera");
    const auto* farthest = RE::GetINISetting("fVanityModeMaxDist:Camera");
    const auto eye = player ? ChaseEye(*player, third) : std::nullopt;
    if (!nearest || !farthest || !eye) return;
    if (!d.savedShoulder) d.savedShoulder = {third.targetShoulderOffset, third.currentShoulderOffset};
    if (auto* setting = RE::GetINISetting(kCameraNodeAnimations); setting && !d.savedNodeAnimations) {
        d.savedNodeAnimations = setting->GetBinary();
        setting->SetBinary(false);
    }
    const float distance = nearest->GetFloat() + (farthest->GetFloat() - nearest->GetFloat()) * third.currentZoomOffset;
    const float pitch = player->data.angle.x, yaw = (AbsoluteChase(d, third) ? 0.0F : player->GetHeading()) + third.freeRotation.x;
    const bool dives = d.dive && d.waterZ;
    const float eyeDepth = dives ? *d.waterZ - eye->z : 0.0F;
    auto at = ChaseCameraAt(pitch, distance, d.mine || !d.assets->guns.empty() ? distance * std::tan(kChaseRaise) * boat::RaiseLeft(eyeDepth) : 0.0F, 0.0F);
    if (dives) {
        const float share = boat::ChaseShareUnderWater(eyeDepth, at.up);
        at.along *= share;
        at.up *= share;
    }
    const Vec3 ahead{std::sin(yaw), std::cos(yaw), 0};
    // The camera's axes for FO4's look pitch (positive down): UpdateTranslation goes (x, y - zoom distance - pitch zoom, z)
    // along them from the eye.
    const Vec3 offset = ahead * at.along + kUp * at.up, right{std::cos(yaw), -std::sin(yaw), 0};
    const Vec3 forward = ahead * std::cos(pitch) - kUp * std::sin(pitch), up = ahead * std::sin(pitch) + kUp * std::cos(pitch);
    third.currentShoulderOffset = third.targetShoulderOffset =
        RE::NiPoint3{Dot(offset, right), Dot(offset, forward) + distance + third.pitchZoomOffset, Dot(offset, up)};
}

// Where the chase camera goes for `camera`, the point the engine put it at (all the way out, along its own axes of the
// frame) seen from the driver's `eye`: pulled in short of terrain and statics behind (picks round the line from the eye,
// as wide as the engine's own camera ball; props are left out, as FO4's camera layer leaves them, and so are trees and
// bushes, see InTree), eased back out after a hold (ChaseReach) and kept out of the vehicle's bounds.
Vec3 ChaseFinish(Drive& d, Vec3 eye, Vec3 camera)
{
    constexpr float kHullMargin = 30.0F;
    const auto ref = d.handle.get();
    auto* root = ref ? ref->Get3D() : nullptr;
    const auto* base = ref ? ref->GetObjectReference() : nullptr;
    if (!root || !base) return camera;
    if (const float reach = (camera - eye).Length(); reach > 0) {
        // The engine's ball (FO4's default 15), and the camera 5 short of that from what blocks it.
        const auto* caster = RE::GetINISetting("fCameraCasterSize:Camera");
        const float ball = caster ? caster->GetFloat() : 15.0F, pullIn = ball + 5.0F;
        auto* cell = ref->GetParentCell();
        // An airship's or a submarine's view is too far out to gather every tree round it.
        if (!d.config->airship && !(d.config->boat && d.config->boat->dive)) RefreshTrees(d, eye, reach);
        // A hit inside a tree is passed unless it is the ground's own (terrain and ground are picked apart: a canopy's
        // bounds reach down to the ground under it).
        const auto hit = LineBlock(eye, camera, ball, pullIn, [cell, &d](Vec3 a, Vec3 b) -> std::optional<CameraHit> {
            const auto first = gunfire::Pick(cell, a, b, false, false, false);
            if (!first) return std::nullopt;
            const bool inTree = InTrees(d.trees, a + (b - a) * *first);
            return CameraHit{*first, ThroughHit(inTree, inTree ? gunfire::PickGround(cell, a, b) : std::nullopt, *first, (b - a).Length())};
        });
        const auto blocked = hit ? std::optional{std::max(0.0F, *hit - pullIn)} : std::nullopt;
        camera = eye + (camera - eye) * (ChaseReach(d.chaseBlock, reach, blocked, d.frameDelta) / reach);
    }
    const Basis chassis = FromNi(root->world.rotate);
    const Vec3 origin = ToVec(root->world.translate);
    return origin + chassis.Apply(OutOfBox(BoundsOf(*base), chassis.ApplyInverse(eye - origin), chassis.ApplyInverse(camera - origin), kHullMargin));
}

// ThirdPersonState::Update (vfunc 0x0B on OG and AE). Its UpdateTranslation builds `translation` from the shoulder offset
// PlaceChase wrote and copies it to `preCollisionTranslation`; HandleCameraCollision (the engine's own ball cast from
// the player to the camera on L_CAMERA, which meets trees as it meets walls) then pulls `translation` in, and the end
// of Update writes it to the camera node. The view's turn comes from the pre-collision point, not from `translation`,
// so the camera goes to ChaseFinish of that point instead: the translation and the node, updated as the engine's own
// write did. Not PlaceChase's point, which is only the look at the frame's start and would lag the engine's turn and zoom.
// shortcut: whatever else L_CAMERA meets and the chase picks do not (their layers: static, terrain, ground) does not
// pull the view in; add its layer to the picks if the camera shows inside something.
using StateUpdateFn = void (*)(RE::ThirdPersonState*, RE::BSTSmartPointer<RE::TESCameraState>&);
StateUpdateFn originalStateUpdate{};

void StateUpdate(RE::ThirdPersonState* third, RE::BSTSmartPointer<RE::TESCameraState>& next)
{
    originalStateUpdate(third, next);
    if (!third || !drive || drive->standing || !drive->chase) return;
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* playerCamera = RE::PlayerCamera::GetSingleton();
    auto* node = playerCamera ? playerCamera->cameraRoot.get() : nullptr;
    auto eye = player ? ChaseEye(*player, *third) : std::nullopt;
    Vec3 point = ToVec(third->preCollisionTranslation);
    // UpdateTranslation stops before it sets the point when it has no camera target (it is then zero, far from the eye).
    if (!node || !eye || (point - *eye).Length() > 1.5F * kAirshipChaseMax) return;
    const auto seat = CrossingSeat();
    if (seat) {
        const Vec3 off = *seat - ToVec(player->Get3D(false)->world.translate);
        eye = *eye + off;
        point = point + off;
    }
    // The picks and the hull test still start from the real eye, so a held height never sees through the ground.
    if (trip.chaseOffset && !trip.resumed) point = seat.value_or(ToVec(player->data.location)) + *trip.chaseOffset;
    else if (steadyChaseOn) point.z += SteadyChaseEye(drive->steadyEye, eye->z, drive->frameDelta) - eye->z;
    else drive->steadyEye.reset();
    third->translation = ToNi(ChaseFinish(*drive, *eye, point));
    drive->chaseShot = {*eye, ToVec(third->translation)};
    node->local.translate = third->translation;
    RE::NiUpdateData update;
    node->Update(update);
}

// HandleCameraCollision's ball stops on whatever L_CAMERA meets (a fence, a tree trunk the chase picks pass through), and
// a stop near the head fades the player out while ChaseFinish keeps the view back where it was. The chase view never
// comes into the rider (OutOfBox), so while driving nobody is faded for it.
using CollideAndFadeOutFn = void (*)(RE::PlayerCamera*, RE::NiPoint3*, RE::Actor**, bool);
CollideAndFadeOutFn originalCollideAndFadeOut{};

void CollideAndFadeOut(RE::PlayerCamera* camera, RE::NiPoint3* at, RE::Actor** collided, bool fadeOutCloseActors)
{
    originalCollideAndFadeOut(camera, at, collided, fadeOutCloseActors && !(drive && !drive->standing));
}

// FirstPersonState::Update (vfunc 0x0B on OG and AE) ends by writing the camera node from the first-person skeleton's
// camera bone, turned with the look. This turns the node about the eye by the seat's tilt (the engine's view is level)
// and, with bHeadSway, the head's nod and roll. The arms take the node's turn too (DrawWorld::Move1stPersonToOrigin
// copies the world camera's rotation) but the camera bone's place, so the head's shift moves the seat instead (Place).
using FirstUpdateFn = void (*)(RE::TESCameraState*, RE::BSTSmartPointer<RE::TESCameraState>&);
FirstUpdateFn originalFirstUpdate{};

void FirstUpdate(RE::TESCameraState* first, RE::BSTSmartPointer<RE::TESCameraState>& next)
{
    originalFirstUpdate(first, next);
    auto* camera = RE::PlayerCamera::GetSingleton();
    auto* node = camera ? camera->cameraRoot.get() : nullptr;
    if (node && mounting && mounting->first && mounting->playing) {
        // The engine still gives the standing skeleton a standing eye until the seat takes over.
        const auto* player = RE::PlayerCharacter::GetSingleton();
        const float height = node->world.translate.z - player->data.location.z;
        const auto w = mount::WeightsAt(mounting->off, mounting->time);
        mounting->eyeShift = kUp * ((kSeatedEye - height) * w.path);
        node->local.translate += ToNi(mounting->eyeShift);
        UpdateNode(node);
        return;
    }
    if (!node || !drive || drive->standing) return;
    if (trip.crossing) {
        // The engine gives the rider a standing eye while it rebuilds the chair, above a car's roof.
        const Vec3 rider = ToVec(RE::PlayerCharacter::GetSingleton()->data.location), eye = ToVec(node->world.translate);
        node->local.translate += ToNi(EyeOverSeat(eye, rider, CrossingSeat().value_or(rider)) - eye);
        UpdateNode(node);
    }
    // FirstPersonState reapplies the game's default field of view after Place.
    if (DriverCamera(*drive).fov != 0) {
        UpdateFov(*drive);
        if (auto* main = RE::Main::GetSingleton()) main->SetCameraFOV(camera->worldFOV);
    }
    // Entering first person clears the seated look on its first update.
    if (drive->mine && std::exchange(drive->alignGunView, false)) {
        if (auto* look = LookOfSeat()) *look = {0, drive->config->gunners[drive->mine->index].firstPersonPitch * kDegToRad};
    }
    // An update that returned early left the node as this hook last turned it: turned again, the turns would add up.
    static Basis level, turned;
    const Basis view = FromNi(node->local.rotate);
    if (std::memcmp(&view, &turned, sizeof(Basis)) != 0) level = view;
    // The raised Pip-Boy faces the engine's own view, not one leaning with the vehicle.
    turned = PipboyUp() ? level : Compose(drive->headTurn, level);
    node->local.rotate = ToNi(turned);
    RE::NiUpdateData update;
    node->Update(update);
}

// FirstPersonState::GetRotation (vfunc 0x0C on OG and AE) adds the seated look to the view. Until the rider is in the
// restored chair after a border, the engine's update clears that look just before.
using FirstRotationFn = void (*)(const RE::TESCameraState*, RE::NiQuaternion&);
FirstRotationFn originalFirstRotation{};

void FirstRotation(const RE::TESCameraState* first, RE::NiQuaternion& rotation)
{
    if (auto* look = LookOfSeat(); look && drive && trip.crossing) {
        if (look->yaw == 0 && look->pitch == 0) *look = trip.look;
        else trip.look = *look;
    }
    originalFirstRotation(first, rotation);
}

// As the eye of a diving submarine's driver goes under, the chase view eases round behind it and near level, once, unless
// the player turns it meanwhile.
void GoBehind(Drive& d, RE::ThirdPersonState& third, const RE::NiPoint2& input)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    const auto eye = player && d.dive && d.waterZ ? ChaseEye(*player, third) : std::nullopt;
    const bool under = eye && eye->z < *d.waterZ;
    if (under != std::exchange(d.eyeUnder, under)) d.goBehind = under ? boat::kBehindSeconds : 0.0F;
    if (input.x != 0.0F || input.y != 0.0F) d.goBehind = 0.0F;
    if (d.goBehind <= 0.0F || !d.lastChassisHeading) return;
    d.goBehind -= d.frameDelta;
    const float off = std::remainder(ViewHeading() - *d.lastChassisHeading, 2.0F * kPi);
    third.freeRotation.x += ChaseEased(off, 0.0F, d.frameDelta, boat::kBehindSeconds) - off;
    player->data.angle.x = ChaseEased(player->data.angle.x, boat::kBehindPitch, d.frameDelta, boat::kBehindSeconds);
}

// ThirdPersonState::HandleLookInput (vfunc 0x15 on OG and AE).
void LookInput(RE::ThirdPersonState* third, const RE::NiPoint2& input)
{
    originalLookInput(third, input);
    if (!third || !drive || drive->standing || !drive->chase) return;
    GoBehind(*drive, *third, input);
    PlaceChase(*drive, *third);
}

// The engine's own gate (PlayerControls::ShouldProcessPlayerInput: UI menu mode, which the console and the Pip-Boy
// hold), text being typed, and the free camera, whose keys and photo mode's are the drive's too (W, Space, R, C).
bool MenuHasInput()
{
    const auto* ui = RE::UI::GetSingleton();
    const auto* map = RE::ControlMap::GetSingleton();
    return (ui && ui->menuMode) || (map && map->byTextEntryCount > 0) || FreeCameraUp();
}

// A key let go or a stick back at rest: still taken in a menu, or what was held when it opened would stay held.
bool LetGo(const RE::InputEvent& event)
{
    if (const auto* button = event.As<RE::ButtonEvent>()) return !button->QPressed();
    const auto* stick = event.As<RE::ThumbstickEvent>();
    return stick && stick->xValue == 0 && stick->yValue == 0;
}

// The unstuck key on foot, while a vehicle is flooded; the player's own handlers still get it.
void PressFloodedKey(const RE::InputEvent& event)
{
    const auto* button = floodedOut.vehicle ? event.As<RE::ButtonEvent>() : nullptr;
    if (!button || (MenuHasInput() && !LetGo(event))) return;
    const auto* ref = RE::TESForm::GetFormByID<RE::TESObjectREFR>(floodedOut.vehicle);
    const auto* config = ref ? ConfigOf(ref) : nullptr;
    if (!config) return;
    Device device;
    switch (event.device.get()) {
    case RE::INPUT_DEVICE::kKeyboard: device = Device::kKeyboard; break;
    case RE::INPUT_DEVICE::kMouse: device = Device::kMouse; break;
    case RE::INPUT_DEVICE::kGamepad: device = Device::kGamepad; break;
    default: return;
    }
    const auto code = controlProfiles[bindings::ModeOf(*config)].Route(device, static_cast<std::uint32_t>(button->GetBSButtonCode()));
    if (MapButton(device, code) == Control::kUnstuck) floodedOut.key.Press(button->QPressed());
}

// While driving the player's own handlers see only look events (mouse / right stick turn the camera the turret
// follows).
void Input(RE::PlayerControls* controls, const RE::InputEvent* head)
{
    if (!drive || drive->standing) {
        for (auto* event = head; event; event = event->next) {
            PressFloodedKey(*event);
            if (const auto* button = event->As<RE::ButtonEvent>(); button && (parachute || button->QJustPressed()) &&
                std::string_view{button->QUserEvent().c_str()} == "Jump" && !MenuHasInput()) ParachuteJump(*button);
            if (parachute && !LetGo(*event) && (event->As<RE::ButtonEvent>() || event->As<RE::ThumbstickEvent>()))
                parachute->gamepad = event->device.get() == RE::INPUT_DEVICE::kGamepad;
        }
        return originalInput(controls, head);
    }
    // The free camera moves by what the player's own movement and look handlers read.
    if (FreeCameraUp()) return InputThrough(controls, head, [](const RE::InputEvent& event) {
        if (drive && LetGo(event)) Consume(event);
        const auto* button = event.As<RE::ButtonEvent>();
        return !button || MovementKey(button->QUserEvent().c_str());
    });
    Through(head, [](const RE::InputEvent& event) {
        if (drive && (!MenuHasInput() || LetGo(event))) Consume(event);
        // With the fixed camera the first-person look is the seat's unless fire or aim is held (Driving).
        return drive && LookEvent(event) && (!FixedView(*drive) || drive->fireDown || drive->aiming);
    }, [controls](const RE::InputEvent* kept) {
        if (!drive || !Bindings(*drive).swapSticks) return originalInput(controls, kept);
        // The camera handler still expects a right-stick Look. Restore the shared queue for other listeners.
        std::vector<std::pair<RE::ThumbstickEvent*, RE::BSFixedString>> changed;
        for (auto* e = const_cast<RE::InputEvent*>(kept); e; e = e->next)
            if (auto* stick = e->As<RE::ThumbstickEvent>()) {
                changed.emplace_back(stick, stick->strUserEvent);
                stick->idCode = RE::ThumbstickEvent::kRight;
                stick->strUserEvent = RE::BSFixedString("Look");
            }
        originalInput(controls, kept);
        for (auto& [stick, name] : changed) {
            stick->idCode = RE::ThumbstickEvent::kLeft;
            stick->strUserEvent = name;
        }
    });
}

// --- Furniture ------------------------------------------------------------------------------------------

using ActivateFn = bool (*)(RE::TESFurniture*, RE::TESObjectREFR*, RE::TESObjectREFR*, RE::TESBoundObject*, std::int32_t);
using ActivateTextFn = bool (*)(RE::TESFurniture*, RE::TESObjectREFR*, RE::BSString&);
ActivateFn originalActivate{};
ActivateTextFn originalActivateText{};

// shortcut: diagnostics for phantom water at Sanctuary; remove once it is explained.
// The water hit at `at`: its body, layer, owner, the cell's water and the ground straight under it.
void LogWater(const std::string& what, RE::TESObjectCELL& cell, Vec3 at, float water, std::uint32_t body)
{
    auto* world = cell.GetbhkWorld();
    auto* np = world ? world->m_worldNP.get() : nullptr;
    std::uint32_t filter = 0xFFFF'FFFF;
    if (np && body < static_cast<std::uint32_t>(np->m_bodyManager.m_bodies.size())) filter = np->m_bodyManager.m_bodies[body].m_collisionFilterInfo;
    const auto* owner = np && body != 0xFFFF'FFFF ? FindBodyIdRef(np, body) : nullptr;
    const auto ground = gunfire::Pick(&cell, at + kUp * 1000.0F, at - kUp * 2000.0F, false);
    spdlog::info("vehicles: {}: at {:.1f} {:.1f} {:.1f}, water {:.1f} ({:+.1f}); body {} filter {:08X} layer {} ref {}; cell {:08X} '{}' hasWater {} "
                 "waterHeight {} exterior {}; ground {}",
        what, at.x, at.y, at.z, water, water - at.z, body, filter, filter & 0x7F,
        owner ? std::format("{:08X} isWater {}", owner->GetFormID(), owner->IsWater()) : "none", cell.GetFormID(), cell.GetFormEditorID(),
        cell.HasWater(), cell.waterHeight, cell.IsExterior(), ground ? std::format("{:.1f}", at.z + 1000.0F - 3000.0F * *ground) : "none");
}

// The surface's height where a vehicle `height` high with its origin at `at` floods: it offers only a reset there.
std::optional<float> FloodAt(RE::TESObjectCELL& cell, const Config& config, float height, Vec3 at, std::uint32_t* body = nullptr)
{
    if (config.boat) return std::nullopt;
    const auto water = WaterSurface(cell, at, height + 1000.0F, 50.0F, body);
    return Flooded(water, at.z, FloodDepth(config, height)) ? water : std::nullopt;
}

// A parked vehicle standing in water over its flood depth (FloodedOut put its riders out): the surface's height.
std::optional<float> FloodWater(RE::TESObjectREFR& ref, const Config& config, const RE::TESFurniture& furniture)
{
    auto* cell = ref.GetParentCell();
    if (!cell || !cell->GetbhkWorld()) return std::nullopt;
    const Vec3 origin = ToVec(ref.data.location);
    const float height = BoundsOf(furniture).max.z;
    std::uint32_t body = 0xFFFF'FFFF;
    const auto water = FloodAt(*cell, config, height, origin, &body);
    // shortcut: diagnostics for a false flood at Sanctuary, once a reference; remove once it is explained.
    static std::set<std::uint32_t> logged;
    if (water && logged.insert(ref.GetFormID()).second) {
        const auto* root = ref.Get3D();
        LogWater(std::format("flood check {} {:08X} (3D z {}, depth {:.1f})", config.editorId, ref.GetFormID(),
                     root ? std::format("{:.1f}", root->world.translate.z) : "none", FloodDepth(config, height)),
            *cell, origin, *water, body);
    }
    return water;
}

// A parked vehicle moved to `at` with its reference's `angles` (Papyrus MoveTo's way: the reference setters record the
// place, Update3DPosition moves the 3D there and warps its bodies), with its headlight if lit and its trailer straight
// behind. Its health, fuel and lights are kept on the reference and go with it.
void MoveParked(RE::TESObjectREFR& ref, const Config& config, Vec3 at, Vec3 angles)
{
    // Off the hook it was on, and off the ferry it stood on; it comes aboard again where it still stands on the deck.
    std::erase_if(lifted, [id = ref.GetFormID()](const Lifted& l) { return l.vehicle == id; });
    Unload(ref);
    if (auto* trailer = config.trailer ? TrailerOf(ref) : nullptr) Unload(*trailer);
    if (FerryConfig(ref)) HaltFerry(ref);
    if (HasTrailerRamp(config)) flatbeds[ref.GetFormID()].ramp.down = false;
    const float heading = angles.z;
    ref.SetLocationOnReference(ToNi(at));
    ref.SetAngleOnReference(ToNi(angles));
    ref.Update3DPosition(true);
    if (ref.GetParentCell()->IsExterior()) UpdateParentCell(&ref);
    {
        const std::scoped_lock guard(lightsLock);
        const auto found = lit.find(ref.GetFormID());
        if (auto* light = found != lit.end() && found->second ? RE::TESForm::GetFormByID<RE::TESObjectREFR>(found->second) : nullptr) {
            light->SetLocationOnReference(ToNi(at + RotateZ(-heading).Apply(LampsCentre(config.fx.lamps))));
            light->SetAngleOnReference({0, 0, heading - kPi / 2.0F});
            light->Update3DPosition(true);
            if (const auto* cell = light->GetParentCell(); cell && cell->IsExterior()) UpdateParentCell(light);
        }
    }
    if (auto* trailer = config.trailer ? TrailerOf(ref) : nullptr) {
        const auto parked = ParkedPose(at, heading, *config.trailer);
        trailer->SetLocationOnReference(ToNi(parked.origin));
        trailer->SetAngleOnReference(ToNi(RefAngles(parked.rotation)));
        trailer->Update3DPosition(true);
        if (trailer->GetParentCell() && trailer->GetParentCell()->IsExterior()) UpdateParentCell(trailer);
    }
}

// A flooded vehicle's reset: set down level on the nearest dry, level ground (ChooseDryLand), facing as it was.
void ResetFlooded(RE::TESObjectREFR& ref, const Config& config, const RE::TESFurniture& furniture, float water)
{
    const Vec3 origin = ToVec(ref.data.location);
    const float heading = ref.data.angle.z;
    const auto spot = DryLand(*ref.GetParentCell(), BoundsOf(furniture), origin, heading, water);
    if (!spot) spdlog::info("vehicles: {} {:08X} found no dry ground: origin {:.1f} {:.1f} {:.1f}, water {:.1f}", config.editorId, ref.GetFormID(), origin.x,
        origin.y, origin.z, water);
    if (!spot) return Notify(i18n::Format("No dry ground nearby to move {} to.", Called(ref, i18n::Text("the vehicle"))).c_str());
    MoveParked(ref, config, *spot + kUp * config.stance, {0, 0, heading});
    spdlog::info("vehicles: {} reset from {:.0f} {:.0f} {:.0f} to dry land at {:.0f} {:.0f} {:.0f}", config.editorId, origin.x, origin.y, origin.z,
        spot->x, spot->y, spot->z);
    Notify(i18n::Format("{} was moved to dry ground.", Called(ref, i18n::Text("The vehicle"))).c_str());
}

void StepFloodedKey(float delta)
{
    if (!floodedOut.vehicle || drive || !floodedOut.key.Step(delta, kUnstuckHoldSeconds)) return;
    auto* ref = RE::TESForm::GetFormByID<RE::TESObjectREFR>(floodedOut.vehicle);
    const auto* config = ref && ref->Get3D() && !ref->IsDisabled() && !ref->IsDeleted() && !Destroyed(*ref) ? ConfigOf(ref) : nullptr;
    if (!config) return;
    const auto& furniture = *ref->GetObjectReference()->As<RE::TESFurniture>();
    if (const auto water = FloodWater(*ref, *config, furniture)) ResetFlooded(*ref, *config, furniture, *water);
}

// A parked boat over water deep enough floats level at its draft (boat::FloatingZ): a spawn on a dock comes down onto
// the water, a load puts it back on it, and it is driven away from rest. False in the shallows or ashore (Settle grounds
// it there).
bool SettleBoat(RE::TESObjectREFR& ref, const Boat& b)
{
    auto* cell = ref.GetParentCell();
    const auto* base = ref.GetObjectReference();
    if (!cell || !cell->GetbhkWorld() || !base) return false;
    const Vec3 origin = ToVec(ref.data.location);
    // A sunk wreck repaired comes up from the bottom of the sea.
    constexpr float kSeaDepth = 20000.0F;
    const auto water = WaterSurface(*cell, origin, kSeaDepth, kUnstuckDepth);
    if (!water) return false;
    const float depth = std::max(kUnstuckDepth, b.draft + 1.0F);
    const auto hit = gunfire::Pick(cell, {origin.x, origin.y, *water}, {origin.x, origin.y, *water - depth}, false);
    // A ferry lies with its end on the beach.
    const auto z = b.ferry ? std::optional(*water - b.draft) : boat::FloatingZ(b, water, hit ? std::optional(*water - depth * *hit) : std::nullopt);
    if (!z) return false;
    if (std::abs(*z - origin.z) < 1.0F && ref.data.angle.x == 0.0F && ref.data.angle.y == 0.0F) return true;
    ref.SetLocationOnReference(ToNi(Vec3{origin.x, origin.y, *z}));
    ref.SetAngleOnReference({0, 0, ref.data.angle.z});
    ref.Update3DPosition(true);
    spdlog::info("vehicles: boat {:08X} floated at {:.0f} (was {:.0f}, surface {:.0f})", ref.GetFormID(), *z, origin.z, *water);
    return true;
}

bool GettingUp(const RE::TESObjectREFR& ref)
{
    const auto it = loafing.find(ref.GetFormID());
    return it != loafing.end() && it->second.loafer.down;
}

// The vehicles are chairs to the engine, whose prompt (TESFurniture::GetActivateText, no ATTX override) is "Sit".
bool ActivateText(RE::TESFurniture* furniture, RE::TESObjectREFR* item, RE::BSString& text)
{
    const auto found = item ? configs.find(furniture) : configs.end();
    if (found == configs.end()) return originalActivateText(furniture, item, text);
    if (IsTraderTruck(*item)) return TraderTruckText(*item, text);
    // A wreck is searched if it has a trunk, else inspected if its menu has something (Repair); else it offers nothing.
    const char* prompt = kDrivePrompt;
    if (Destroyed(*item)) {
        if (IsCreature(found->second)) prompt = "Heal with Stimpak";
        else if (ConfigOf(item)->trunk > 0.0F) prompt = kSearchPrompt;
        else if (garage::HasMenu(*item)) prompt = kInspectPrompt;
        else return false;
    } else if (IsCreature(found->second) && GettingUp(*item)) {
        return false;
    } else if (FloodWater(*item, found->second, *furniture)) {
        prompt = kResetPrompt;
    } else if (RE::PowerArmor::PlayerInPowerArmor() && !ConfigOf(item)->allowPowerArmor) {
        prompt = "Exit power armor to drive";
    }
    text.Set(std::format("{}\n{}", garage::DisplayName(*item), i18n::Text(prompt)).c_str(), 0);
    return true;
}

bool SeatDriver(RE::PlayerCharacter& player, RE::TESObjectREFR& vehicle)
{
    if (!RE::PowerArmor::PlayerInPowerArmor()) return player.PutActorInChairBedQuick(&vehicle, 0);
    // PowerArmorRace has no chair interaction graph. Place and HoldRider can carry the frame directly.
    const auto* config = ConfigOf(&vehicle);
    if (!config || drive || mounting || !vehicle.Get3D() || player.IsDead(false)) return false;
    if (!config->allowPowerArmor) {
        spdlog::info("vehicles: power armor blocked boarding {} {:08X}", config->editorId, vehicle.GetFormID());
        Notify(i18n::Text("Exit your power armor before driving this vehicle.").c_str());
        return false;
    }
    if (player.GetWeaponMagicDrawn()) player.DrawWeaponMagicHands(false);
    Begin(player, vehicle, true);
    return drive.has_value();
}

// The engine's walk to the seat can stop against the hull. Only unarmored riders have a bike mount clip.
bool Activate(RE::TESFurniture* furniture, RE::TESObjectREFR* item, RE::TESObjectREFR* actor, RE::TESBoundObject* toGet, std::int32_t count)
{
    const auto found = configs.find(furniture);
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (item && trains.contains(item->GetFormID())) {
        if (actor == player && railHandlers.enter) railHandlers.enter(item->GetFormID());
        return true;
    }
    if (item && IsTraderTruck(*item)) return actor == player && TradeAtTruck();
    if (found != configs.end() && item && NpcDriven(*item)) {
        if (const auto mate = actor == player ? OrderedDriver(*item) : RE::NiPointer<RE::Actor>{})
            Notify(i18n::Format("{} is at the wheel. Tell them to get out first.", NameOf(*mate)).c_str());
        return false;
    }
    if (found != configs.end() && item && Destroyed(*item)) {
        if (actor != player) return false;
        if (IsCreature(found->second)) repair::HealMount(*item);
        else if (ConfigOf(item)->trunk > 0.0F) garage::OpenTrunk(*item);
        else if (garage::HasMenu(*item)) garage::ShowMenu(*item);
        else return false;
        return true;
    }
    if (found != configs.end() && item && IsCreature(found->second) && GettingUp(*item)) return false;
    // A flooded vehicle is not driven, only reset (by the player, out of any other vehicle).
    if (const auto water = found != configs.end() && item ? FloodWater(*item, found->second, *furniture) : std::nullopt) {
        if (actor == player && !drive) ResetFlooded(*item, *ConfigOf(item), *furniture, *water);
        return true;
    }
    const bool animate = found != configs.end() && Animated(found->second);
    if (found != configs.end() && item && actor == player && !drive && !mounting && player->DoGetSitSleepState() == RE::SIT_SLEEP_STATE::kNormal) {
        if (RE::PowerArmor::PlayerInPowerArmor()) return SeatDriver(*player, *item);
        if (animate ? StartMount(*player, *item, found->second) : player->PutActorInChairBedQuick(item, 0)) return true;
    }
    const bool taken = originalActivate(furniture, item, actor, toGet, count);
    if (found != configs.end() && item && actor == player)
        spdlog::info("vehicles: {} {:08X} got in the engine's way: {} (sit state {}, driving {}, {}, reference turned {:.0f} {:.0f} deg)", found->second.editorId,
            item->GetFormID(), taken, std::to_underlying(player->DoGetSitSleepState()), drive.has_value(), animate ? "a two-wheeler" : "refused the quick way",
            item->data.angle.x / kDegToRad, item->data.angle.y / kDegToRad);
    return taken;
}

bool NpcsVehicle(RE::TESObjectREFR& ref)
{
    if (NpcDriven(ref) || (plaza && plaza->vehicle == ref.GetFormID())) return true;
    const std::scoped_lock guard(gangLock);
    return std::ranges::contains(gangMembers, ref.GetFormID(), &GangMember::bike);
}

using OpenContainerMenuFn = void (*)(RE::TESObjectREFR&, std::uint32_t, bool);
OpenContainerMenuFn originalOpenContainerMenu = nullptr;

// Every way into a trunk ends here: the quick container's R) Transfer (HUDQuickContainerDataModel::OnTransfer, which
// a furniture with a container offers whatever its owner), the vehicle menu's Trunk and a wreck's Search.
void OpenContainerMenu(RE::TESObjectREFR& ref, std::uint32_t mode, bool animate)
{
    if (trains.contains(ref.GetFormID())) {
        if (railHandlers.transfer) railHandlers.transfer(ref.GetFormID());
        return;
    }
    if (ConfigOf(&ref) && !garage::TrunkOpens(Destroyed(ref), owned::Owns(ref), NpcsVehicle(ref))) {
        Notify(i18n::Text("This vehicle isn't yours to search.").c_str());
        return;
    }
    originalOpenContainerMenu(ref, mode, animate);
}

void Ground(RE::TESObjectREFR& ref, const Config& config);

// The vehicle menu's Reset vehicle (ParkedResetOf): a parked vehicle the player is not in, moved upright off where it
// stands as the unstuck key moves a driven one (FindUnstuck's ring search, a boat FindOpenWater), a flooded one to dry
// land (ResetFlooded). Ground then rests it as a load does (a hover car at its height). The menu is only offered on
// foot, so nobody rides it; a parked vehicle is keyframed, so it is not moving.
ParkedReset ResetWay(RE::TESObjectREFR& ref)
{
    const auto* config = ConfigOf(&ref);
    auto* furniture = ref.GetObjectReference() ? ref.GetObjectReference()->As<RE::TESFurniture>() : nullptr;
    if (!config || !furniture || ref.IsDisabled() || ref.IsDeleted() || MooringOf(ref)) return ParkedReset::kNone;
    return ParkedResetOf(*config, Destroyed(ref), FloodWater(ref, *config, *furniture).has_value());
}

void ResetParked(RE::TESObjectREFR& ref)
{
    const auto way = ResetWay(ref);
    if (way == ParkedReset::kNone) return;
    if (drive && drive->handle == ref.GetHandle()) return Notify(i18n::Text("Get out to reset the vehicle.").c_str());
    const auto& config = *ConfigOf(&ref);
    if (way == ParkedReset::kDryLand) {
        auto* furniture = ref.GetObjectReference()->As<RE::TESFurniture>();
        return ResetFlooded(ref, config, *furniture, *FloodWater(ref, config, *furniture));
    }
    const Vec3 origin = ToVec(ref.data.location);
    const float heading = ref.data.angle.z;
    const auto place = way == ParkedReset::kWater ? FindOpenWater(ref, *config.boat, origin, heading) : FindUnstuck(ref, origin, heading);
    if (!place && config.boat && config.boat->dive)
        return Notify(repair::ShallowNotice(garage::DisplayName(ref), std::nullopt, false, settings::ImperialUnits()).c_str());
    if (!place)
        return Notify(way == ParkedReset::kWater ? i18n::Text("No open water nearby to move the boat to.").c_str()
                                                 : i18n::Text("No clear ground nearby to set the vehicle on.").c_str());
    MoveParked(ref, config, place->origin, RefAngles(place->axes));
    if (way == ParkedReset::kGround) Ground(ref, config);
    spdlog::info("vehicles: {} reset from the menu from {:.0f} {:.0f} {:.0f} to {:.0f} {:.0f} {:.0f}", config.editorId, origin.x, origin.y, origin.z,
        place->origin.x, place->origin.y, place->origin.z);
    Notify(i18n::Format("{} was reset.", Called(ref, i18n::Text("The vehicle"))).c_str());
}

// The vehicle menu's Scrap vehicle: an owned vehicle the player is not in, not a wreck, an airship or
// a moored aircraft (Reset vehicle's exclusions, plus ownership), taken apart after a confirm for half its build's scrap
// (repair::ScrapRefundOf; its build items, caps and cores, are not given back).
bool MayScrap(RE::TESObjectREFR& ref)
{
    const auto* config = ConfigOf(&ref);
    return config && !config->airship && !ref.IsDisabled() && !ref.IsDeleted() && !Destroyed(ref) && !MooringOf(ref) && owned::Owns(ref) &&
           !(drive && drive->handle == ref.GetHandle());
}

// Every stack of `from`'s inventory into `to`'s, instance data and all; false when one stays behind.
bool MoveInventory(RE::TESObjectREFR& from, RE::TESObjectREFR& to)
{
    for (;;) {
        RE::TESBoundObject* object = nullptr;
        std::uint32_t count = 0;
        if (from.inventoryList) {
            RE::BSAutoReadLock read{from.inventoryList->rwLock};
            for (auto& item : from.inventoryList->data)
                if (item.stackData && item.stackData->count) {
                    object = item.object;
                    count = item.stackData->count;
                    break;
                }
        }
        if (!object) return true;
        RE::TESObjectREFR::RemoveItemData removal{object, static_cast<std::int32_t>(count)};
        removal.stackData.push_back(0);
        removal.otherContainer = &to;
        const auto before = from.GetInventoryObjectCount(object);
        from.RemoveItem(removal);
        if (from.GetInventoryObjectCount(object) >= before) {
            spdlog::error("vehicles: {:08X}'s trunk would not give up {:08X}; the rest stays in it", from.GetFormID(), object->GetFormID());
            return false;
        }
    }
}

// UIWorkshopModeItemScrapGeneric (Fallout4.esm): the workshop's own scrap sound.
constexpr std::uint32_t kScrapSound = 0x1926A1;

void ScrapVehicle(RE::ObjectRefHandle handle)
{
    auto ref = handle.get();
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!ref || !player || !MayScrap(*ref) || Laden(*ref)) return;
    const auto* config = ConfigOf(ref.get());
    const auto refund = repair::ScrapRefundOf(*ref->GetObjectReference()->As<RE::TESFurniture>());
    const auto name = garage::DisplayName(*ref);
    auto* trailer = config->trailer ? TrailerOf(*ref) : nullptr;
    if (!MoveInventory(*ref, *player) || (trailer && !MoveInventory(*trailer, *player)))
        return Notify(i18n::Format("{} still holds something that would not come out; it is not scrapped.", name).c_str());
    if (trailer) {
        Remove(trailer->GetHandle());
        trailers.erase(ref->GetFormID());
    }
    owned::Forget(*ref);
    const auto at = ref->data.location;
    spdlog::info("vehicles: {} {:08X} scrapped from the menu for {}", config->editorId, ref->GetFormID(), repair::BillText(refund));
    Remove(handle);
    repair::GiveToPlayer(refund);
    PlaySoundAt(fusionframework::forms::LookupForm<RE::BGSSoundDescriptorForm>(kScrapSound, "Fallout4.esm"), at);
    const auto got = repair::BillText(refund);
    Notify((got.empty() ? i18n::Format("{} scrapped.", name) : i18n::Format("{} scrapped: {}.", name, got)).c_str());
}

class ScrapAnswer final : public RE::IMessageBoxCallback {
public:
    explicit ScrapAnswer(RE::ObjectRefHandle vehicle) : vehicle_(vehicle) {}
    void operator()(std::uint8_t button) override
    {
        // Button 0 is No, the one the box starts on.
        if (button == 1) F4SE::GetTaskInterface()->AddTask([vehicle = vehicle_] { ScrapVehicle(vehicle); });
    }

private:
    RE::ObjectRefHandle vehicle_;
};

void AskScrap(RE::TESObjectREFR& ref)
{
    auto* manager = RE::MessageMenuManager::GetSingleton();
    if (!manager || !MayScrap(ref)) return;
    if (Laden(ref)) return Notify(i18n::Text(CarrierOf(ref) ? "Unload the trailer first." : dock::HasDavits(*ConfigOf(&ref)) ? "Launch the rowboat first." : "Drive the vehicles off the ferry first.").c_str());
    const auto refund = repair::BillText(repair::ScrapRefundOf(*ref.GetObjectReference()->As<RE::TESFurniture>()));
    // MessageMenuManager::Create keeps the pointers until the box closes; one box at a time.
    static std::string title, body, no, yes;
    title = i18n::Text("Scrap vehicle");
    body = i18n::Format("Scrap {}? It is gone for good.", garage::DisplayName(ref)) + "\n\n" +
           (refund.empty() ? i18n::Text("It gives back nothing.") : i18n::Format("It gives back {}.", refund)) + "\n" +
           i18n::Text("Anything in its trunk goes to you.");
    no = i18n::Text("No");
    yes = i18n::Text("Yes");
    manager->Create(title.c_str(), body.c_str(), new ScrapAnswer(ref.GetHandle()), RE::WARNING_TYPES::kInGameMessage, no.c_str(), yes.c_str(),
        nullptr, nullptr, true);
}

using ActivatorFn = bool (*)(RE::TESObjectACTI*, RE::TESObjectREFR*, RE::TESObjectREFR*, RE::TESBoundObject*, std::int32_t);
using ActivatorTextFn = bool (*)(RE::TESObjectACTI*, RE::TESObjectREFR*, RE::BSString&);
ActivatorFn originalActivator{};
ActivatorTextFn originalActivatorText{};

// The shipyard terminal and the wheel are activators: PlayerCharacter::ActivateReference blocks E on furniture with no marker.
bool ActivatorText(RE::TESObjectACTI* base, RE::TESObjectREFR* item, RE::BSString& text)
{
    if (item && base == InteriorForm<RE::TESObjectACTI>(kWheel)) {
        auto* ship = HomeShip();
        if (ship) text.Set(std::format("{}\n{}", garage::DisplayName(*ship), i18n::Text("Take the helm")).c_str(), 0);
        return ship != nullptr;
    }
    if (const auto* open = item ? AimedPart(*item).door : nullptr) {
        text.Set(std::format("{}\n{}", i18n::Text("Door"), i18n::Text(*open ? "Close" : "Open")).c_str(), 0);
        return true;
    }
    const bool atTower = item && IsMooringTerminal(*item);
    if (item && !atTower && IsMooringTower(*item)) return false;
    if (item && (IsBay(*item) || atTower)) {
        const char* name = base ? base->GetFullName() : nullptr;
        text.Set(std::format("{}\n{}", i18n::Text(name ? name : ""), i18n::Text("Use")).c_str(), 0);
        return true;
    }
    if (!item || !IsShipyard(*item)) return originalActivatorText(base, item, text);
    text.Set(std::format("{}\n{}", i18n::Text("Vertibird Terminal"), i18n::Text("Use")).c_str(), 0);
    return true;
}

bool Activator(RE::TESObjectACTI* base, RE::TESObjectREFR* item, RE::TESObjectREFR* actor, RE::TESBoundObject* toGet, std::int32_t count)
{
    if (item && base == InteriorForm<RE::TESObjectACTI>(kWheel)) {
        if (actor == RE::PlayerCharacter::GetSingleton() && HomeShip()) wheel = Wheel::kAsked;
        return true;
    }
    if (!item || (!IsShipyard(*item) && !IsBay(*item) && !IsMooringTerminal(*item))) return originalActivator(base, item, actor, toGet, count);
    if (auto* open = AimedPart(*item).door) {
        if (actor == RE::PlayerCharacter::GetSingleton()) *open = !*open;
        return true;
    }
    if (actor == RE::PlayerCharacter::GetSingleton()) {
        spdlog::info("vehicles: the build terminal of {:08X} is used", item->GetFormID());
        repair::OpenBayTerminal(*item);
    }
    return true;
}

// --- Walk-in interiors (catalog `interior`) ---

// Parked: nobody drives it, no route, drift or berthing moves it.
bool MayGoInside(RE::TESObjectREFR& vehicle)
{
    const auto* config = ConfigOf(&vehicle);
    const auto id = vehicle.GetFormID();
    return config && (config->interior || ShipHatch(vehicle)) && !Destroyed(vehicle) && !(drive && drive->handle == vehicle.GetHandle()) && !(voyage && voyage->ship == id) &&
        !(drifter && drifter->ship == id) && !(berthing && berthing->ship == id);
}

void MoveInto(RE::TESObjectREFR& ref, RE::TESObjectCELL& cell, Vec3 at, const RE::NiPoint3& angle)
{
    MoveObjectTo(ref, cell.IsInterior() ? &cell : nullptr, cell.IsInterior() ? nullptr : cell.worldSpace, at, angle);
}

// Papyrus MoveTo's way (MoveObjectTo): the engine brings the followers, B21_Teams its members.
void GoInside(RE::TESObjectREFR& vehicle)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player || !MayGoInside(vehicle)) return;
    if (auto* hatch = ShipHatch(vehicle)) {
        hatch->ActivateRef(player, nullptr, 1, false, false, false);
        return;
    }
    const auto& entry = ConfigOf(&vehicle)->interior->entry;
    auto* to = fusionframework::forms::LookupForm<RE::TESObjectREFR>(entry.local, entry.plugin);
    auto* cell = to ? to->GetParentCell() : nullptr;
    if (!cell) {
        spdlog::warn("vehicles: {:08X}'s interior entry {}|{:06X} is not a loaded reference", vehicle.GetFormID(), entry.plugin, entry.local);
        return;
    }
    lastInside = vehicle.GetFormID();
    insideExit = 0;
    for (const auto& [exit, stop] : ConfigOf(&vehicle)->interior->stops)
        if (auto* door = fusionframework::forms::LookupForm<RE::TESObjectREFR>(exit.local, exit.plugin); door && !door->IsDisabled()) {
            insideExit = door->GetFormID();
            break;
        }
    spdlog::info("vehicles: the player goes inside {:08X} (stop exit {:08X})", lastInside, insideExit);
    MoveInto(*player, *cell, ToVec(to->data.location), to->data.angle);
}

bool StillThere(RE::TESObjectREFR& ref) { return !ref.IsDeleted() && !ref.IsDisabled() && !Destroyed(ref) && ref.GetParentCell(); }

// The vehicle exit `door` leads to: the one the player last went inside if it is of that base, else the nearest of
// that base whose 3D is loaded, else any standing one in memory.
RE::TESObjectREFR* VehicleOfExit(const RE::TESObjectREFR& door, const RE::PlayerCharacter& player)
{
    const auto found = interiorExits.find(door.GetFormID());
    if (found == interiorExits.end()) return nullptr;
    const auto* base = found->second;
    if (auto* last = RE::TESForm::GetFormByID<RE::TESObjectREFR>(lastInside); last && last->GetObjectReference() == base && StillThere(*last)) return last;
    const auto* here = player.GetParentCell();
    RE::TESObjectREFR* best = nullptr;
    float bestScore = std::numeric_limits<float>::infinity();
    const auto& [forms, lock] = RE::TESForm::GetAllForms();
    RE::BSAutoReadLock locked{lock.get()};
    for (const auto& [id, form] : *forms) {
        auto* ref = form ? form->As<RE::TESObjectREFR>() : nullptr;
        if (!ref || ref->GetObjectReference() != base || !StillThere(*ref)) continue;
        // shortcut: unloaded ones rank by nothing but being unloaded; several parked in memory, the first found wins.
        const bool near = ref->Get3D() && here && here->worldSpace && ref->GetParentCell()->worldSpace == here->worldSpace;
        const float score = near ? ref->data.location.GetDistance(player.data.location) : std::numeric_limits<float>::max();
        if (score < bestScore) best = ref, bestScore = score;
    }
    return best;
}

// The door's own teleport never runs: the player comes out at the vehicle's `door`, facing away from it. Left by a stop
// exit other than the one enabled at Go inside (a trip, `interior.stops`), the vehicle is moved to that stop first.
void ComeOut(RE::PlayerCharacter& player, RE::TESObjectREFR& vehicle, const RE::TESObjectREFR& exit)
{
    const auto& interior = *ConfigOf(&vehicle)->interior;
    Vec3 origin = ToVec(vehicle.data.location);
    float heading = vehicle.data.angle.z;
    RE::TESWorldSpace* world = nullptr;
    if (exit.GetFormID() != insideExit)
        for (const auto& [door, to] : interior.stops) {
            auto* stop = fusionframework::forms::LookupForm<RE::TESObjectREFR>(to.local, to.plugin);
            auto* stopWorld = stop && stop->GetParentCell() ? stop->GetParentCell()->worldSpace : nullptr;
            if (fusionframework::forms::LookupFormID(door.local, door.plugin) != exit.GetFormID() || !stopWorld) continue;
            origin = ToVec(stop->data.location) + RotateZ(-stop->data.angle.z).Apply(interior.stopAt);
            heading = stop->data.angle.z + interior.stopYawDeg * std::numbers::pi_v<float> / 180.0F;
            world = stopWorld;
            spdlog::info("vehicles: {:08X} travelled to {:08X}", vehicle.GetFormID(), stop->GetFormID());
            vehicle.SetAngleOnReference({0, 0, heading});
            MoveTo(vehicle, *world, origin, {0, 0, heading});
            break;
        }
    insideExit = exit.GetFormID();
    const Vec3 at = origin + RotateZ(-heading).Apply(interior.door);
    const float away = std::atan2(at.x - origin.x, at.y - origin.y);
    lastInside = vehicle.GetFormID();
    spdlog::info("vehicles: the player comes out of {:08X}", lastInside);
    if (world) MoveTo(player, *world, at, {0, 0, away});
    else MoveInto(player, *vehicle.GetParentCell(), at, {0, 0, away});
}

using DoorFn = bool (*)(RE::TESObjectDOOR*, RE::TESObjectREFR*, RE::TESObjectREFR*, RE::TESBoundObject*, std::int32_t);
DoorFn originalDoor{};

bool ExitDoor(RE::TESObjectDOOR* base, RE::TESObjectREFR* item, RE::TESObjectREFR* actor, RE::TESBoundObject* toGet, std::int32_t count)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (item && actor == player) {
        const auto ways = WaysOut();
        const auto way = std::ranges::find(ways, item, &WayOut::exit);
        const bool decks = std::ranges::any_of(std::array{kCommandExit, kForeExit, kCastleExit}, [&](std::uint32_t id) { return InteriorForm(id) == item; });
        if (way != ways.end() && AimExit(*way)) {
            const auto& at = way->door->data.location;
            spdlog::info("vehicles: the player goes out by {:08X}, its door at {:.0f} {:.0f} {:.0f}", item->GetFormID(), at.x, at.y, at.z);
        } else if (way != ways.end() || decks) {
            spdlog::warn("vehicles: the way out {:08X} stays shut: its door is on no ship", item->GetFormID());
            Notify(i18n::Text("The way out is shut: your airship cannot be found.").c_str());
            return true;
        }
    }
    // With its vehicle gone, the door's own teleport.
    if (auto* vehicle = item && actor == player && interiorExits.contains(item->GetFormID()) ? VehicleOfExit(*item, *player) : nullptr) {
        ComeOut(*player, *vehicle, *item);
        return true;
    }
    return originalDoor(base, item, actor, toGet, count);
}

using AutoDoorFn = void (*)(RE::NiAVObject*, std::uint32_t, bool);
AutoDoorFn originalAutoDoor{};
// The automatic load door the player sits at in a vehicle.
std::atomic<std::uint32_t> waitingDoor{0};

// An automatic door blanks the screen first and only then asks its Activate, which refuses whoever sits: the loading
// screen would never end. The engine holds back riders of a mount only.
void AutoDoor(RE::NiAVObject* model, std::uint32_t threshold, bool entered)
{
    constexpr std::uint32_t kTeleport = 1;
    if (threshold == kTeleport) {
        waitingDoor = 0;
        auto* player = RE::PlayerCharacter::GetSingleton();
        const auto* door = entered && player ? RE::TESObjectREFR::FindReferenceFor3D(model) : nullptr;
        if (door && ((drive && !drive->standing) || player->DoGetSitSleepState() != RE::SIT_SLEEP_STATE::kNormal)) {
            waitingDoor = door->GetFormID();
            spdlog::info("vehicles: the automatic door {:08X} waits until the player gets out", door->GetFormID());
            if (drive) Notify(i18n::Text("Get out of the vehicle to go in.").c_str());
            return;
        }
    }
    originalAutoDoor(model, threshold, entered);
}

// Crossing its distance is what works the door, and a player who gets out beside it already has.
void StepWaitingDoor(RE::PlayerCharacter& player)
{
    if (!waitingDoor || drive || player.DoGetSitSleepState() != RE::SIT_SLEEP_STATE::kNormal) return;
    const auto* door = RE::TESForm::GetFormByID<RE::TESObjectREFR>(waitingDoor.exchange(0));
    if (auto* model = door ? door->Get3D() : nullptr) originalAutoDoor(model, 1, true);
}

// On or right beside one of the player's vehicles with an interior. By their references alone: right after a loading screen
// the player's cell and the ship's model are not there yet, and the engine asks already.
bool AtOwnHome(const RE::PlayerCharacter& player)
{
    constexpr float kBeside = 200.0F;
    const auto* world = player.GetWorldSpace();
    const auto at = [&](std::uint32_t id) {
        const auto* vehicle = RE::TESForm::GetFormByID<RE::TESObjectREFR>(id);
        const auto* base = vehicle ? vehicle->GetObjectReference() : nullptr;
        if (!base || !world || vehicle->GetWorldSpace() != world) return false;
        const Box box = BoundsOf(*base);
        const Vec3 p = RotateZ(-vehicle->data.angle.z).ApplyInverse(ToVec(player.data.location) - ToVec(vehicle->data.location));
        return p.x >= box.min.x - kBeside && p.x <= box.max.x + kBeside && p.y >= box.min.y - kBeside && p.y <= box.max.y + kBeside;
    };
    return at(lastInside) || (homeDoorAt && at(homeDoorAt->ship)) ||
        std::ranges::any_of(shipHomes, [&](const ShipHome& ship) { return ship.at && at(ship.at->ship); });
}

using InBorderFn = bool (*)(const RE::PlayerCharacter*, bool*);
InBorderFn originalInBorder{};

// On foot outside the border the engine puts the player back at the last place inside it, and an interior always counts as
// inside. On their own ship they are where they may be.
bool InBorder(const RE::PlayerCharacter* player, bool* close)
{
    if (originalInBorder(player, close)) return true;
    if (drive || !AtOwnHome(*player)) return false;
    if (close) *close = false;
    return true;
}

using ReturnInsideFn = void (*)(RE::PlayerCharacter*, bool);
ReturnInsideFn originalReturnInside{};

// The engine also looks at the border by itself as the player arrives in a cell outdoors, and does not ask InBorder: who left
// a ship past the border by its door was sent back into its cabin, every time.
void ReturnInside(RE::PlayerCharacter* player, bool queue)
{
    if (drive || !AtOwnHome(*player)) originalReturnInside(player, queue);
}

constexpr std::uint32_t kInsideRecord = 'VINS';

void SaveInside(const F4SE::SerializationInterface* serial)
{
    if (lastInside && serial->OpenRecord(kInsideRecord, 2)) {
        serial->WriteRecordData(lastInside);
        serial->WriteRecordData(insideExit);
    }
}

bool LoadInside(const F4SE::SerializationInterface* serial, std::uint32_t type, std::uint32_t version, std::uint32_t length)
{
    if (type != kInsideRecord) return false;
    if (version != 1 && version != 2) return true;
    CoSaveReader record{*serial, length};
    std::uint32_t id = 0, exit = 0;
    if (!record.Read(id) || (version == 2 && !record.Read(exit))) return true;
    lastInside = serial->ResolveFormID(id).value_or(0);
    if (version == 2) insideExit = serial->ResolveFormID(exit).value_or(0);
    return true;
}

void RevertInside()
{
    lastInside = insideExit = 0;
    waitingDoor = 0;
}

// A parked vehicle in the air or sunk (ChooseRest: a console placeatme, a restored wreck's spot) is set on the ground
// under it, its slope's pitch and roll, before it is keyframed there; one resting already is left as it is. A hover car
// rests at its `height` over the higher of that ground and the water under it, as it rides.
void Ground(RE::TESObjectREFR& ref, const Config& config)
{
    auto* cell = ref.GetParentCell();
    const auto* base = ref.GetObjectReference();
    if (!cell || !cell->GetbhkWorld() || !base) return;
    const Vec3 origin = ToVec(ref.data.location);
    const Basis yaw = RotateZ(-ref.data.angle.z);
    Box box = BoundsOf(*base);
    box.min.z -= config.stance;
    const auto ground = GroundUnder(cell, origin, yaw);
    // shortcut: the water's height at the origin stands for the whole footprint (a surface is flat).
    const auto water = config.hover ? WaterSurface(*cell, origin, box.max.z + kUnstuckHeadroom, kUnstuckDepth) : std::nullopt;
    const auto floor = [&](float x, float y, float top) {
        const auto under = ground(x, y, top);
        return water ? std::optional(std::max(under.value_or(*water - origin.z), *water - origin.z)) : under;
    };
    const Vec3 up = yaw.ApplyInverse(RefRotation(ToVec(ref.data.angle)).c2);
    const auto rest = ChooseRest(box, floor, config.hover ? config.hover->height : 0.0F, up);
    if (!rest) return;
    const Vec3 at = origin + yaw.Apply(rest->origin);
    ref.SetLocationOnReference(ToNi(at));
    // A mech stands upright on a slope.
    ref.SetAngleOnReference(ToNi(RefAngles(config.mech ? yaw : Compose(yaw, rest->axes))));
    ref.Update3DPosition(true);
    spdlog::info("vehicles: {:08X} set {} from {:.0f} {:.0f} {:.0f} to {:.0f}", ref.GetFormID(), config.hover ? "at its hover height" : "on the ground", origin.x,
        origin.y, origin.z, at.z);
}

// A submarine nobody has driven yet (the console's: a terminal's is the player's and set down deep), in the shallows or
// another's hull: into the nearest deep water. Left where it is while any of the bottom under it is not known (the next
// cell not loaded yet).
void LaunchDeep(RE::TESObjectREFR& ref, const Config& config)
{
    auto* cell = ref.GetParentCell();
    const auto* base = ref.GetObjectReference();
    if (!cell || !cell->GetbhkWorld() || !base || owned::Owns(ref)) return;
    const Box box = BoundsOf(*base);
    const Vec3 origin = ToVec(ref.data.location);
    const auto water = WaterSurface(*cell, origin, WaterAbove(&config, box), kUnstuckDepth);
    const Basis yaw = RotateZ(-ref.data.angle.z);
    const auto known = [&](Vec3 p) {
        const Vec3 at = origin + yaw.Apply({p.x, p.y, 0});
        return gunfire::Pick(cell, {at.x, at.y, *water + kUnstuckDepth}, {at.x, at.y, *water - boat::kSubmarineReach}, false).has_value();
    };
    if (!water || !std::ranges::all_of(FootprintSamples(box), known)) return;
    const auto spot = DeepWater(*cell, config, box, origin, ref.data.angle.z, &ref);
    const auto away = [&] { return Vec3{spot->at.x - origin.x, spot->at.y - origin.y, 0}; };
    if (!spot) return Notify(repair::ShallowNotice(garage::DisplayName(ref), std::nullopt, false, settings::ImperialUnits()).c_str());
    if (away().Length() < 1.0F && spot->heading == ref.data.angle.z) return;
    MoveParked(ref, config, spot->at, {0, 0, spot->heading});
    spdlog::info("vehicles: {} {:08X} set down in deep water at {:.0f} {:.0f}, not {:.0f} {:.0f}", config.editorId, ref.GetFormID(), spot->at.x, spot->at.y, origin.x, origin.y);
    if (away().Length() >= 1.0F) Notify(i18n::Format("{} needs deeper water: it is {} of here.", garage::DisplayName(ref), repair::FarAndWay(away().x, away().y, settings::ImperialUnits())).c_str());
}

// A vehicle's freshly loaded 3D (a load, or a repaired wreck's own model back): its lamps, and unless the player drives
// it, parked: on the ground (Ground) and keyframed. Runs as a task, once the 3D is in place.
void Settle(std::uint32_t formID)
{
    F4SE::GetTaskInterface()->AddTask([formID] {
        auto* ref = RE::TESForm::GetFormByID<RE::TESObjectREFR>(formID);
        if (const auto* config = ConfigOf(ref)) {
            EnsureLamps(*ref, *config);
            if (IsCreature(*config)) loafScan = 0;
            if (config->airship) mods::SyncLaunchDeck(*ref, *config);
        }
        if (!ConfigOf(ref) || (drive && drive->handle == ref->GetHandle()) || NpcDriven(*ref)) return;
        // A rover nobody drives is parked: keyframed, so it neither rolls nor is pushed. Its turret is mounted
        // now so a parked rover (a fresh placeatme too) shows it. A boat floats instead (SettleBoat) where the water is
        // deep enough; ashore it rests on the ground too (a restored hulk's origin need not be its keel: the canoe's is
        // its middle).
        const auto& boat = ConfigOf(ref)->boat;
        const auto keyframe = [ref] {
            if (auto* collision = Chassis(ref->Get3D())) {
                collision->SetMotionType(Preset::kKeyframed);
                Hold(HavokOf(*ref), *collision);
                // It may have moved so for a step already (nan compares false).
                constexpr float kOff = 5.0F;
                const auto* body = collision->GetBody();
                if (body && !((FrameOf(*body).translation * kHavokToGame - ToVec(ref->data.location)).Length() < kOff)) {
                    spdlog::info("vehicles: {:08X} was loaded off its place: put back", ref->GetFormID());
                    ref->Update3DPosition(true);
                }
            }
        };
        // Nor is one that hangs on a hook or comes down from it (Lift.inl).
        if (IsLifted(*ref)) {
            keyframe();
            EnsureTurret(*ref, *ConfigOf(ref), AssetsOf(*ConfigOf(ref)));
            return;
        }
        // A wreck is set down where it is (TendWreck), not refloated or stood on its wheels.
        const bool wreck = MayFall(*ref);
        if (wreck && !fallingWrecks.contains(formID)) {
            seenVehicles.erase(formID);
            TendWreck(*ref);
        }
        // An airship stays where it was left, in the air too; spawned, its deck (the origin) is at the player's feet.
        // So does a plane put up in the air (Fusion Tools) or saved in flight.
        const bool aloft = ConfigOf(ref)->plane && HeightAboveGround(*ref, ToVec(ref->data.location)) > plane::kAloft;
        // What stood on a ferry does still (SetCargo), its deck perhaps not loaded yet.
        if (!wreck && !boat && !aloft && !ConfigOf(ref)->airship && !MooringOf(*ref) && !CargoOf(*ref)) Ground(*ref, *ConfigOf(ref));
        keyframe();
        if (!wreck && boat && boat->dive) LaunchDeep(*ref, *ConfigOf(ref));
        if (!wreck && boat && !MooringOf(*ref) && !SettleBoat(*ref, *boat) && !boat->ferry) Ground(*ref, *ConfigOf(ref));
        // An amphibian floats where it would (Swims); else Ground stood it on its wheels above.
        if (const auto& amphibious = ConfigOf(ref)->amphibious; !wreck && amphibious && !CargoOf(*ref)) (void)SettleBoat(*ref, *amphibious);
        if (dock::HasDavits(*ConfigOf(ref))) SupplyRowboat(*ref);
        if (!Destroyed(*ref) && FerryConfig(*ref)) FerryOf(*ref);
        EnsureTurret(*ref, *ConfigOf(ref), AssetsOf(*ConfigOf(ref)));
        // A dog cart is only kept: its dog may not be loaded yet (ScanTrailers removes it once it is known none follows).
        if (const auto& t = ConfigOf(ref)->trailer) EnsureTrailer(*ref, *ConfigOf(ref), "load", FateOf(*t, false, dogCart));
    });
}

// Recalled vehicles (RecallToBay; no hulk) waiting for their 3D, which a moved reference may load without the event Settle goes by, and
// restored wrecks' vehicles waiting for their disabled hulk's collision to leave the world before they are grounded
// (Park): picked while it stood, the hulk (often tipped on its side) was the uneven "ground" ChooseRest leaves a
// vehicle on, in the air. Main thread only.
struct Parking {
    std::uint32_t vehicle, hulk;
    float waited = 0;
};
std::vector<Parking> parking;
constexpr float kParkWaitSeconds = 3.0F;

void ParkWaiting(float delta)
{
    std::erase_if(parking, [delta](Parking& p) {
        const auto* hulk = RE::TESForm::GetFormByID<RE::TESObjectREFR>(p.hulk);
        const auto* vehicle = RE::TESForm::GetFormByID<RE::TESObjectREFR>(p.vehicle);
        const bool gone = p.hulk ? !hulk || !hulk->Get3D() : vehicle && vehicle->Get3D();
        if (!gone && (p.waited += delta) < kParkWaitSeconds) return false;
        spdlog::info("vehicles: {:08X} parked {}", p.vehicle, p.hulk ? gone ? std::format("once its hulk's 3D was gone ({:.2f} s)", p.waited) : std::string("with its hulk's 3D still loaded")
            : std::format("after its recall, {} ({:.2f} s)", gone ? "loaded" : "not loaded yet", p.waited));
        Settle(p.vehicle);
        return true;
    });
}

struct LoadSink : RE::BSTEventSink<RE::TESObjectLoadedEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::TESObjectLoadedEvent& event, RE::BSTEventSource<RE::TESObjectLoadedEvent>*) override
    {
        if (event.loaded && ConfigOf(RE::TESForm::GetFormByID<RE::TESObjectREFR>(event.formID))) Settle(event.formID);
        return RE::BSEventNotifyControl::kContinue;
    }
};

void ReadMaterialNames()
{
    auto* data = RE::TESDataHandler::GetSingleton();
    if (!data) return;
    for (auto* material : data->GetFormArray<RE::BGSMaterialType>())
        if (material && material->materialName.c_str()) materialNames[material->materialID] = material->materialName.c_str();
}

// Every catalog in Data/F4SE/Plugins/B21_Vehicles/ (this mod's and any other mod's), merged.
VehicleData ReadCatalogs()
{
    plazaEntries.clear();
    VehicleData all;
    const auto folder = fusionframework::paths::GameRoot() / L"Data" / L"F4SE" / L"Plugins" / L"B21_Vehicles";
    std::error_code error;
    // The error_code overloads throughout: a third-party file's name need not fit the ANSI code page.
    for (std::filesystem::directory_iterator it(folder, error), end; !error && it != end; it.increment(error)) {
        const auto& entry = *it;
        if (entry.path().extension() != L".json") continue;
        const auto text = fusionframework::config::ReadFile(entry.path());
        const auto document = text ? nlohmann::json::parse(*text, nullptr, false) : nlohmann::json();
        if (!document.is_object()) {
            spdlog::error("vehicles: {} is not a JSON object", fusionframework::config::Utf8(entry.path()));
            continue;
        }
        auto data = ParseVehicleData(document);
        ReadPlazaEntries(document);
        spdlog::info("vehicles: {}: {} vehicles, {} paint lists, {} malformed", fusionframework::config::Utf8(entry.path().filename()), data.vehicles.size(),
            data.extraPaints.size(), data.skipped);
        MergeCatalog(all, std::move(data));
    }
    AddExtraPaints(all);
    return all;
}

bool ModelInstalled(const RE::TESFurniture& furniture)
{
    const auto path = std::string("Meshes\\") + furniture.GetModel();
    return fusionframework::files::Size(path.c_str()).has_value();
}

// The loaded forms a config names.
Assets FormsOf(const Config& config)
{
    Assets forms;
    const auto lookup = [](const std::optional<FormKey>& key) {
        return key ? fusionframework::forms::LookupForm<RE::TESForm>(key->local, key->plugin) : nullptr;
    };
    for (const auto& [name, sound] : config.sounds) {
        forms.sounds[name] = {lookup(sound.start) ? lookup(sound.start)->As<RE::BGSSoundDescriptorForm>() : nullptr,
            lookup(sound.stop) ? lookup(sound.stop)->As<RE::BGSSoundDescriptorForm>() : nullptr};
    }
    if (auto* light = lookup(config.fx.headlight)) forms.headlight = light->As<RE::TESBoundObject>();
    forms.boost = lookup(config.fx.boost);
    forms.verticalBoost = lookup(config.fx.verticalBoost);
    if (auto* exhaust = lookup(config.fx.exhaust)) forms.exhaust = exhaust->As<RE::BGSArtObject>();
    for (const auto& row : config.dust)
        if (auto* form = lookup(row.form)) forms.dust.emplace_back(row.pattern, form);
    // Skids: FO4 has no tyre squeal, so a vehicle without its own `skid` sound gets the closest vanilla loop,
    // OBJYangtzePeriscopeTurnLPM (a metal-on-metal squeak wavering 0.5-1.4 kHz); the dirt a molerat throws.
    static auto* squeal = fusionframework::forms::LookupForm<RE::BGSSoundDescriptorForm>(0x22BC53, "Fallout4.esm");
    static auto* dirt = fusionframework::forms::LookupForm<RE::TESForm>(0x034D49, "Fallout4.esm");
    if (squeal) forms.sounds.try_emplace("skid", SoundForms{squeal, nullptr});
    forms.skidDirt = dirt;
    for (const auto& [event, topicKey] : config.barks)
        if (auto* topic = lookup(topicKey) ? lookup(topicKey)->As<RE::TESTopic>() : nullptr) forms.barks[event] = topic;
    const auto gunOf = [&](const Weapon& weapon) -> Gun {
        auto* form = fusionframework::forms::LookupForm<RE::TESObjectWEAP>(weapon.form.local, weapon.form.plugin);
        if (!form) {
            spdlog::warn("vehicles: {}: weapon {}|{:06X} is not a loaded WEAP", config.editorId, weapon.form.plugin, weapon.form.local);
            return {weapon};
        }
        auto* fire = lookup(weapon.fireSound);
        auto* rounds = lookup(weapon.ammo) ? lookup(weapon.ammo)->As<RE::TESAmmo>() : nullptr;
        if (weapon.ammo && !rounds)
            spdlog::warn("vehicles: {}: ammo {}|{:06X} is not a loaded AMMO; that gun is unlimited", config.editorId, weapon.ammo->plugin, weapon.ammo->local);
        auto* shell = lookup(weapon.projectile) ? lookup(weapon.projectile)->As<RE::BGSProjectile>() : nullptr;
        if (weapon.projectile && !shell)
            spdlog::warn("vehicles: {}: projectile {}|{:06X} is not a loaded PROJ; that gun fires its ammo's", config.editorId,
                weapon.projectile->plugin, weapon.projectile->local);
        auto* stream = lookup(weapon.stream) ? lookup(weapon.stream)->As<RE::BGSArtObject>() : nullptr;
        if (weapon.stream && !stream)
            spdlog::warn("vehicles: {}: stream {}|{:06X} is not a loaded ARTO", config.editorId, weapon.stream->plugin, weapon.stream->local);
        std::vector<RE::BGSExplosion*> warheads;
        std::vector<RE::TESObjectWEAP*> shellRounds;
        // Reticles are loose files: the HUD reads them from disk, not from the archives.
        static const auto data = fusionframework::paths::GameRoot() / "Data";
        std::vector<std::string_view> reticles;
        if (weapon.sight) reticles.push_back(weapon.sight->reticle);
        for (const auto& w : weapon.warheads) reticles.push_back(w.reticle);
        if (reticle::IsPicture(weapon.crosshair)) reticles.push_back(weapon.crosshair);
        for (const auto reticle : reticles) {
            std::error_code error;
            if (!reticle.empty() && !std::filesystem::exists(data / std::filesystem::path(std::u8string(reticle.begin(), reticle.end())), error))
                spdlog::warn("vehicles: {}: reticle Data/{} is not there; a drawn one shows in its place", config.editorId, reticle);
        }
        for (const auto& w : weapon.warheads) {
            warheads.push_back(w.explosion ? fusionframework::forms::LookupForm<RE::BGSExplosion>(w.explosion->local, w.explosion->plugin) : nullptr);
            if (w.explosion && !warheads.back())
                spdlog::warn("vehicles: {}: warhead {}: {}|{:06X} is not a loaded EXPL; it goes off as the shot's own", config.editorId, w.name,
                    w.explosion->plugin, w.explosion->local);
            shellRounds.push_back(w.round ? fusionframework::forms::LookupForm<RE::TESObjectWEAP>(w.round->local, w.round->plugin) : nullptr);
            if (w.round && !shellRounds.back())
                spdlog::warn("vehicles: {}: shell {}: round {}|{:06X} is not a loaded WEAP; the gun fires its own", config.editorId, w.name,
                    w.round->plugin, w.round->local);
        }
        Gun gun{weapon, form, fire ? fire->As<RE::BGSSoundDescriptorForm>() : nullptr, rounds, shell, stream, std::move(warheads), std::move(shellRounds)};
        gun.shell = lookup(weapon.shell) ? lookup(weapon.shell)->As<RE::TESAmmo>() : nullptr;
        if (weapon.shell && !gun.shell)
            spdlog::warn("vehicles: {}: shell {}|{:06X} is not a loaded AMMO; that gun keeps its ammo", config.editorId, weapon.shell->plugin, weapon.shell->local);
        return gun;
    };
    for (std::size_t i = 0; i < config.weapons.size(); ++i)
        if (auto gun = gunOf(config.weapons[i]); gun.form) {
            gun.slot = ammo::Slot(config.weapons, i);
            forms.guns.push_back(std::move(gun));
        }
    std::vector<Weapon> manned;
    for (const auto& gun : config.gunners) manned.push_back(gun.weapon);
    for (std::size_t i = 0; i < manned.size(); ++i) {
        forms.doorGuns.push_back(gunOf(manned[i]));
        forms.doorGuns.back().slot = ammo::kDoorGunSlot + ammo::Slot(manned, i);
    }
    spdlog::info("vehicles: {}: {} sounds, {} weapons, headlight {}, boost fx {}, {} dust surfaces, {} barks", config.editorId,
        forms.sounds.size(), forms.guns.size(), forms.headlight != nullptr, forms.boost != nullptr, forms.dust.size(), forms.barks.size());
    return forms;
}

const Assets& AssetsOf(const Config& config)
{
    const auto found = assets.find(&config);
    if (found != assets.end()) return found->second;
    auto forms = FormsOf(config);
    // A mech's is read beside its catalog, once.
    if (config.mech)
        if (const auto own = configs.find(fusionframework::forms::LookupForm<RE::TESFurniture>(config.key.local, config.key.plugin)); own != configs.end())
            forms.rig = assets.at(&own->second).rig;
    return assets[&config] = std::move(forms);
}

// Aircraft of the loaded plugins whose model is not installed: they have no `configs` entry.
std::unordered_set<const RE::TESForm*> aircraftWithoutModel;

void ReadVehicleData()
{
    ReadMaterialNames();
    mods::Load();
    trailerTrucks = std::ranges::any_of(mods::All().mods, [](const auto& mod) { return mod.second.set.is_object() && mod.second.set.contains("trailer"); });

    auto data = ReadCatalogs();
    stylePictures = {};
    for (const auto& [style, picture] : data.reticles) {
        const auto named = reticle::StyleNamed(style);
        const auto file = fusionframework::paths::GameRoot() / L"Data" / std::filesystem::path(std::u8string(picture.begin(), picture.end()));
        std::error_code error;
        if (!named) spdlog::warn("vehicles: reticles: {} is not a reticle style", style);
        else if (!std::filesystem::exists(file, error)) spdlog::warn("vehicles: reticles: {}: Data/{} is not there; the drawn one stays", style, picture);
        else stylePictures[static_cast<std::size_t>(*named)] = file;
    }
    armor::SetRounds(data.rounds);
    const auto hulks = Hulks(data.vehicles);
    std::size_t unresolved = 0;
    for (auto& [key, config] : data.vehicles) {
        auto* furniture = fusionframework::forms::LookupForm<RE::TESFurniture>(key.local, key.plugin);
        if (!furniture) {
            ++unresolved;
            spdlog::warn("vehicles: {}|{:06X} ({}) is not a loaded FURN", key.plugin, key.local, config.editorId);
            continue;
        }
        if (auto* files = RE::TESDataHandler::GetSingleton(); !config.needsPlugin.empty() && !(files && files->GetLoadedModIndex(config.needsPlugin))) {
            spdlog::info("vehicles: {} is left out: {} is not loaded", config.editorId, config.needsPlugin);
            continue;
        }
        // The FO76 vehicles' models come from the FO76 conversion, not this mod: without it the FURN stays a chair.
        if (!ModelInstalled(*furniture)) {
            ++unresolved;
            spdlog::warn("vehicles: {} ({}): its model {} is not installed", config.editorId, key.plugin, furniture->GetModel());
            if (dock::IsAircraft(config)) aircraftWithoutModel.insert(furniture);
            continue;
        }
        std::shared_ptr<const mech::Rig> bones;
        if (config.mech) {
            // Only a file beside the catalogs: the name is a third party's too.
            const auto file = fusionframework::paths::GameRoot() / L"Data" / L"F4SE" / L"Plugins" / L"B21_Vehicles" / std::filesystem::path(config.mech->rig).filename();
            const auto bytes = fusionframework::config::ReadFile(file);
            auto rig = bytes ? mech::ParseRig(*bytes) : std::nullopt;
            if (!rig || !mech::Bind(*rig, *config.mech)) {
                ++unresolved;
                spdlog::error("vehicles: {}: {} {}", config.editorId, config.mech->rig, !bytes ? "is missing" : !rig ? "is not a clip file" : "lacks the catalog's bones");
                continue;
            }
            bones = std::make_shared<const mech::Rig>(std::move(*rig));
        }
        spdlog::info("vehicles: {} {:08X}: {} wheels, {} seats, {:.0f} kg", config.editorId, furniture->GetFormID(), config.wheels.size(),
            config.seats.size(), config.physics.mass);
        // FO4 reads a marker's keyword as "the actor must have it" (CalculateFirstFreeMarkerFunctor); Starfield's
        // are seat roles (VehicleDriverSeat, ...) no FO4 actor has, so nobody could sit. The driver's marker (the
        // first, as `seats`) opens to anyone; the others stay closed, so whoever sits lands in the driver's seat.
        if (!furniture->markersArray.empty()) furniture->markersArray[0].actorMustHaveKeyword = nullptr;
        // Open to anyone, it would also be a chair to every settler with nothing to do.
        furniture->flags |= std::to_underlying(RE::TESObjectACTI::ActiFlags::kNoSandbox);
        // SitWaitMenu::OnEnterFurniture offers Wait in any chair without FurnitureCantWait (the keyword of the
        // default object FurnitureCantWaitKeyword_DO): no passing time at the wheel.
        static auto* cantWait = fusionframework::forms::LookupForm<RE::BGSKeyword>(0x0BA2F6, "Fallout4.esm");
        if (auto* keywords = static_cast<RE::BGSKeywordForm*>(furniture); cantWait && !keywords->HasKeyword(cantWait)) keywords->AddKeyword(cantWait);
        // TESFurniture::Activate refuses the player a chair while in combat ("sCombatCannotActivate") unless it has
        // CanUseFurnitureForCombat (the keyword of the default object CanUseThisFurnitureForCombat_DO, the engine's
        // switch for exactly this); the vehicles that skip it for a quick sit (no interior) were never refused.
        static auto* inCombat = fusionframework::forms::LookupForm<RE::BGSKeyword>(0x09C06B, "Fallout4.esm");
        if (auto* keywords = static_cast<RE::BGSKeywordForm*>(furniture); inCombat && !keywords->HasKeyword(inCombat)) keywords->AddKeyword(inCombat);
        // The trunk (garage::OpenTrunk): a FURN without a container drops what goes into its inventory (GameIDs.h).
        if (config.trunk > 0.0F || mods::AddsTrunk(mods::All(), config)) {
            static REL::Relocation<RE::TESContainer* (*)(RE::TESFurniture*)> addContainer{ids::FurnitureGetOrAddContainer};
            addContainer(furniture);
        }
        if (healthOn) {
            auto* explosion = fusionframework::forms::LookupForm<RE::BGSExplosion>(config.explosion.local, config.explosion.plugin);
            if (!explosion) spdlog::warn("vehicles: {}: explosion {}|{:06X} is not a loaded EXPL; it is wrecked without one", config.editorId, config.explosion.plugin, config.explosion.local);
            auto* wreckForm = config.wreck ? fusionframework::forms::LookupForm<RE::TESForm>(config.wreck->local, config.wreck->plugin) : nullptr;
            auto* wreck = wreckForm ? wreckForm->As<RE::BGSModelMaterialSwap>() : nullptr;
            if (config.wreck && !wreck) spdlog::warn("vehicles: {}: wreck {}|{:06X} is not a loaded model form; its wreck is charred instead", config.editorId, config.wreck->plugin, config.wreck->local);
            // A mech's wreck is its own model, so it is charred as one without.
            if (IsCreature(config) || (wreck && !config.mech)) hulked.insert(furniture);
            MakeDestructible(*furniture, config, explosion, wreck);
            for (const auto& more : config.moreWrecks) {
                auto* form = fusionframework::forms::LookupForm<RE::TESForm>(more.local, more.plugin);
                auto* model = form ? form->As<RE::BGSModelMaterialSwap>() : nullptr;
                auto* destructible = form ? form->As<RE::BGSDestructibleObjectForm>() : nullptr;
                if (!wreck || !model || !destructible) {
                    spdlog::warn("vehicles: {}: wreck {}|{:06X} is not a loaded form with a model and destruction data (MSTT); it is left out", config.editorId, more.plugin, more.local);
                    continue;
                }
                MakeDestructible(*destructible, config, explosion, model);
                wreckVariants[furniture].push_back({form, destructible});
            }
            spdlog::info("vehicles: {}: {} health, wreck {}", config.editorId, config.health, wreck ? wreck->GetModel() : "charred");
        }
        if (config.trailer) trailerTrucks = true;
        if (config.interior)
            for (const auto& exit : config.interior->exits) {
                if (const auto id = fusionframework::forms::LookupFormID(exit.local, exit.plugin)) interiorExits.emplace(id, furniture);
                else spdlog::warn("vehicles: {}: interior exit {}|{:06X} is not loaded", config.editorId, exit.plugin, exit.local);
            }
        const auto& kept = configs.emplace(furniture, std::move(config)).first->second;
        if (kept.ballistics && healthOn) {
            armor::Use(kept);
            vats::InstallImpacts();
        }
        if (kept.one && kept.cabin) RegisterShipHome(*furniture, *kept.cabin);
        auto& forms = assets[&kept] = FormsOf(kept);
        forms.rig = std::move(bones);
    }
    spdlog::info("vehicles: {} vehicles ({} unresolved, {} malformed)", configs.size(), unresolved, data.skipped);
    for (const auto& [hulk, vehicle] : hulks.vehicleOf) {
        auto* furniture = fusionframework::forms::LookupForm<RE::TESFurniture>(vehicle.local, vehicle.plugin);
        // A DLC's wrecks are missing without the DLC.
        auto* base = fusionframework::forms::LookupForm<RE::TESForm>(hulk.local, hulk.plugin);
        if (base && configs.contains(furniture)) {
            hulkVehicles.emplace(base, furniture);
            const auto& frames = configs.at(furniture).hulkFrames;
            if (const auto frame = frames.find(hulk); frame != frames.end()) hulkFrames.emplace(base, frame->second);
        }
    }
    for (const auto& wreck : hulks.kept)
        if (const auto id = fusionframework::forms::LookupFormID(wreck.local, wreck.plugin)) keptWrecks.insert(id);
    if (hulks.shared) spdlog::warn("vehicles: {} wreck bases are named by two vehicles; the first catalog's wins", hulks.shared);
    spdlog::info("vehicles: {} of {} vanilla wreck bases can be restored", hulkVehicles.size(), hulks.vehicleOf.size());
}
}

std::optional<UnstuckPlace> FindUnstuck(RE::TESObjectREFR& ref, Vec3 origin, float heading)
{
    auto* cell = ref.GetParentCell();
    const auto* base = ref.GetObjectReference();
    auto place = cell && base ? FindRoom(*cell, *base, origin, heading) : std::nullopt;
    if (const auto* config = ConfigOf(&ref); place && config) place->origin = place->origin + place->axes.c2 * config->stance;
    return place;
}

std::optional<UnstuckPlace> FindRoom(RE::TESObjectCELL& cell, const RE::TESBoundObject& base, Vec3 origin, float heading, bool openSky)
{
    constexpr float kSky = 10000.0F;
    const auto* config = VehicleConfig(base);
    const Box box = BoundsOf(base);
    const Basis yaw = RotateZ(-heading);
    const auto world = [&](const UnstuckPlace& p) { return UnstuckPlace{origin + yaw.Apply(p.origin), Compose(yaw, p.axes)}; };
    auto place = ChooseUnstuck(box, GroundUnder(&cell, origin, yaw), [&](const UnstuckPlace& p) {
        const auto at = world(p);
        // A mech wades far deeper than it should be put down in.
        const bool wet = config && (config->mech ? WaterSurface(cell, at.origin, box.max.z + 1000.0F, 0.0F) : FloodAt(cell, *config, box.max.z, at.origin)).has_value();
        // Picked from above, where roofs and land face.
        const Vec3 top = at.origin + at.axes.c2 * box.max.z;
        return BoxClear(cell, box, at) && !wet && !(openSky && gunfire::Pick(&cell, top + kUp * kSky, top, false));
    });
    if (place) *place = world(*place);
    return place;
}

// The nearest water within `reach` of `origin` deep and clear enough for a boat (boat::ChooseWaterNear), facing `yaw`:
// where its origin goes.
std::optional<Vec3> NearestWater(RE::TESObjectCELL& cell, const Box& box, const Boat& b, Vec3 origin, const Basis& yaw, float reach)
{
    const auto world = [&](Vec3 p) { return origin + yaw.Apply(p); };
    const auto water = [&](float x, float y) -> std::optional<float> {
        const auto surface = WaterSurface(cell, world({x, y, 0}), kUnstuckDepth, kUnstuckDepth);
        return surface ? std::optional(*surface - origin.z) : std::nullopt;
    };
    const auto clear = [&](Vec3 p) { return BoxClear(cell, box, {world(p), yaw}); };
    const auto place = boat::ChooseWaterNear(box, b, water, GroundUnder(&cell, origin, yaw), clear, DryLandOffsets(reach));
    return place ? std::optional(world(*place)) : std::nullopt;
}

std::optional<Vec3> NearestWater(RE::TESObjectCELL& cell, const RE::TESFurniture& boat, Vec3 origin, float heading)
{
    return NearestWater(cell, BoundsOf(boat), *VehicleConfig(boat)->boat, origin, RotateZ(-heading), kResetReach);
}

std::optional<UnstuckPlace> FindRoomBeside(RE::TESObjectCELL& cell, const RE::TESFurniture& vehicle, Vec3 origin, float heading, Vec3 player, GroundSearch& stats)
{
    const auto* config = VehicleConfig(vehicle);
    if (!config) return std::nullopt;
    const Box box = BoundsOf(vehicle);
    const Basis yaw = RotateZ(-heading);
    const auto world = [&](const UnstuckPlace& p) { return UnstuckPlace{origin + yaw.Apply(p.origin), Compose(yaw, p.axes)}; };
    // A boat goes afloat when there is water in reach, else onto the ground as any vehicle.
    if (config->boat)
        if (const auto afloat = NearestWater(cell, vehicle, origin, heading)) return UnstuckPlace{*afloat, yaw};
    auto place = ChooseRoomBeside(box, config->plane || config->rotor, yaw.ApplyInverse(player - origin), GroundUnder(&cell, origin, yaw),
        [&](const UnstuckPlace& p) { return BoxClear(cell, box, world(p)) && !FloodAt(cell, *config, box.max.z, world(p).origin); }, stats);
    if (place) *place = world(*place);
    return place;
}

bool HasCellAt(RE::TESObjectREFR& ref, Vec3 at)
{
    auto* cell = ref.GetParentCell();
    if (!cell) return false;
    if (cell->IsInterior()) return true;
    auto* world = cell->worldSpace;
    if (!world) return false;
    const auto found = world->cellMap.find(ExteriorCellKey(at));
    // TESWorldSpace::GetCellFromKey also passes over a cell without TESForm flag 0x8 (not yet initialised).
    if (found != world->cellMap.end() && found->second && (found->second->formFlags & 0x8) != 0) return true;
    // The cell map has only the cells read in so far, which a fast plane outruns (players, 2026-12-19: the P-80 and the
    // Transport Plane turned back mid-map). TESWorldSpace::LoadCell reads one in wherever a master's OFST table has it
    // (FindCellInFile), so a cell in a table is there.
    using Item = RE::NiTMapItem<RE::TESFile*, RE::TESWorldSpace::OFFSET_DATA*>;
    struct Tables {  // offsetDataMap's NiTMapBase, whose members are private: OG 1.10.163 and AE 1.11.240 read them so
        void* vtable;
        std::uint32_t capacity;
        Item** buckets;
    };
    const auto& tables = reinterpret_cast<const Tables&>(world->offsetDataMap);
    const auto cellAt = ExteriorCell(at);
    for (std::uint32_t i = 0; tables.buckets && i < tables.capacity; ++i)
        for (const Item* item = tables.buckets[i]; item; item = item->next) {
            const auto* data = item->second;
            if (!data || !data->cellFileOffsets) continue;
            const int index = CellTableIndex({data->offsetMinCoords.x, data->offsetMinCoords.y, 0}, {data->offsetMaxCoords.x, data->offsetMaxCoords.y, 0}, cellAt);
            if (index >= 0 && data->cellFileOffsets[index] != 0) return true;
        }
    return false;
}

// --- The Launch Deck (`airship.top_deck`): no stairs reach it, so the vehicle menu takes the player up and down ---

// Down from the runway is anywhere under it, the ship's decks or the ground.
constexpr float kUnderTopDeck = 300.0F;

bool OnTopDeck(const RE::TESObjectREFR& ship, const Airship& a, const RE::PlayerCharacter& player)
{
    const Vec3 local = RotateZ(-ship.data.angle.z).ApplyInverse(ToVec(player.data.location) - ToVec(ship.data.location));
    return local.z > a.topDeck->at.z - kUnderTopDeck;
}

bool MayChangeDeck(RE::TESObjectREFR& ship, bool up)
{
    const auto* config = ConfigOf(&ship);
    auto* player = RE::PlayerCharacter::GetSingleton();
    return player && !drive && config && config->airship && config->airship->topDeck && ship.Get3D() && !Destroyed(ship) &&
           OnTopDeck(ship, *config->airship, *player) != up;
}

void ChangeDeck(RE::TESObjectREFR& ship, bool up)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!MayChangeDeck(ship, up)) return;
    const auto& config = *ConfigOf(&ship);
    const auto& a = *config.airship;
    // A runway whose parts are still loading has no collision yet: the player would slide off the envelope.
    if (up && !mods::SyncLaunchDeck(ship, config)) {
        Notify(i18n::Text("The Launch Deck is still loading. Try again in a moment.").c_str());
        return;
    }
    const Spot spot = up ? *a.topDeck : Spot{a.exit, 0.0F};
    const Vec3 at = ToVec(ship.data.location) + RotateZ(-ship.data.angle.z).Apply(spot.at);
    if (!HasCellAt(*player, at)) return;
    spdlog::info("vehicles: the player goes {} {:08X}'s launch deck", up ? "up to" : "down from", ship.GetFormID());
    player->SetAngleOnReference({0.0F, 0.0F, ship.data.angle.z + spot.heading});
    player->SetPosition(ToNi(at), true);
}

std::optional<float> LandscapeTop(RE::TESObjectREFR& ref, Vec3 at)
{
    constexpr float kSky = 20000.0F, kDepth = 20000.0F;
    auto* cell = ref.GetParentCell();
    if (!cell || cell->IsInterior()) return std::nullopt;
    const auto hit = PickOn(*cell, at + kUp * kSky, at - kUp * kDepth, 1ULL << std::to_underlying(RE::COL_LAYER::kTerrain));
    return hit ? std::optional(hit->z) : std::nullopt;
}

RE::TESObjectREFR* TrailerFor(RE::TESObjectREFR& truck) { return TrailerOf(truck); }

bool TrailerBusy(RE::TESObjectREFR& truck)
{
    if (IsTrailered(truck) || Laden(truck)) return true;
    const auto* t = CarrierOf(truck);
    auto* trailer = t && t->carry->ramp ? TrailerOf(truck) : nullptr;
    return trailer && !CheckFlatbed(truck, *trailer, *t->carry, false);
}

std::vector<std::pair<RE::NiPointer<RE::TESObjectREFR>, RE::NiPointer<RE::TESObjectREFR>>> Trailers()
{
    std::vector<std::pair<RE::NiPointer<RE::TESObjectREFR>, RE::NiPointer<RE::TESObjectREFR>>> out;
    for (const auto& [id, handle] : trailers) {
        auto* truck = RE::TESForm::GetFormByID<RE::TESObjectREFR>(id);
        auto trailer = truck && !truck->IsDeleted() ? handle.get() : nullptr;
        if (trailer && !trailer->IsDeleted()) out.emplace_back(truck, std::move(trailer));
    }
    return out;
}

void SetDurability(float scale) { durability = std::isfinite(scale) ? std::clamp(scale, 0.25F, 10.0F) : 1.0F; }
void SetRideHeight(float cm) { rideHeight = std::isfinite(cm) ? std::clamp(cm, 0.0F, kMaxRideHeightCm) / 100.0F : 0.0F; }
void SetGamepadLayout(std::string_view layout)
{
    padLayout = PadLayoutOf(layout);
    // The pedals let go with the layout.
    if (drive) {
        drive->keys.gas = drive->keys.brake = 0;
        Repedal(*drive);
    }
}
void SetRideGun(bool on)
{
    rideGunOn = on;
    if (on) return ridegun::Install();
    if (!drive || !drive->gunAim) return;
    drive->gunAim.reset();
    drive->aimPoint.reset();
    drive->gunHold = 0;
    if (auto* player = RE::PlayerCharacter::GetSingleton()) ridegun::Release(*player);
}
void SetRaiderBikers(bool on) { SwitchRaiderBikers(on); }
void SpawnGang()
{
    const auto* player = RE::PlayerCharacter::GetSingleton();
    const auto* cell = player ? player->GetParentCell() : nullptr;
    if (!cell) return;
    if (cell->IsInterior()) return Notify(i18n::Text("Go outdoors to spawn a bike gang.").c_str());
    if (auto* test = fusionframework::forms::LookupForm<RE::TESGlobal>(kGangTest, "B21_Vehicles.esp")) test->value = 4.0F;
}
void SetDogCart(bool on) { dogCart = on; }

void SetPassengerGuns(bool on)
{
    passengerGuns = on;
    if (on) ridegun::Install();
}
void SetVehicleParts(bool on) { vats::SetEnabled(on && healthOn); }
bool DrivenByNpc(RE::TESObjectREFR& ref) { return NpcDriven(ref); }

std::vector<settings::CameraModel> settings::CameraModels()
{
    std::vector<CameraModel> out;
    for (const auto& [base, config] : configs) {
        if (!config.firstPerson) continue;
        const auto name = RE::TESFullName::GetFullName(*base);
        out.push_back({config.key, name.empty() ? config.editorId : i18n::Text(name)});
    }
    std::ranges::sort(out, {}, &CameraModel::name);
    return out;
}

void SetFirstPerson(bool headSway, std::string_view camera, bool smooth)
{
    headSwayOn = headSway;
    cameraMode = CameraModeOf(camera);
    smoothCameraOn = smooth;
    if (drive) drive->camera = settings::CameraFor(drive->config->key);
}

void Apply(const Settings& settings)
{
    passengers = settings.passengers;
    SetDogCart(settings.dogCart);
    bikeAnimations = settings.bikeAnimations;
    autoGarageDoors = settings.autoGarageDoors;
    SetDurability(settings.durability);
    SetRideHeight(settings.rideHeight);
    rollAssist = settings.rollAssist;
    handling = settings.handling;
    adaptiveHighSpeedLoading = settings.adaptiveHighSpeedLoading;
    gradualSceneryRestoration = settings.gradualSceneryRestoration;
    riderStunts = settings.riderStunts;
    autoEngine = settings.autoEngine;
    hornAlert = settings.hornAlert;
    looseness = settings.riderLooseness;
    ramDamage = settings.ramDamage;
    invulnerableAirship.store(settings.invulnerableAirship, std::memory_order_relaxed);
    turretLockOn = settings.turretLock;
    healthNumbersOn = settings.healthNumbers;
    resistances.store(settings.resistances, std::memory_order_relaxed);
    SetFirstPerson(settings.headSway, settings.camera, settings.smoothCamera);
    steadyChaseOn = settings.steadyChase;
    reticleOn = settings.showReticle;
    reticleStyle = reticle::StyleNamed(settings.reticleStyle);
    classicHud = settings.classicHud;
    controlsPanel = settings.controlsPanel == "contextual" ? ui::View::ControlsShown::kContextual
                  : settings.controlsPanel == "hidden"     ? ui::View::ControlsShown::kHidden
                                                           : ui::View::ControlsShown::kAlways;
    auto controls = settings.controls;
    for (auto mode : {bindings::Land, bindings::Air, bindings::Sea}) vehicles::settings::ReadKeys(controls[mode], mode);
    if (drive && (Bindings(*drive) != controls[bindings::ModeOf(*drive->config)] || padLayout != PadLayoutOf(settings.gamepadLayout))) {
        ReleaseControls(*drive);
        StopFireLoop(*drive);
    }
    controlProfiles = controls;
    SetGamepadLayout(settings.gamepadLayout);
    SetRideGun(settings.rideGun);
    SetRaiderBikers(settings.raiderBikers);
    SetRaiderFlares(settings.raiderFlares);
    SetVehicleTrader(settings.vehicleTrader);
    traderOnMap = settings.vehicleTrader && settings.vehicleTraderMarker;
    SetPassengerGuns(settings.passengerGuns);
    SetFollowVoice(settings.followerVoice);
    fuel::SetEnabled(settings.fuel);
    fuel::SetAutoScrapOil(settings.autoScrapOil);
    fuel::SetUse(settings.fuelUse);
    fuel::SetAntifreeze(settings.antifreeze);
    ammo::SetEnabled(settings.ammo);
    ammo::SetShells(settings.tankShells);
    marks::SetEnabled(settings.tyreMarks);
    groundDustOn = settings.groundDust;
    tankSparksOn = settings.tankSparks;
    searchlightSweep = settings.searchlightSweep;
    groundEffects = settings.groundEffects;
    fire::SetShare(settings.criticalFire);
    shelter::SetRadiation(settings.shelterRadiation);
    drink::SetEnabled(settings.drunkDriving);
    repair::SetRestoreScale(settings.restoreCost);
    repair::SetPrecombined(settings.precombinedWrecks);
    repair::SetHidePrecombined(settings.hidePrecombinedWrecks);
    repair::SetRestoreWrecks(settings.restoreWrecks);
    loot::SetEnabled(settings.lootWrecks);
    SetVehicleParts(settings.vehicleParts);
    vats::SetTrackRepair(settings.trackRepair);
    healthbar::SetEnabled(settings.vehicleHealthBar);
    owned::SetCompass(settings.compassMarkers);
}

std::vector<FleetTrain> FleetTrains()
{
    std::vector<FleetTrain> out;
    for (const auto& [id, rail] : trains) {
        B21RailState state{};
        auto* ref = RE::TESForm::GetFormByID<RE::TESObjectREFR>(id);
        if (ref && !ref->IsDisabled() && !ref->IsDeleted() && rail.read(id, &state))
            out.push_back({ref, &rail.config, state});
    }
    return out;
}

void PublishApi()
{
    if (auto* papyrus = F4SE::GetPapyrusInterface())
        papyrus->Register([](RE::BSScript::IVirtualMachine* vm) {
            // The engine keeps an actor's vendor faction for as long as its hours last, in it or not, and a settler who "offers
            // services" for a faction they have left matches no greeting: they say nothing.
            vm->BindNativeMethod("B21_Veh_TraderStand", "ForgetTrade", +[](std::monostate, RE::Actor* settler) { if (settler) settler->vendorFaction = nullptr; });
            vm->BindNativeMethod("B21_VertibirdTaxi", "Start", StartTaxi);
            return true;
        });
    static const B21Vehicles_Api table{
        sizeof(B21Vehicles_Api),
        [](std::uint32_t actor, B21Vehicles_Riding* out) {
            std::lock_guard lock(ridersMutex);
            const auto found = riders.find(actor);
            if (found == riders.end()) return false;
            if (out) *out = found->second;
            return true;
        },
        PreparePlayerDown,
        PrepareCrossing,
        CallColumn,
        SendColumn,
        ColumnNow,
        DismissColumn,
        MayCrew,
        SendCrew,
        CrewFoes,
        DismissCrew,
        MayOrder,
        OrderAboard,
        [](std::uint32_t actor) {
            const auto order = TeamOrderOf(actor);
            return order && order->active ? order->vehicle : 0;
        },
    };
    fusionframework::api::Publish(kB21VehiclesApi, &table);
    static const B21Vehicles_RailApi rail{
        sizeof(B21Vehicles_RailApi), RegisterRail, BeginRail, RailControls,
        [](std::uint32_t id) { if (RailDriver(id)) End(); },
        RailPump,
        AddRailAction,
        SetRailHandlers,
        SetRailLights,
    };
    fusionframework::api::Publish(kB21VehiclesRailApi, &rail);
}

void Load(const Settings& settings)
{
    healthOn = settings.health;
    Apply(settings);
    ReadVehicleData();
    if (updateRegistered || configs.empty()) return;
    auto* controls = RE::PlayerControls::GetSingleton();
    auto* loaded = RE::TESObjectLoadedEvent::GetEventSource();
    if (!controls || !loaded) {
        spdlog::error("vehicles: no PlayerControls or object-loaded event source; vehicles are inactive");
        return;
    }
    fusionframework::player::BeforeUpdate(600, &PreUpdate);
    fusionframework::player::OnUpdate(600, &Update);
    updateRegistered = true;
    // The live object's vtable: CommonLib's PlayerControls vtable id names several classes on AE.
    REL::Relocation<std::uintptr_t> controlsTable{*reinterpret_cast<std::uintptr_t*>(controls)};
    WriteVfunc(controlsTable, 0, originalInput, &Input);
    // PlayerCamera's BSInputEventReceiver part has its own vtable; PerformInputProcessing is its slot 0, as PlayerControls'.
    if (auto* camera = RE::PlayerCamera::GetSingleton()) {
        REL::Relocation<std::uintptr_t> cameraTable{*reinterpret_cast<std::uintptr_t*>(static_cast<RE::BSInputEventReceiver*>(camera))};
        WriteVfunc(cameraTable, 0, originalCameraInput, &CameraInput);
        // ThirdPersonState's vtable (id 728085 in both id spaces; slot 0x15 HandleLookInput on OG and AE).
        REL::Relocation<std::uintptr_t> thirdTable{RE::VTABLE::ThirdPersonState[0]};
        WriteVfunc(thirdTable, 0x15, originalLookInput, &LookInput);
        WriteVfunc(thirdTable, 0x0B, originalStateUpdate, &StateUpdate);
        // FirstPersonState's vtable (id 246953 in both id spaces; slots 0x0B Update and 0x0C GetRotation on OG and AE).
        REL::Relocation<std::uintptr_t> firstTable{RE::VTABLE::FirstPersonState[0]};
        WriteVfunc(firstTable, 0x0B, originalFirstUpdate, &FirstUpdate);
        WriteVfunc(firstTable, 0x0C, originalFirstRotation, &FirstRotation);
    } else {
        spdlog::error("vehicles: no PlayerCamera; FO4's own view switch, zoom and chase camera placement stay on while driving");
    }
    // TESForm::Activate (0x40) and TESBoundObject::GetActivateText (0x60), TESFurniture's on OG and AE.
    REL::Relocation<std::uintptr_t> furnitureTable{RE::VTABLE::TESFurniture[0]};
    WriteVfunc(furnitureTable, 0x40, originalActivate, &Activate);
    WriteVfunc(furnitureTable, 0x60, originalActivateText, &ActivateText);
    REL::Relocation<std::uintptr_t> activatorTable{RE::VTABLE::TESObjectACTI[0]};
    // write_vfunc publishes the slot before it returns the original.
    const auto* activatorSlots = reinterpret_cast<const std::uintptr_t*>(activatorTable.address());
    originalActivator = reinterpret_cast<ActivatorFn>(activatorSlots[0x40]);
    originalActivatorText = reinterpret_cast<ActivatorTextFn>(activatorSlots[0x60]);
    activatorTable.write_vfunc(0x40, &Activator);
    activatorTable.write_vfunc(0x60, &ActivatorText);
    REL::Relocation<std::uintptr_t> doorTable{RE::VTABLE::TESObjectDOOR[0]};
    // write_vfunc publishes the slot before it returns the original.
    originalDoor = reinterpret_cast<DoorFn>(reinterpret_cast<const std::uintptr_t*>(doorTable.address())[0x40]);
    doorTable.write_vfunc(0x40, &ExitDoor);
    // PlayerCharacter::UpdateActor3DPosition (0x12A on OG and AE).
    REL::Relocation<std::uintptr_t> playerTable{RE::VTABLE::PlayerCharacter[0]};
    WriteVfunc(playerTable, 0x12A, originalPlace3D, &Place3D);
    // SpecificItemCollector's vtable (id 336946 in both id spaces): addHit is slot 3 on OG and AE
    // (CommonLib's hknp collector headers leave out hkBaseObject's second slot).
    REL::Relocation<std::uintptr_t> collectorTable{RE::VTABLE::SpecificItemCollector[0]};
    WriteVfunc(collectorTable, 3, originalAddHit, &AddHit);
    REL::Relocation<std::uintptr_t> projectileTable{RE::VTABLE::ProjectileLOSCollector[0]};
    WriteVfunc(projectileTable, 3, originalProjectileAddHit, &ProjectileAddHit);
    static LoadSink sink;
    loaded->RegisterSink(&sink);
    pose::Install();
    if (!fusionframework::hooks::Install(fusionframework::hooks::Hook{ids::ClothSetTargetLod, reinterpret_cast<void*>(&SetClothLod),
            reinterpret_cast<void**>(&originalSetClothLod)}, "vehicles: riders' hair"))
        spdlog::error("vehicles: riders' hair stays still");
    if (!fusionframework::hooks::Install(fusionframework::hooks::Hook{ids::OpenContainerMenu, reinterpret_cast<void*>(&OpenContainerMenu),
                                             reinterpret_cast<void**>(&originalOpenContainerMenu)},
            "vehicles: NPC trunks"))
        spdlog::error("vehicles: an NPC's intact vehicle can be looted");
    if (!fusionframework::hooks::Install(fusionframework::hooks::Hook{ids::AutoDoorCallback, reinterpret_cast<void*>(&AutoDoor),
                                             reinterpret_cast<void**>(&originalAutoDoor)},
            "vehicles: automatic doors"))
        spdlog::error("vehicles: driving into an automatic load door never finishes loading");
    if (!fusionframework::hooks::Install(fusionframework::hooks::Hook{ids::CheckInBorderRegion, reinterpret_cast<void*>(&InBorder),
                                             reinterpret_cast<void**>(&originalInBorder)},
            "vehicles: ships past the border") ||
        !fusionframework::hooks::Install(fusionframework::hooks::Hook{ids::ReturnToLastKnownGoodPosition, reinterpret_cast<void*>(&ReturnInside),
                                             reinterpret_cast<void**>(&originalReturnInside)},
            "vehicles: out of ships past the border"))
        spdlog::error("vehicles: nobody can leave the home of a ship past the world's border");
    if (healthOn && !fusionframework::hooks::Install(fusionframework::hooks::Hook{ids::StoreObjectDamageHelper, reinterpret_cast<void*>(&StoreObjectDamage),
                                                         reinterpret_cast<void**>(&originalStoreObjectDamage)},
                        "vehicles: engine collision damage"))
        spdlog::error("vehicles: vehicles also take the engine's collision damage (about 100 a hard contact)");
    if (healthOn && !fusionframework::hooks::Install(fusionframework::hooks::Hook{ids::DestructibleDamageObject, reinterpret_cast<void*>(&DestructibleDamage),
                                                         reinterpret_cast<void**>(&originalDestructibleDamage)},
                        "vehicles: god mode damage"))
        spdlog::error("vehicles: vehicles take damage in god mode");
    if (const std::array resist{fusionframework::hooks::Hook{ids::ResistDamageObject, reinterpret_cast<void*>(&ResistDamage), reinterpret_cast<void**>(&originalResistDamage)},
            fusionframework::hooks::Hook{ids::ExplosionProcessTargets, reinterpret_cast<void*>(&ProcessTargets), reinterpret_cast<void**>(&originalProcessTargets)},
            fusionframework::hooks::Hook{ids::ActorObjectHit, reinterpret_cast<void*>(&ObjectHit), reinterpret_cast<void**>(&originalObjectHit)}};
        healthOn && !fusionframework::hooks::Install(resist, "vehicles: damage resistances"))
        spdlog::error("vehicles: vehicles take every kind of damage alike");
    if (healthOn && settings.absorb) {
        if (!fusionframework::hooks::Install(fusionframework::hooks::Hook{ids::DoDamage, reinterpret_cast<void*>(&DoDamage), reinterpret_cast<void**>(&originalDoDamage)},
                                             "vehicles: riders' damage"))
            spdlog::error("vehicles: riders take their own damage; vehicles do not shield them");
        else if (!fusionframework::hooks::Install(fusionframework::hooks::Hook{ids::ActorModActorValue, reinterpret_cast<void*>(&ModActorValue), reinterpret_cast<void**>(&originalModActorValue)},
                                                  "vehicles: riders' limb damage"))
            spdlog::error("vehicles: riders' limbs are damaged through an enclosed hull");
    }
    if (const std::array melee{fusionframework::hooks::Hook{ids::MeleeDistanceSquared, reinterpret_cast<void*>(&MeleeDistance), reinterpret_cast<void**>(&originalMeleeDistance)},
            fusionframework::hooks::Hook{ids::MovementLOS, reinterpret_cast<void*>(&MovementLos), reinterpret_cast<void**>(&originalMovementLos)}};
        !fusionframework::hooks::Install(melee, "vehicles: melee at the hull"))
        spdlog::error("vehicles: melee enemies cannot reach riders inside a vehicle");
    if (const std::array seated{fusionframework::hooks::Hook{ids::InCanUseForCombatFurniture, reinterpret_cast<void*>(&InCombatFurniture),
                                    reinterpret_cast<void**>(&originalInCombatFurniture)},
            fusionframework::hooks::Hook{ids::CanKnockDown, reinterpret_cast<void*>(&CanKnockDown), reinterpret_cast<void**>(&originalCanKnockDown)}};
        !fusionframework::hooks::Install(seated, "vehicles: riders stay seated"))
        spdlog::error("vehicles: hits and knockdowns can put riders out of a vehicle");
    if (!fusionframework::hooks::Install(fusionframework::hooks::Hook{ids::NavMeshMovementMove, reinterpret_cast<void*>(&NavmeshMove),
                                             reinterpret_cast<void**>(&originalNavmeshMove)},
            "vehicles: far riders keep their seats"))
        spdlog::error("vehicles: riders far from the camera are put on the road under their seats");
    if (!fusionframework::hooks::Install(fusionframework::hooks::Hook{ids::UpdateFreeCamera, reinterpret_cast<void*>(&FreeCameraUpdate),
                                             reinterpret_cast<void**>(&originalFreeCameraUpdate)},
            "vehicles: NPC drivers in the free camera"))
        spdlog::error("vehicles: NPC drivers lose their vehicles while the free camera is on");
    // Ahead of the framework's bow stagger scope, which only runs once every filter let the stagger through.
    fusionframework::actors::AddStaggerFilter(100, &Stagger);
    if (!fusionframework::actors::Install()) spdlog::error("vehicles: staggers can put riders out of a vehicle");
    if (!fusionframework::hooks::Install(fusionframework::hooks::Hook{ids::IsInFurnitureMode, reinterpret_cast<void*>(&FurnitureMode),
                                             reinterpret_cast<void**>(&originalFurnitureMode)},
            "vehicles: submarine drivers stay dry"))
        spdlog::error("vehicles: a submarine's driver swims and drowns under water");
    if (!fusionframework::hooks::Install(fusionframework::hooks::Hook{ids::CollideAndFadeOutActor, reinterpret_cast<void*>(&CollideAndFadeOut),
                                             reinterpret_cast<void**>(&originalCollideAndFadeOut)},
            "vehicles: rider not faded by the camera"))
        spdlog::error("vehicles: the chase camera fades the rider out when something comes between them");
    if (!InstallArmorExit()) spdlog::error("vehicles: nobody can get out of power armor on the airship's decks");
    if (!fusionframework::worldlimits::AddWarpExemption(&SpareAircraft))
        spdlog::warn("vehicles: this Fusion Framework cannot spare aircraft from the loaded-area ceiling; update it, or a plane or rotor high over the land is returned to the ground");
    if (!fusionframework::hooks::Install(fusionframework::hooks::Hook{ids::UpdateHighSpeedLoadingFlag, reinterpret_cast<void*>(&UpdateHighSpeedLoading),
                                             reinterpret_cast<void**>(&originalHighSpeedLoading)},
            "vehicles: high-speed loading"))
        spdlog::error("vehicles: no high-speed loading; fast drives leave the loaded cells behind");
    if (!fusionframework::hooks::Install(fusionframework::hooks::Hook{ids::GetDesiredDegradeLevel, reinterpret_cast<void*>(&DesiredDegradeLevel),
                                             reinterpret_cast<void**>(&originalDegradeLevel)},
            "vehicles: textures while fast"))
        spdlog::error("vehicles: textures go to their lowest level during fast loading");
    if (!fusionframework::hooks::Install(fusionframework::hooks::Hook{ids::SpawnMuzzleFlash, reinterpret_cast<void*>(&SpawnMuzzleFlash),
                                             reinterpret_cast<void**>(&originalSpawnMuzzleFlash)},
            "vehicles: muzzle flashes at the guns"))
        spdlog::error("vehicles: a vehicle's shots also flash at the player");
    if (!fusionframework::hooks::Install(fusionframework::hooks::Hook{RE::ID::Main::DrawWorld_And_UI, reinterpret_cast<void*>(&Draw),
                                             reinterpret_cast<void**>(&originalDraw)},
            "vehicles: motion vectors"))
        spdlog::error("vehicles: TAA smears the moving vehicle's wheels, steering and turrets, and all of a two-wheeler");
    ui::Register(FUSIONUI_HudElements());
    garage::Install();
    garage::AddMenuEntry({.label = i18n::Text("Reset vehicle"),
        .shown = [](RE::TESObjectREFR& vehicle) { return ResetWay(vehicle) != ParkedReset::kNone; },
        .chosen = &ResetParked});
    garage::AddMenuEntry({.label = i18n::Text("Scrap vehicle"), .shown = &MayScrap, .chosen = &AskScrap});
    garage::AddMenuEntry({.label = i18n::Text("Follow me"), .shown = [](RE::TESObjectREFR& vehicle) { return MayFollow(vehicle) && !Follows(vehicle); },
        .chosen = [](RE::TESObjectREFR& vehicle) { StartFollow(vehicle, true); }});
    garage::AddMenuEntry({.label = i18n::Text("Stop following"), .shown = &Follows, .chosen = [](RE::TESObjectREFR&) { StopFollow(); }});
    garage::AddMenuEntry({.label = i18n::Text("Send to the Airship"),
        .shown = [](RE::TESObjectREFR& vehicle) { return IsAway(HomeShip(), vehicle); },
        .chosen = [](RE::TESObjectREFR& vehicle) {
            const auto why = DockRefusal(HomeShip(), vehicle);
            const auto name = garage::DisplayName(vehicle);
            if (HangInDock(HomeShip(), vehicle)) Notify(i18n::Format("{} is docked at the Airship.", name).c_str());
            else Notify(i18n::Format("{} cannot dock at the Airship: {}.", name, dock::RefusalText(why)).c_str());
        }});
    garage::AddMenuEntry({.label = i18n::Text("Send to the Pocket Carrier"),
        .shown = [](RE::TESObjectREFR& vehicle) { return IsAway(PocketCarrier(), vehicle); },
        .chosen = [](RE::TESObjectREFR& vehicle) {
            auto* ship = PocketCarrier();
            const auto why = DockRefusal(ship, vehicle);
            const auto name = garage::DisplayName(vehicle);
            if (HangInDock(ship, vehicle)) Notify(i18n::Format("{} is docked at the Pocket Carrier.", name).c_str());
            else Notify(i18n::Format("{} cannot dock at the Pocket Carrier: {}.", name, dock::RefusalText(why)).c_str());
        }});
    garage::AddMenuEntry({.label = i18n::Text("Send to the Aircraft Carrier"),
        .shown = [](RE::TESObjectREFR& vehicle) { return IsAway(OwnCarrier(), vehicle); },
        .chosen = [](RE::TESObjectREFR& vehicle) {
            auto* carrier = OwnCarrier();
            const auto why = DockRefusal(carrier, vehicle);
            const auto name = garage::DisplayName(vehicle);
            if (HangInDock(carrier, vehicle)) Notify(i18n::Format("{} is docked at {}.", name, garage::DisplayName(*carrier)).c_str());
            else Notify(i18n::Format("{} cannot dock there: {}.", name, dock::RefusalText(why)).c_str());
        }});
    garage::AddMenuEntry({.label = i18n::Text("Lower or raise the ramps"),
        .shown = [](RE::TESObjectREFR& vehicle) { return ConfigOf(&vehicle) && HasRamps(*ConfigOf(&vehicle)) && !Destroyed(vehicle) && !vehicle.IsDeleted() && !vehicle.IsDisabled(); },
        .chosen = &ToggleRamps});
    garage::AddMenuEntry({.label = i18n::Text("Park on the trailer"),
        .shown = [](RE::TESObjectREFR& vehicle) { return CarrierFor(vehicle) != nullptr; },
        .chosen = [](RE::TESObjectREFR& vehicle) { if (auto* truck = CarrierFor(vehicle)) LoadOnto(*truck, vehicle); }});
    garage::AddMenuEntry({.label = i18n::Text("Load the trailer"),
        .shown = [](RE::TESObjectREFR& truck) { return LoadFor(truck) != nullptr; },
        .chosen = [](RE::TESObjectREFR& truck) { if (auto* vehicle = LoadFor(truck)) LoadOnto(truck, *vehicle); }});
    garage::AddMenuEntry({.label = i18n::Text("Unload the trailer"),
        .shown = [](RE::TESObjectREFR& ref) { return IsTrailered(ref) || LoadOf(ref); },
        // Its load may have left the trailer since the menu opened.
        .chosen = [](RE::TESObjectREFR& ref) { if (auto* load = IsTrailered(ref) ? &ref : LoadOf(ref)) UnloadTrailer(*load); }});
    garage::AddMenuEntry({.label = i18n::Text("Go inside"), .shown = &MayGoInside, .chosen = &GoInside});
    garage::AddMenuEntry({.label = i18n::Text("Go up to the Launch Deck"), .shown = [](RE::TESObjectREFR& ship) { return MayChangeDeck(ship, true); },
        .chosen = [](RE::TESObjectREFR& ship) { ChangeDeck(ship, true); }});
    garage::AddMenuEntry({.label = i18n::Text("Go down from the Launch Deck"), .shown = [](RE::TESObjectREFR& ship) { return MayChangeDeck(ship, false); },
        .chosen = [](RE::TESObjectREFR& ship) { ChangeDeck(ship, false); }});
    garage::AddMenuEntry({.label = i18n::Text("Plan route"),
        .shown = [](RE::TESObjectREFR& vehicle) {
            const auto* config = ConfigOf(&vehicle);
            const bool parked = !(drive && drive->handle == vehicle.GetHandle()) && !NpcDriven(vehicle);
            return config && gunner::OffersRoute(config->airship.has_value(), RoutedRotor(*config),
                parked && HeightAboveGround(vehicle, ToVec(vehicle.data.location)) <= plane::kAloft, Destroyed(vehicle), maplink::Installed());
        },
        .chosen = &PlanRoute});
    garage::AddMenuEntry({.label = i18n::Text("Return to dock"),
        .shown = [](RE::TESObjectREFR& vehicle) { return DockTower(vehicle) != nullptr; },
        .chosen = &ReturnToDock});
    garage::AddMenuEntry({.label = i18n::Text("Cancel route"),
        .shown = [](RE::TESObjectREFR& vehicle) { return voyage && voyage->ship == vehicle.GetFormID(); },
        .chosen = [](RE::TESObjectREFR& vehicle) { EndVoyage(i18n::Format("{}'s route is cancelled.", garage::DisplayName(vehicle))); }});
    static MenuSink menus;
    if (auto* ui = RE::UI::GetSingleton()) ui->RegisterSink<RE::MenuOpenCloseEvent>(&menus);
    static DeathSink deaths;

    if (auto* source = RE::TESDeathEvent::GetEventSource()) source->RegisterSink(&deaths);
    static HitSink hits;
    if (auto* source = RE::TESHitEvent::GetEventSource()) source->RegisterSink(&hits);


}

void Park()
{
    ParkCoasting();
    ParkNpcDrives();
    ParkFollower();
    StandLifted();
    if (!drive) return;
    for (auto& rider : drive->passengers)
        if (const auto actor = ActorOf(rider.actor)) PutGunAway(rider, *actor);
    if (drive->mine) StopFireLoop(*drive->mine);
    // The hook keeps its vehicle.
    auto held = lifted;
    Unbuild(*drive);
    lifted = std::move(held);
    // A save must not keep the aim FOV, slowed time or the open-ended thruster effects, which nothing tracks after a load.
    SetAiming(*drive, false);
    RestoreFov(*drive);
    SetSlowMotion(*drive, false);
    EndEffects(drive->boostEffects);
    drive->boostShown = drive->verticalShown = false;
}

void Reset()
{
    PackParachute();
    ClearTrip();
    ParkCoasting();
    End();
    // A same-cell reload can reuse the folded 3D as the next mooring's rest pose.
    for (auto& m : moorings) PutPartsBack(m);
    restrictLayer.reset();
    EndNpcDrives();
    EndFollow(false);
    vats::ResetParts();
    armor::Reset();
    drink::Reset();
    mods::ResetModels();
    {
        const std::lock_guard lock(ridersMutex);
        hostileHulls.clear();
        playerHull = 0;
        riders.clear();
    }
    {
        const std::lock_guard lock(shieldsMutex);
        shields.clear();
    }
    if (mounting) {
        if (auto* camera = RE::PlayerCamera::GetSingleton(); camera && mounting->armsFov) camera->firstPersonFOV = *mounting->armsFov;
        mounting.reset();
        HoldStill(false);
        pose::Clear();
    }
    steppedOn = false;
    // The loaded game attaches its cells anew, with their grass.
    if (fastLoading.exchange(false)) {
        if (auto* player = RE::PlayerCharacter::GetSingleton()) player->useHighSpeedLoading = false;
    }
    scenery.waiting.clear();
    missingModels.clear();
    marks::Clear();
    std::ranges::for_each(missiles, DropBody);
    missiles.clear();
    ForgetFalls();
    loafing.clear();
    loafScan = 0;
    lifted.clear();
    trailers.clear();
    trailerFailed.clear();
    trailerScan = 0;
}

fusionframework::cosave::Handler LightsCoSave() { return {.save = SaveLights, .load = LoadLights, .revert = RevertLights}; }

fusionframework::cosave::Handler VoyageCoSave() { return {.save = SaveVoyage, .load = LoadVoyage, .revert = RevertVoyage}; }

fusionframework::cosave::Handler AirshipCoSave() { return {.save = SaveAirship, .load = LoadAirship, .revert = RevertAirship}; }

fusionframework::cosave::Handler GangCoSave() { return {.save = SaveGang, .load = LoadGang, .revert = RevertGang}; }
fusionframework::cosave::Handler TeamOrdersCoSave() { return {.save = SaveOrders, .load = LoadOrders, .revert = RevertOrders}; }
fusionframework::cosave::Handler TraderCoSave() { return {.save = SaveTrader, .load = LoadTrader, .revert = RevertTrader}; }

fusionframework::cosave::Handler InsideCoSave() { return {.save = SaveInside, .load = LoadInside, .revert = RevertInside}; }

fusionframework::cosave::Handler FollowCoSave() { return {.save = SaveFollow, .load = LoadFollow, .revert = RevertFollow}; }

void SetFollowVoice(bool on) { followVoice = on; }

fusionframework::cosave::Handler FerriesCoSave() { return {.save = SaveFerries, .load = LoadFerries, .revert = RevertFerries}; }

fusionframework::cosave::Handler TowsCoSave() { return {.save = SaveTows, .load = LoadTows, .revert = RevertTows}; }

fusionframework::cosave::Handler MooringsCoSave() { return {.save = SaveMoorings, .load = LoadMoorings, .revert = RevertMoorings}; }

RE::TESObjectREFR* HomeTravelMarker(const RE::TESObjectREFR& vehicle)
{
    for (const auto& ship : shipHomes)
        if (ship.marked && ship.marked->ship == vehicle.GetFormID()) return RE::TESForm::GetFormByID<RE::TESObjectREFR>(ship.marker);
    return HomeShip() == &vehicle ? HomeRef(kHomeMarker) : nullptr;
}

std::vector<std::string> FleetCrew(const RE::TESObjectREFR& vehicle)
{
    std::vector<std::string> names;
    const auto add = [&](RE::Actor* actor) {
        if (!actor || actor == RE::PlayerCharacter::GetSingleton() || actor->IsDead(false)) return;
        if (const auto* name = actor->GetDisplayFullName(); name && *name) names.emplace_back(name);
    };
    const auto aboard = [&](const Drive& d) {
        for (const auto& actor : CompanionsAboard(d)) add(actor.get());
    };
    if (drive && drive->handle.get().get() == &vehicle) aboard(*drive);
    for (const auto& n : npcDrives)
        if (n.d.handle.get().get() == &vehicle) {
            add(ActorOf(n.rider).get());
            aboard(n.d);
        }
    if (voyage && voyage->ship == vehicle.GetFormID())
        for (const auto id : voyage->crew) add(RE::TESForm::GetFormByID<RE::Actor>(id));
    return names;
}

const Config* VehicleConfig(const RE::TESObjectREFR& ref) { return ConfigOf(&ref); }

const Config* VehicleConfig(const RE::TESForm& base)
{
    const auto found = configs.find(&base);
    return found == configs.end() ? nullptr : &found->second;
}

RE::TESObjectREFR* AimedEnemyVehicle()
{
    if (!healthOn || npcDrives.empty()) return nullptr;
    auto* camera = RE::PlayerCamera::GetSingleton();
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* cell = player ? player->GetParentCell() : nullptr;
    auto* world = cell ? cell->GetbhkWorld() : nullptr;
    auto* np = world ? world->m_worldNP.get() : nullptr;
    if (!np || !camera || !camera->cameraRoot) return nullptr;
    const auto& view = camera->cameraRoot->world;
    Vec3 from = ToVec(view.translate);
    const Vec3 look = FromNi(view.rotate).c1, to = from + look * kChaseRange;
    const auto* own = RiddenBy(*player);
    for (int i = 0; i < 8; ++i) {
        std::uint32_t body = 0;
        const auto hit = PickOn(*cell, from, to, kWreckLayers, &body);
        if (!hit) return nullptr;
        auto* ref = FindBodyIdRef(np, body);
        if (!ref || ref != own) return ref && HostileHull(ref->GetFormID()) ? ref : nullptr;
        from = *hit + look;
    }
    return nullptr;
}

RE::TESObjectREFR* AimedVehicle(Vec3 eye, Vec3 look)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player || drive) return nullptr;
    for (const auto& [handle, aloft] : parkedNear) {
        const auto ref = handle.get();
        const auto* base = ref ? ref->GetObjectReference() : nullptr;
        if (!base) continue;
        const Vec3 at = ToVec(ref->data.location), feet = ToVec(player->data.location);
        const Basis rotation = RefRotation(ToVec(ref->data.angle));
        const Box box = BoundsOf(*base);
        const auto enters = RayEnters(box, rotation.ApplyInverse(eye - at), rotation.ApplyInverse(look));
        if (!enters) continue;
        // A ferry's bounds are round everyone on its deck.
        if (!FerryConfig(*ref) && (feet - at).Length() < kInsideReach && BoxDistance(box, rotation.ApplyInverse(feet - at)) <= 0.0F) return ref.get();
        if (aloft && *enters > 0 && *enters < kAloftReach && !gunfire::Pick(ref->GetParentCell(), eye, eye + look * *enters, false)) return ref.get();
    }
    return nullptr;
}

bool IsShipyard(const RE::TESObjectREFR& ref)
{
    static const auto* const base = fusionframework::forms::LookupForm<RE::TESObjectACTI>(kShipyard, "B21_Vehicles.esp");
    return base && ref.GetObjectReference() == base;
}

RE::TESObjectREFR* ShipyardShip(RE::TESObjectREFR& ref)
{
    if (IsShipyard(ref)) return HomeShip();
    const auto* config = ConfigOf(&ref);
    const bool runway = config && config->airship && std::ranges::any_of(config->airship->docks, &Dock::launch);
    return config && (runway || IsCarrier(*config) || dock::HasDavits(*config)) && !ref.IsDeleted() && !ref.IsDisabled() && !Destroyed(ref) && owned::Owns(ref) ? &ref : nullptr;
}

RE::TESObjectREFR* OwnCarrier()
{
    for (const auto id : owned::Ids())
        if (auto* ref = RE::TESForm::GetFormByID<RE::TESObjectREFR>(id); ref && ShipyardShip(*ref) == ref && IsCarrier(*ConfigOf(ref))) return ref;
    return nullptr;
}

namespace {
// The free docks of `ship` that take a `vehicle` of `docking`'s kind; `self` is the one brought there, if it is one.
std::vector<std::uint8_t> FreeBays(const RE::TESObjectREFR& ship, const Docking& docking, const RE::TESBoundObject* vehicle = nullptr, const RE::TESObjectREFR* self = nullptr)
{
    std::vector<std::uint8_t> out;
    const auto docks = dock::DocksOf(*ConfigOf(&ship));
    for (std::size_t i = 0; i < docks.size(); ++i)
        if (dock::Takes(docks[i], docking) && !DockTaken(ship, i, vehicle, self)) out.push_back(static_cast<std::uint8_t>(i));
    // Leave the most runway ahead of a plane. Keep the actual indices stable for existing moorings.
    if (const auto* config = vehicle ? VehicleConfig(*vehicle) : nullptr; config && config->plane)
        std::ranges::stable_sort(out, {}, [&](auto i) {
            return std::pair{!docks[i].launch, docks[i].launch ? docks[i].at.at.y : 0.0F};
        });
    return out;
}
}

Bays DockBays(const RE::TESObjectREFR* ship)
{
    if (!ship) return {};
    const auto& config = *ConfigOf(ship);
    return {FreeBays(*ship, {.davit = dock::HasDavits(config)}).size(), static_cast<std::size_t>(std::ranges::count(dock::DocksOf(config), false, &Dock::roof))};
}

std::vector<RE::TESFurniture*> DockBuilds(const RE::TESObjectREFR* ship)
{
    std::vector<RE::TESFurniture*> out;
    if (!ship) return out;
    const bool davit = dock::HasDavits(*ConfigOf(ship));
    for (const auto& [base, config] : configs)
        if (config.buildable && config.dock && config.dock->davit == davit && (davit || !config.dockBuild.empty()))
            if (auto* furniture = RE::TESForm::GetFormByID<RE::TESFurniture>(base->GetFormID())) out.push_back(furniture);
    // By the name the terminal lists (Repair.cpp BuildName), case aside; ties by form id.
    const auto key = [](const RE::TESFurniture* f) {
        const auto* config = VehicleConfig(*f);
        const char* own = f->GetFullName();
        auto name = i18n::Text(config && !config->dockBuildName.empty() ? config->dockBuildName : own ? own : "");
        std::ranges::transform(name, name.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return std::pair{name, f->GetFormID()};
    };
    std::ranges::sort(out, {}, key);
    return out;
}

RE::TESObjectREFR* BuildDocked(RE::TESObjectREFR* ship, RE::TESFurniture& vehicle)
{
    auto* data = RE::TESDataHandler::GetSingleton();
    auto* cell = ship ? ship->GetParentCell() : nullptr;
    const auto* config = VehicleConfig(vehicle);
    if (!data || !cell || cell->IsInterior() || !cell->worldSpace || !config || !config->dock) return nullptr;
    const auto bays = FreeBays(*ship, *config->dock, &vehicle);
    if (bays.empty()) return nullptr;
    const auto& spot = dock::DocksOf(*ConfigOf(ship))[bays.front()];
    const Vec3 at = ToVec(ship->data.location) + RotateZ(-ship->data.angle.z).Apply(dock::Place(spot, *config->dock, dock::kDocked));
    RE::NEW_REFR_DATA create;
    create.location = ToNi(at);
    create.direction = {0.0F, 0.0F, ship->data.angle.z + dock::HeadingOf(spot, *config->dock)};
    create.object = &vehicle;
    create.world = cell->worldSpace;
    create.forcePersist = true;
    const auto placed = data->CreateReferenceAtLocation(create).get();
    if (!placed) return nullptr;
    moorings.push_back({.ship = ship->GetFormID(), .vehicle = placed->GetFormID(), .dock = bays.front(), .grid = ExteriorCell(at)});
    owned::Drive(*placed);
    spdlog::info("vehicles: built {} {:08X} in bay {} of {:08X}", config->editorId, placed->GetFormID(), bays.front(), ship->GetFormID());
    return placed.get();
}

namespace {
// The first free dock of `ship` for `vehicle`, with the height its path needs.
std::optional<std::uint8_t> OpenDock(RE::TESObjectREFR& ship, const RE::TESObjectREFR& vehicle)
{
    const auto& docking = *ConfigOf(&vehicle)->dock;
    for (const auto bay : FreeBays(ship, docking, vehicle.GetObjectReference(), &vehicle))
        if (docking.davit || RoomUnder(ship, dock::DocksOf(*ConfigOf(&ship))[bay], docking)) return bay;
    return std::nullopt;
}

RE::TESWorldSpace* WorldOf(const RE::TESObjectREFR& ref)
{
    const auto* cell = ref.GetParentCell();
    return cell && !cell->IsInterior() ? cell->worldSpace : nullptr;
}

// Everything but whether a dock has room, which takes picks.
dock::Away AwayOf(const RE::TESObjectREFR* ship, RE::TESObjectREFR& vehicle)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!ship || !WorldOf(*ship) || !player || vehicle.IsDeleted() || vehicle.IsDisabled() || !owned::Owns(vehicle)) return {};
    const auto* config = ConfigOf(&vehicle);
    const bool model = !aircraftWithoutModel.contains(vehicle.GetObjectReference());
    const bool davit = dock::HasDavits(*ConfigOf(ship));
    if (davit && (!config || !config->dock || !config->dock->davit || IsLifted(vehicle) || NpcDriven(vehicle))) return {};
    return {.aircraft = davit || !model || (config && dock::IsAircraft(*config)),
        .docked = MooringOf(vehicle) != nullptr,
        .model = model,
        .fits = config && config->dock,
        .wrecked = Destroyed(vehicle),
        .ridden = (drive && drive->handle == vehicle.GetHandle()) || SeatedVehicle(*player).get() == &vehicle,
        .freeDocks = config && config->dock ? FreeBays(*ship, *config->dock, vehicle.GetObjectReference(), &vehicle).size() : 0};
}
}

bool IsAway(const RE::TESObjectREFR* ship, RE::TESObjectREFR& vehicle) { return dock::RefusalOf(AwayOf(ship, vehicle)) != dock::Refusal::kNotListed; }

dock::Refusal DockRefusal(RE::TESObjectREFR* ship, RE::TESObjectREFR& vehicle)
{
    auto away = AwayOf(ship, vehicle);
    away.room = away.fits && away.freeDocks && OpenDock(*ship, vehicle);
    return dock::RefusalOf(away);
}

std::vector<RE::TESObjectREFR*> AircraftAway(const RE::TESObjectREFR* ship)
{
    std::vector<RE::TESObjectREFR*> out;
    for (const auto id : owned::Ids())
        if (auto* ref = RE::TESForm::GetFormByID<RE::TESObjectREFR>(id); ref && IsAway(ship, *ref)) out.push_back(ref);
    std::ranges::stable_sort(out, {}, [](const RE::TESObjectREFR* ref) { return garage::DisplayName(*ref); });
    return out;
}

std::string WhereFrom(const RE::TESObjectREFR* from, const RE::TESObjectREFR& vehicle)
{
    const auto* cell = vehicle.GetParentCell();
    const auto* world = WorldOf(vehicle);
    if (from && cell && from->GetParentCell() && SamePlace(*cell, *from->GetParentCell()))
        return dock::DistanceText((ToVec(vehicle.data.location) - ToVec(from->data.location)).Length(), settings::ImperialUnits());
    const char* name = world ? world->GetFullName() : cell ? cell->GetFullName() : nullptr;
    return name && *name ? name : i18n::Text("Far away");
}

bool HangInDock(RE::TESObjectREFR* to, RE::TESObjectREFR& vehicle)
{
    if (DockRefusal(to, vehicle) != dock::Refusal::kNone) return false;
    auto& ship = *to;
    const auto& docking = *ConfigOf(&vehicle)->dock;
    const auto bay = OpenDock(ship, vehicle);
    if (!bay) return false;
    const auto& spot = dock::DocksOf(*ConfigOf(&ship))[*bay];
    const HomePlace place{ship.GetFormID(), WorldOf(ship)->GetFormID(), ToVec(ship.data.location), ship.data.angle.z};
    const Spot hung{dock::Place(spot, docking, dock::kDocked), dock::HeadingOf(spot, docking)};
    spdlog::info("vehicles: {:08X} is brought from {} to bay {} of {:08X}", vehicle.GetFormID(), WhereFrom(&ship, vehicle), *bay, ship.GetFormID());
    // Its headlight is a reference of its own, which would stay behind.
    PutOut(vehicle);
    // It may have stood parked on a deck.
    Unload(vehicle);
    // First: its 3D, once loaded there, must not be set on the ground (Settle).
    moorings.push_back({.ship = ship.GetFormID(), .vehicle = vehicle.GetFormID(), .dock = *bay, .grid = ExteriorCell(OnShip(place, hung))});
    PlaceOnShip(vehicle, *WorldOf(ship), place, hung);
    return true;
}

std::vector<RE::TESObjectREFR*> AircraftDocked(const RE::TESObjectREFR* ship, bool includeLoading)
{
    std::vector<RE::TESObjectREFR*> out;
    for (const auto& m : moorings)
        if (auto* ref = RE::TESForm::GetFormByID<RE::TESObjectREFR>(m.vehicle); ref && ship && m.ship == ship->GetFormID() && m.way == 0 && (includeLoading || ref->Get3D()) && !Destroyed(*ref))
            out.push_back(ref);
    std::ranges::stable_sort(out, {}, [](const RE::TESObjectREFR* ref) { return garage::DisplayName(*ref); });
    return out;
}

bool CanBoardDocked(RE::TESObjectREFR& vehicle)
{
    const auto* m = MooringOf(vehicle);
    return m && m->way == 0 && !Destroyed(vehicle);
}

bool BoardDocked(RE::TESObjectREFR& vehicle)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player || drive || !CanBoardDocked(vehicle) || player->DoGetSitSleepState() != RE::SIT_SLEEP_STATE::kNormal) {
        Notify(i18n::Text("You cannot board it from here.").c_str());
        return false;
    }
    if (!vehicle.Get3D()) {
        Notify(i18n::Text("Still loading. Try boarding again in a moment.").c_str());
        return false;
    }
    const bool seated = SeatDriver(*player, vehicle);
    spdlog::info("vehicles: boarding {:08X} from the shipyard: {}", vehicle.GetFormID(), seated);
    if (!seated && !RE::PowerArmor::PlayerInPowerArmor()) Notify(i18n::Text("You cannot board it from here.").c_str());
    return seated;
}

bool PlayerDrives() { return drive.has_value(); }

RE::TESObjectREFR* RiddenBy(RE::Actor& actor)
{
    const auto handle = actor.GetHandle();
    if (drive && (&actor == RE::PlayerCharacter::GetSingleton() ? !drive->standing : Rides(*drive, handle))) return drive->handle.get().get();
    for (const auto& n : npcDrives)
        if (n.rider == handle || Rides(n.d, handle)) return n.d.handle.get().get();
    return nullptr;
}

// --- Workshop items ---------------------------------------------------------------------------------------------
//
// A settlement builds them (B21_Vehicles.esp C00-C04, C09, EE0-EE4 and EF0, recipes C10-C13, C16, C1B, EE5-EE9 and EF1; models
// tools/make_workshop.py). Their terminals build vehicles on them as the airship's shipyard does; an
// airship moors at a mooring tower (Berths, below).

namespace {

bool BaseIs(const RE::TESObjectREFR& ref, std::uint32_t id)
{
    const auto* base = ref.GetObjectReference();
    return base && base == fusionframework::forms::LookupForm<RE::TESForm>(id, "B21_Vehicles.esp");
}

// Asked of every reference within reach each second (NearBay): the bases are looked up once.
std::uint32_t BayKind(const RE::TESObjectREFR& ref)
{
    static constexpr std::array kinds{kHelipad, kLargeHelipad, kCarport, kPier, kMotorPool, kLongPier, kSingleCarport, kLandingStrip, kLargeGarage, kSingleGarage, kBikeRack, kPen, kCarTerminal, kHeavyTerminal, kAircraftTerminal, kBoatTerminal, kShipTerminal};
    static const auto bases = [] {
        std::array<const RE::TESForm*, kinds.size()> found{};
        for (std::size_t i = 0; i < kinds.size(); ++i)
            found[i] = fusionframework::forms::LookupForm<RE::TESForm>(kinds[i], kinds[i] == kPen ? "B21_Horses.esp" : kinds[i] == kShipTerminal ? "B21_VehiclesStarfield.esp" : "B21_Vehicles.esp");
        return found;
    }();
    const auto* base = ref.GetObjectReference();
    for (std::size_t i = 0; base && i < kinds.size(); ++i)
        if (bases[i] == base) return kinds[i];
    return 0;
}

// Whether `place` (world) is on the roof of a carport or garage (OnCarportRoof).
bool OverCarport(const Box& box, const UnstuckPlace& place)
{
    auto* tes = RE::TES::GetSingleton();
    if (!tes) return false;
    constexpr float kRoofReach = 1000.0F;  // past the large garage's bounds' corners (970)
    bool over = false;
    tes->ForEachReferenceInRange(ToNi(place.origin), FootprintReach(box) + kRoofReach, [&](RE::TESObjectREFR* ref) {
        over = over || (ref && !ref->IsDeleted() && !ref->IsDisabled() && Roofed(BayKind(*ref)) &&
                        OnCarportRoof(box, place.origin, Heading(place.axes.c1), BoundsOf(*ref->GetObjectReference()), ToVec(ref->data.location), ref->data.angle.z));
        return over ? RE::BSContainer::ForEachResult::kStop : RE::BSContainer::ForEachResult::kContinue;
    });
    return over;
}

struct Spot {
    Vec3 origin;
    float heading = 0;
};

// A bay's places in its own frame, the vehicle's bounds centred on them: BayPlaces, the helipad's middle (its deck at z 115, the large one's at 96), the near end of the
// landing strip, where its deck (z 32) meets the ramp (y 511), nose down the strip, the middle of each half of the motor
// pool between the middle and the side's barricades (x 0..487, y -718..768; its slabs' top at z 16), and the water each side of
// the pier's floating dock (x 482..750, y -51..94, its posts out to y 142 and -60), a side 12 clear of the posts: past
// the far side, bow towards the shore; past the near side, bow out, its stern clear of the jetty's end (x 379).
std::vector<Spot> Spots(std::uint32_t kind, const RE::TESBoundObject& vehicle)
{
    const Box box = BoundsOf(vehicle);
    const Vec3 centre{-0.5F * (box.min.x + box.max.x), -0.5F * (box.min.y + box.max.y), 0};
    switch (kind) {
    case kHelipad: return {{centre + Vec3{0, 0, 115}, 0}};
    case kLargeHelipad: return {{centre + Vec3{0, 0, 96}, 0}};
    case kLandingStrip: return {{{centre.x, 535 - box.min.y, 33}, 0}};
    case kMotorPool: {
        const float x = MotorPoolBay(box);
        return {{centre + Vec3{-x, 25, 16}, 0}, {centre + Vec3{x, 25, 16}, 0}};
    }
    case kPier: {
        const Spot inside{{620, 154 - box.min.x, 0}, kPi / 2}, outside{{std::max(620.0F, 400 - box.min.y), -72 + box.min.x, 0}, -kPi / 2};
        // A ferry on the first would lie up on the shore.
        if (VehicleConfig(vehicle)->boat->ferry) return {outside};
        return {inside, outside};
    }
    case kLongPier: {
        const Boat& b = *VehicleConfig(vehicle)->boat;
        return {{boat::LongPierBerth(b), b.ferry && !b.ferry->ramps.empty() ? kPi : kPi / 2}};
    }
    // A lone terminal's one place: beside it, past its right side (+X; its screen faces -Y), facing the way it does.
    case kCarTerminal:
    case kHeavyTerminal:
    case kAircraftTerminal:
    case kBoatTerminal: return {{{150 - box.min.x, centre.y, 0}, 0}};
    default: {
        std::vector<Spot> out;
        for (const Vec3 place : BayPlaces(kind)) out.push_back({centre + place, 0});
        return out;
    }
    }
}

// The first of `bay`'s places where no vehicle but `self` overlaps the new one's footprint (TakesPlace, closer
// than kBayGap) at a height that meets it, in the world. Not a circle round the place: the carport's two places are only 242 apart (play test
// 2026-12-11: one Atomic V-8 in a carport bay, "No free docking bay" for the empty other).
// kBayGap: the carport's places leave two vehicles of its full width (240) 2 apart, so under that.
// kBayGatherReach: past every catalog vehicle's half-diagonal (the Prydwen's 9190), so every overlapping origin is in range.
constexpr float kBayGap = 1.0F, kBayGatherReach = 9500.0F;

// The long pier stands wherever it was built, so its berth is free only where the water is deep enough under the hull.
std::optional<Spot> FreeSpot(const RE::TESObjectREFR& bay, const RE::TESBoundObject& vehicle, const RE::TESObjectREFR* self = nullptr)
{
    auto* tes = RE::TES::GetSingleton();
    if (!tes) return std::nullopt;
    const Box box = BoundsOf(vehicle);
    for (const auto& spot : Spots(BayKind(bay), vehicle)) {
        const Vec3 at = ToVec(bay.data.location) + RotateZ(-bay.data.angle.z).Apply(spot.origin);
        const float heading = bay.data.angle.z + spot.heading;
        bool taken = false;
        // kStop ends only one cell's walk: TES goes on to the next cell, whose references must not clear it.
        tes->ForEachReferenceInRange(ToNi(at), FootprintReach(box) + kBayGatherReach, [&](RE::TESObjectREFR* ref) {
            const auto* base = ref ? ref->GetObjectReference() : nullptr;
            taken = taken || (base && ref != self && !ref->IsDeleted() && !ref->IsDisabled() && ConfigOf(ref) &&
                              TakesPlace(box, at, heading, BoundsOf(*base), ToVec(ref->data.location), ref->data.angle.z, kBayGap));
            return taken ? RE::BSContainer::ForEachResult::kStop : RE::BSContainer::ForEachResult::kContinue;
        });
        if (taken) continue;
        if (BayKind(bay) != kLongPier) return Spot{at, heading};
        auto* cell = const_cast<RE::TESObjectREFR&>(bay).GetParentCell();
        const Boat& b = *VehicleConfig(vehicle)->boat;
        const auto water = [&](float, float) -> std::optional<float> {
            const auto surface = WaterSurface(*cell, at, kUnstuckDepth, kUnstuckDepth);
            return surface ? std::optional(*surface - at.z) : std::nullopt;
        };
        if (!cell) return std::nullopt;
        if (const auto afloat = boat::ChooseWaterNear(boat::HullBox(b), b, water, GroundUnder(cell, at, RotateZ(-heading)), [](Vec3) { return true; }, {Vec3{}}))
            return Spot{at + *afloat, heading};
    }
    return std::nullopt;
}

// A lone terminal builds near itself, not on a fixed spot that may be on land: a boat on the
// nearest water deep and clear enough for it (boat::ChooseWaterNear, out to kLoneWaterReach), the rest on the nearest
// clear, level, dry ground round the terminal (ChooseOpenGround, BoxClear), an aircraft level only where its gear
// stands (LevelFootprint). Facing the way the terminal does.
constexpr float kLoneWaterReach = 3000.0F;

bool IsLoneTerminal(std::uint32_t kind) { return BayOf(kind) != kind; }

bool Dives(const RE::TESFurniture& vehicle)
{
    const auto* config = VehicleConfig(vehicle);
    return config && config->boat && config->boat->dive;
}

// A new submarine's water round `terminal` (DeepWater). The menu asks every frame, and the search is
// thousands of picks, so an answer stands for kKeepSeconds.
std::optional<Spot> SubmarineWater(const RE::TESObjectREFR& terminal, const RE::TESFurniture& vehicle, RE::TESObjectCELL& cell)
{
    using Clock = std::chrono::steady_clock;
    constexpr std::chrono::seconds kKeepSeconds{10};
    struct Answer {
        std::uint32_t terminal = 0;
        Clock::time_point at;
        std::optional<Spot> spot;
    };
    static std::unordered_map<std::uint32_t, Answer> answers;
    auto& answer = answers[vehicle.GetFormID()];
    if (&terminal != RE::PlayerCharacter::GetSingleton() && answer.terminal == terminal.GetFormID() && Clock::now() - answer.at < kKeepSeconds) return answer.spot;
    answer = {terminal.GetFormID(), Clock::now(), std::nullopt};
    const Vec3 origin = ToVec(terminal.data.location);
    if (const auto deep = DeepWater(cell, *VehicleConfig(vehicle), BoundsOf(vehicle), origin, terminal.data.angle.z, nullptr)) {
        answer.spot = Spot{deep->at, deep->heading};
        spdlog::info("vehicles: {:08X} has water for {} at {:.0f} {:.0f}", terminal.GetFormID(), VehicleConfig(vehicle)->editorId, deep->at.x, deep->at.y);
    }
    return answer.spot;
}

std::optional<Spot> NearTerminal(const RE::TESObjectREFR& terminal, const RE::TESFurniture& vehicle)
{
    auto* cell = const_cast<RE::TESObjectREFR&>(terminal).GetParentCell();
    const auto* config = VehicleConfig(vehicle);
    if (!cell || !config) return std::nullopt;
    if (Dives(vehicle)) return SubmarineWater(terminal, vehicle, *cell);
    Box box = BoundsOf(vehicle);
    const Vec3 origin = ToVec(terminal.data.location);
    const float heading = terminal.data.angle.z;
    const Basis yaw = RotateZ(-heading);
    const auto world = [&](Vec3 p) { return origin + yaw.Apply(p); };
    if (config->boat) {
        auto place = NearestWater(*cell, box, *config->boat, origin, yaw, kLoneWaterReach);
        // A carrier that does not fit bow out to sea lies along the shore.
        const bool along = !place && IsCarrier(*config);
        if (along) place = NearestWater(*cell, box, *config->boat, origin, RotateZ(-heading - kPi / 2), kLoneWaterReach);
        static std::set<std::uint64_t> logged;  // the menu asks every frame: once a terminal and vehicle
        if (place && logged.insert(std::uint64_t{terminal.GetFormID()} << 32 | vehicle.GetFormID()).second) {
            std::uint32_t body = 0xFFFF'FFFF;
            const Vec3 at = *place;
            const auto surface = WaterSurface(*cell, at, kUnstuckDepth, kUnstuckDepth, &body);
            LogWater(std::format("lone boat spot for {} by {:08X}", config->editorId, terminal.GetFormID()), *cell, at, surface.value_or(NAN), body);
        }
        return place ? std::optional(Spot{*place, along ? heading + kPi / 2 : heading}) : std::nullopt;
    }
    // Wet: water over the ground there (the world's water plane under a hill lies below it).
    int blocked = 0, wet = 0;
    const auto clear = [&](const UnstuckPlace& p) {
        const UnstuckPlace at{world(p.origin), Compose(yaw, p.axes)};
        if (!BoxClear(*cell, box, at)) return ++blocked, false;
        if (WaterSurface(*cell, at.origin, box.max.z + 1000.0F, 0.0F)) return ++wet, false;
        return true;
    };
    GroundSearch stats;
    const auto place = ChooseOpenGround(LevelFootprint(box, config->plane || config->rotor), config->spaceship ? ShipOffsets(box) : ResetOffsets(box),
        GroundUnder(cell, origin, yaw), clear, stats);
    if (!place)
        spdlog::info("vehicles: no ground near {:08X} for {}: {} spots tried, {} without ground, {} not level (steepest {:.2f}, "
                     "roughest {:.0f}), {} level but blocked, {} under water",
            terminal.GetFormID(), config->editorId, stats.tried, stats.noGround, stats.notLevel, stats.steepest, stats.roughest, blocked, wet);
    return place ? std::optional(Spot{world(place->origin), heading}) : std::nullopt;
}

// Where `bay` puts a new `vehicle`, or `self`, one that is there already. A submarine too big for the berth (every one for the short pier's) comes up in the
// nearest deep water.
std::optional<Spot> BuildSpot(const RE::TESObjectREFR& bay, const RE::TESFurniture& vehicle, const RE::TESObjectREFR* self = nullptr)
{
    const auto kind = BayKind(bay);
    if (IsTraderTruck(bay) || IsLoneTerminal(kind) || (Dives(vehicle) && kind != kLongPier)) return NearTerminal(bay, vehicle);
    const auto berth = FreeSpot(bay, vehicle, self);
    return berth || !Dives(vehicle) ? berth : NearTerminal(bay, vehicle);
}

// Where `bay` sets an owned `vehicle` it recalls (RecallRefusal): its own place if it is free, else clear ground or water near it.
std::optional<Spot> RecallSpot(const RE::TESObjectREFR& bay, const RE::TESObjectREFR& vehicle)
{
    const auto& base = *vehicle.GetObjectReference()->As<RE::TESFurniture>();
    const auto own = BuildSpot(bay, base, &vehicle);
    return own || IsLoneTerminal(BayKind(bay)) ? own : NearTerminal(bay, base);
}
}

bool IsBay(const RE::TESObjectREFR& ref) { return BayKind(ref) != 0; }

bool AtGarageWall(const RE::TESObjectREFR& ref)
{
    if (garagedoor::DoorwaysOf(BayKind(ref)).empty() || AimedPart(ref).any) return false;
    // The workshop picks what to move or scrap with the same crosshair.
    return !fusionui::fo4::menurefs::IsOpen("WorkshopMenu");
}

std::vector<RE::TESFurniture*> BayBuilds(const RE::TESObjectREFR& bay)
{
    std::vector<RE::TESFurniture*> out;
    const auto kind = BayKind(bay);
    for (const auto& [base, config] : configs)
        if (auto* furniture = RE::TESForm::GetFormByID<RE::TESFurniture>(base->GetFormID()); furniture && Lists(kind, config, BoundsOf(*furniture))) out.push_back(furniture);
    // By the name the terminal lists (Repair.cpp BuildName), case aside; ties by form id.
    const auto key = [](const RE::TESFurniture* f) {
        const auto* config = VehicleConfig(*f);
        const char* own = f->GetFullName();
        auto name = i18n::Text(config && !config->dockBuildName.empty() ? config->dockBuildName : own ? own : "");
        std::ranges::transform(name, name.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return std::pair{name, f->GetFormID()};
    };
    std::ranges::sort(out, {}, key);
    return out;
}

namespace {
// The player already has the one such vehicle they may own (catalog `one`).
bool HasTheOne(const RE::TESFurniture& vehicle)
{
    const auto* config = VehicleConfig(vehicle);
    return config && config->one && std::ranges::any_of(owned::Ids(), [&](std::uint32_t id) {
        auto* ref = RE::TESForm::GetFormByID<RE::TESObjectREFR>(id);
        // Storage and repairs return the same hull to its cabin.
        return ref && ref->GetObjectReference() == &vehicle && !ref->IsDeleted() &&
            (config->cabin || (!ref->IsDisabled() && !Destroyed(*ref)));
    });
}
}

bool BayFree(const RE::TESObjectREFR& bay, const RE::TESFurniture& vehicle)
{
    if (HasTheOne(vehicle)) return false;
    const auto kind = BayKind(bay);
    // A boat's water is searched up front so the menu says so; ground is nearly always found, and searching it for
    // every vehicle listed costs too many picks: the build says when there is none (BayFullNotice).
    return (IsLoneTerminal(kind) && kind != kBoatTerminal) || BuildSpot(bay, vehicle).has_value();
}

std::string NoRoomNearby(const RE::TESFurniture& vehicle)
{
    if (Dives(vehicle)) return i18n::Text("No water near enough is deep enough for a submarine.");
    const auto* config = VehicleConfig(vehicle);
    return i18n::Text(config && config->boat ? "No water near enough for the boat." : "No clear ground nearby to set the vehicle on.");
}

std::string PlacesFor(const RE::TESObjectREFR& vehicle) { return dock::PlacesFor(*ConfigOf(&vehicle), BoundsOf(*vehicle.GetObjectReference())); }

std::string BayFullNotice(const RE::TESObjectREFR& bay, const RE::TESFurniture& vehicle)
{
    if (HasTheOne(vehicle)) return i18n::Text("You already have one.");
    const auto kind = BayKind(bay);
    if (Dives(vehicle) || IsLoneTerminal(kind)) return NoRoomNearby(vehicle);
    if (kind == kLongPier) return i18n::Text("The pier's berth is taken, or too shallow for this boat.");
    return i18n::Text("No free docking bay");
}

namespace {
std::optional<PerkNeed> NeedOf(const std::vector<BuildPerk>& perks, int leastIntelligence)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player) return std::nullopt;
    // Each rank is a perk of its own: Blacksmith01-03, Science02-04, GunNut02, GunNut04, NuclearPhysicist01, Armorer01-03, NuclearPhysicist03
    // (BuildPerk's order), RoboticsExpert03, GunNut01, GunNut03.
    static constexpr std::array<std::pair<std::uint32_t, int>, 16> kRanks{{{0x04B253, 1}, {0x04B26A, 2}, {0x0264D8, 3}, {0x0264DA, 2}, {0x0264DB, 3}, {0x16578F, 4},
        {0x04A0DB, 2}, {0x16578E, 4}, {0x1D246F, 1}, {0x04B254, 1}, {0x04B255, 2}, {0x04B256, 3}, {0x1D2471, 3}, {0x1ACF96, 3}, {0x04A0DA, 1}, {0x04A0DC, 3}}};
    PerkNeed out;
    std::string all, missing;
    for (const auto need : perks) {
        const auto [id, rank] = kRanks[static_cast<std::size_t>(need)];
        auto* perk = fusionframework::forms::LookupForm<RE::BGSPerk>(id, "Fallout4.esm");
        if (!perk) continue;
        const char* name = perk->GetFullName();
        const auto label = i18n::Format("{} {}", name && *name ? name : "", rank);
        all += (all.empty() ? "" : ", ") + label;
        // shortcut: the player's own FO4 ranks, so a converted game's perk system that owns the chart (FusionFramework
        // PerkSystem kOwn) is not asked; ask it once FusionFramework exports a HasPerk check.
        if (GodMode() || player->GetPerkRank(perk) != 0) continue;  // god mode builds as if every rank were held
        missing += (missing.empty() ? "" : ", ") + label;
        if (!out.perk) out.perk = perk;
    }
    if (const int least = leastIntelligence; least > 0) {
        const auto& intelligence = *RE::ActorValue::GetSingleton()->intelligence;
        const auto label = i18n::Format("{} {}", RE::TESFullName::GetFullName(intelligence), least);
        all += (all.empty() ? "" : ", ") + label;
        // The base value: no chems, food or gear.
        if (!GodMode() && player->GetBaseActorValue(intelligence) < static_cast<float>(least)) missing += (missing.empty() ? "" : ", ") + label;
    }
    if (all.empty()) return std::nullopt;
    out.missing = !missing.empty();
    out.label = out.missing ? missing : all;
    return out;
}
}

std::optional<PerkNeed> BuildPerkNeed(const RE::TESFurniture& vehicle)
{
    const auto* config = VehicleConfig(vehicle);
    return config ? NeedOf(BuildPerksOf(*config), BuildIntelligence(*config)) : std::nullopt;
}

std::optional<PerkNeed> PerksNeed(const std::vector<BuildPerk>& perks) { return NeedOf(perks, 0); }

std::optional<std::size_t> BuiltPaint(const RE::TESFurniture& vehicle, std::size_t current)
{
    const auto* config = VehicleConfig(vehicle);
    return config && Builds(kCarport, *config, BoundsOf(vehicle)) ? garage::CarportPaint(config->paints, current) : std::nullopt;
}

RE::TESObjectREFR* BuildAtBay(RE::TESObjectREFR& bay, RE::TESFurniture& vehicle)
{
    auto* data = RE::TESDataHandler::GetSingleton();
    auto* cell = bay.GetParentCell();
    const auto spot = HasTheOne(vehicle) ? std::nullopt : BuildSpot(bay, vehicle);
    if (!data || !cell || !spot) return nullptr;
    RE::NEW_REFR_DATA create;
    create.location = ToNi(spot->origin);
    create.direction = {0.0F, 0.0F, spot->heading};
    create.object = &vehicle;
    create.interior = cell->IsInterior() ? cell : nullptr;
    create.world = cell->IsInterior() ? nullptr : cell->worldSpace;
    create.forcePersist = true;
    const auto placed = data->CreateReferenceAtLocation(create).get();
    if (!placed) return nullptr;
    owned::Drive(*placed);
    if (const auto worn = BuiltPaint(vehicle, garage::PaintIndex(*placed))) garage::SetPaint(*placed, *worn);
    spdlog::info("vehicles: built {:08X} {:08X} at {:08X}", vehicle.GetFormID(), placed->GetFormID(), bay.GetFormID());
    return placed.get();
}

namespace {
dock::FromBay RecallState(RE::PlayerCharacter& player, RE::TESObjectREFR& vehicle, bool listed)
{
    return {.listed = listed,
        .wrecked = Destroyed(vehicle),
        .ridden = (drive && drive->handle == vehicle.GetHandle()) || SeatedVehicle(player).get() == &vehicle || NpcDriven(vehicle),
        .docked = MooringOf(vehicle) != nullptr,
        .held = IsLifted(vehicle),
        .onFerry = CargoOf(vehicle) != nullptr && !IsTrailered(vehicle),
        .laden = Laden(vehicle)};
}

// Everything but whether there is room for it, which takes picks.
dock::FromBay RecallOf(RE::TESObjectREFR& vehicle)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player || !ConfigOf(&vehicle) || vehicle.IsDeleted() || !owned::Owns(vehicle)) return {};
    return RecallState(*player, vehicle, true);
}
}

std::vector<RE::TESObjectREFR*> Recallable()
{
    std::vector<RE::TESObjectREFR*> out;
    for (const auto id : owned::Ids())
        if (auto* ref = RE::TESForm::GetFormByID<RE::TESObjectREFR>(id); ref && RecallOf(*ref).listed) out.push_back(ref);
    std::ranges::stable_sort(out, {}, [](const RE::TESObjectREFR* ref) { return garage::DisplayName(*ref); });
    return out;
}

bool Stored(const RE::TESObjectREFR& vehicle)
{
    auto& ref = const_cast<RE::TESObjectREFR&>(vehicle);
    return ref.IsDisabled() && !ref.IsDeleted() && !garage::Reloading(vehicle) && owned::Owns(vehicle);
}

std::string StoredWhere(const RE::TESObjectREFR& vehicle)
{
    for (const auto* place = vehicle.GetCurrentLocation(); place; place = place->parentLoc)
        if (const char* name = place->GetFullName(); name && *name) return i18n::Format("Stored at {}", name);
    return i18n::Text("Stored");
}

namespace {
// Whether `vehicle` is parked at `terminal`'s garage, pad, strip or pier, however far from the item's own origin: the long pier's berth is
// 4600 out. `near` is enough for what has no place there: one by a lone terminal or a mooring tower, and a submarine, which a pier too
// small for it sets in the nearest deep water (BuildSpot).
bool ParkedAt(const RE::TESObjectREFR& terminal, const RE::TESObjectREFR& vehicle, const Config& config, bool near)
{
    const auto kind = BayKind(terminal);
    const bool placeless = !kind || IsLoneTerminal(kind);
    if (near && (placeless || (config.boat && config.boat->dive))) return true;
    return !placeless && ParkedOn(BoundsOf(*terminal.GetObjectReference()), ToVec(terminal.data.location), terminal.data.angle.z,
                             BoundsOf(*vehicle.GetObjectReference()), ToVec(vehicle.data.location), vehicle.data.angle.z, config.boat.has_value());
}

std::vector<RE::TESObjectREFR*> OwnedNear(const RE::TESObjectREFR& terminal, bool stored)
{
    // A motor pool's far bay from its terminal; an airship's hull from its tower, or a ship from where its terminal found room (kShipReach).
    constexpr float kNear = 3000.0F, kShipNear = 12000.0F;
    const bool tower = IsMooringTerminal(terminal);
    const auto* cell = terminal.GetParentCell();
    auto* player = RE::PlayerCharacter::GetSingleton();
    std::vector<RE::TESObjectREFR*> out;
    if (!cell || !player) return out;
    for (const auto id : owned::Ids()) {
        auto* ref = RE::TESForm::GetFormByID<RE::TESObjectREFR>(id);
        const auto* config = ConfigOf(ref);
        const auto* parked = config ? ref->GetParentCell() : nullptr;
        if (!parked || ref->IsDeleted() || (!stored && Stored(*ref)) || !SamePlace(*parked, *cell) || config->airship.has_value() != tower) continue;
        const auto state = RecallState(*player, *ref, true);
        const bool near = (ToVec(ref->data.location) - ToVec(terminal.data.location)).Length() <= (tower || config->spaceship ? kShipNear : kNear);
        if (state.wrecked || state.ridden || state.held || !(ParkedAt(terminal, *ref, *config, near) || (stored && near))) continue;
        out.push_back(ref);
    }
    std::ranges::stable_sort(out, {}, [](const RE::TESObjectREFR* ref) { return garage::DisplayName(*ref); });
    return out;
}
}

std::vector<RE::TESObjectREFR*> Modifiable(const RE::TESObjectREFR& terminal)
{
    // ShipyardShip only reads; CommonLib's flag getters it calls are non-const.
    if (const auto* ship = ShipyardShip(const_cast<RE::TESObjectREFR&>(terminal))) return AircraftDocked(ship);
    return OwnedNear(terminal, false);
}

std::string ModifyHereRefusal(RE::TESObjectREFR& vehicle)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    const auto* config = ConfigOf(&vehicle);
    if (!player || !config || vehicle.IsDeleted() || vehicle.IsDisabled() || !owned::Owns(vehicle) || Stored(vehicle)) return i18n::Text("The vehicle is no longer here.");
    auto state = RecallState(*player, vehicle, true);
    // A moored airship and a docked aircraft are what the tower's and the shipyard's terminals modify.
    state.docked = false;
    if (const auto why = dock::RefusalOf(state); why != dock::Refusal::kNone) return dock::RefusalText(why);
    // A refit or repaint can reload the 3D, which Settle then grounds: what flies is modified where a terminal would have it.
    if (config->airship && !MooringOf(vehicle)) return i18n::Text("Moor the airship first.");
    if (config->plane && HeightAboveGround(vehicle, ToVec(vehicle.data.location)) > plane::kAloft) return i18n::Text("Land it first.");
    return {};
}

std::vector<RE::TESObjectREFR*> Storable(const RE::TESObjectREFR& terminal) { return OwnedNear(terminal, true); }

dock::Refusal StoreRefusal(RE::TESObjectREFR& vehicle) { return dock::RefusalOf(RecallOf(vehicle)); }

bool PutAway(RE::TESObjectREFR& vehicle)
{
    if (vehicle.IsDisabled() || garage::Reloading(vehicle) || StoreRefusal(vehicle) != dock::Refusal::kNone) return false;
    auto* trailer = TrailerOf(vehicle);
    if (trailer && !MoveInventory(*trailer, vehicle)) {
        Notify(i18n::Format("{} still holds something that would not come out; it is not stored.", garage::DisplayName(vehicle)).c_str());
        return false;
    }
    PutOut(vehicle);
    // Taken out again, it gets a new one (EnsureTrailer).
    if (trailer) {
        Remove(trailer->GetHandle());
        trailers.erase(vehicle.GetFormID());
    }
    vehicle.Disable();
    spdlog::info("vehicles: {} {:08X} is stored at {:.0f} {:.0f} {:.0f}", ConfigOf(&vehicle)->editorId, vehicle.GetFormID(), vehicle.data.location.x,
        vehicle.data.location.y, vehicle.data.location.z);
    return true;
}

dock::Refusal RecallRefusal(const RE::TESObjectREFR& bay, RE::TESObjectREFR& vehicle)
{
    auto asked = RecallOf(vehicle);
    if (dock::RefusalOf(asked) != dock::Refusal::kNone) return dock::RefusalOf(asked);
    const auto& config = *ConfigOf(&vehicle);
    asked.wrongPlace = !Builds(BayKind(bay), config, BoundsOf(*vehicle.GetObjectReference()));
    // As BayFree: the ground nearby is only searched when the vehicle is asked for.
    if (!asked.wrongPlace && config.boat) asked.room = RecallSpot(bay, vehicle).has_value();
    return dock::RefusalOf(asked);
}

namespace {
void RecallToSpot(RE::TESObjectREFR& vehicle, const Config& config, RE::TESObjectCELL& cell, const Spot& spot)
{
    Unload(vehicle);
    const RE::NiPoint3 angle{0, 0, spot.heading};
    const Vec3 at = spot.origin + kUp * config.stance;
    if (auto* from = vehicle.GetParentCell(); from && SamePlace(*from, cell) && vehicle.Get3D() && !vehicle.IsDisabled()) {
        MoveParked(vehicle, config, at, ToVec(angle));
        if (!config.boat || !SettleBoat(vehicle, *config.boat)) Ground(vehicle, config);
        return;
    }
    // Its headlight is a reference of its own, which would stay behind. A trailer left behind is replaced (EnsureTrailer).
    PutOut(vehicle);
    // MoveObjectTo sets no angle without a cell: set first, for the 3D it loads.
    vehicle.SetAngleOnReference(angle);
    MoveInto(vehicle, cell, at, angle);
    if (vehicle.IsDisabled()) garage::BringBack(vehicle);
    else parking.push_back({vehicle.GetFormID(), 0});
}

bool ReturnDriver(RE::PlayerCharacter& player)
{
    if (player.queuedTargetLoc.isValid) return false;
    auto* cell = WorldCellAt(*trip.departure, trip.origin);
    if (!cell) {
        // The overlap can put the departing hull one cell beyond the last authored record.
        using GetCell = RE::TESObjectCELL* (*)(RE::TESDataHandler*, int, int, RE::TESWorldSpace*, bool);
        static REL::Relocation<GetCell> get{ids::GetCellFromCellCoord};
        const auto [x, y] = ExteriorCell(trip.origin);
        cell = get(RE::TESDataHandler::GetSingleton(), x, y, trip.departure, true);
        if (!cell) return false;
    }
    spdlog::warn("vehicles: no safe crossing for {:08X}, returning to departure", trip.vehicle->GetFormID());
    RE::PLAYER_TARGET_LOC target{};
    target.world = trip.departure;
    target.interior = cell;
    target.location = ToNi(trip.origin + kUp * 180.0F);
    target.angle = {0, 0, trip.heading};
    target.preventLoadMenu = true;
    target.isValid = true;
    DetachCrossingModel(trip.model.get());
    trip.crossing = trip.departure->GetFormID();
    trip.world = nullptr;
    trip.velocity = {};
    trip.waited = 0;
    player.queuedTargetLoc = target;
    return false;
}

// The engine leaves whoever rides along in the world the vehicle came from: they come to their seats on it, at `on`.
void BringRiders(Drive& d, RE::TESObjectCELL& cell, const Pose& on)
{
    int moved = 0;
    const auto bring = [&](const RE::ObjectRefHandle& handle, Vec3 seat) {
        const auto actor = ActorOf(handle);
        const auto* from = actor ? actor->GetParentCell() : nullptr;
        if (!actor || actor->IsDead(true) || (from && SamePlace(*from, cell))) return;
        MoveInto(*actor, cell, on.origin + on.rotation.Apply(seat), {0, 0, Heading(on.rotation.c1)});
        ++moved;
    };
    for (auto& rider : d.passengers) {
        bring(rider.actor, rider.seat);
        // LogDrift would measure from their place in the other world.
        rider.placed.reset();
    }
    for (const auto& gunner : d.gunners) bring(gunner.actor, gunner.spot);
    spdlog::debug("vehicles: {} of {} companions aboard moved into {:08X}", moved, d.passengers.size() + d.gunners.size(), cell.worldSpace->GetFormID());
}

bool FinishCrossing(RE::PlayerCharacter& player, float delta)
{
    auto& vehicle = *trip.vehicle;
    const auto* config = ConfigOf(&vehicle);
    auto* cell = player.GetParentCell();
    // Its light stayed behind (LeaveLight), and only a vehicle that is driven gets a new one.
    const auto fail = [&] {
        if (!trip.resumed) PutOut(vehicle);
        return true;
    };
    if (!drive || drive->handle != vehicle.GetHandle() || !config || vehicle.IsDeleted() || vehicle.IsDisabled() || player.IsDead(false) ||
        cell->worldSpace != trip.world || trip.world->GetFormID() != trip.crossing) {
        spdlog::warn("vehicles: interrupted crossing {:08X}, disabled={}, deleted={}, configured={}, world={:08X}, expected={:08X}",
            vehicle.GetFormID(), vehicle.IsDisabled(), vehicle.IsDeleted(), config != nullptr, cell->worldSpace ? cell->worldSpace->GetFormID() : 0, trip.crossing);
        return fail();
    }
    if ((trip.waited += delta) > kGroundWaitSeconds) {
        spdlog::warn("vehicles: crossing timed out for {:08X}", vehicle.GetFormID());
        return fail();
    }
    if (trip.resumed) return drive->standing || SeatedVehicle(player).get() == &vehicle;
    if (!cell->GetbhkWorld() || !player.Get3D()) return false;
    // The first physics step after the move is a long one: over ground still loading the rider would fall in it.
    HoldRider(player);
    if (!trip.destination) {
        Vec3 at = trip.origin;
        RE::NiPoint3 angle = ToNi(RefAngles(trip.landing));
        if (trip.world != trip.departure) {
            const auto ground = GroundTop(*cell, trip.arrival);
            if (!ground && (trip.waited <= 1.0F || trip.clearance <= 0)) return trip.waited > 1.0F && ReturnDriver(player);
            at = {trip.arrival.x, trip.arrival.y, ground.value_or(trip.arrival.z)};
            const auto& base = *vehicle.GetObjectReference();
            if (trip.clearance > 0) {
                at = trip.arrival - trip.landing.Apply(drive->seatOnRoot);
                if (ground) at.z = std::max(at.z, *ground + std::max(std::min(trip.clearance, kCrossingClearance), config->stance));
            } else if (trip.dived) {
                // As deep as before, in a sea that can lie at another height. The first frame takes its depth from there.
                at = trip.arrival - trip.landing.Apply(drive->seatOnRoot);
                at.z = trip.origin.z + trip.world->defaultWaterHeight - trip.departure->defaultWaterHeight;
                trip.velocity.z = 0;
            } else if (config->boat) {
                const auto berth = NearestWater(*cell, BoundsOf(base), *config->boat, at, RotateZ(-trip.heading), 1200.0F);
                if (!berth) return ReturnDriver(player);
                at = *berth;
                trip.velocity.z = 0;
            } else {
                const auto box = BoundsOf(base);
                const auto yaw = RotateZ(-trip.heading);
                // The engine sets the arriving player on the ground, not at the seat's height. Heights are the same on both sides.
                Vec3 same = trip.arrival - trip.landing.Apply(drive->seatOnRoot);
                same.z = trip.origin.z;
                const auto onward = ChooseOnward(box, trip.landing, config->stance, GroundUnder(cell, same, yaw),
                    [&](const UnstuckPlace& p) { return BoxClear(*cell, box, {same + p.origin, p.axes}, &vehicle); });
                const auto place = onward ? std::optional(UnstuckPlace{same + onward->origin, onward->axes}) : FindRoom(*cell, base, at, trip.heading);
                if (!place) return ReturnDriver(player);
                angle = ToNi(RefAngles(place->axes));
                at = place->origin;
                if (!onward) {
                    // Leave the suspension the same room to settle as an unstuck vehicle.
                    at = at + place->axes.c2 * config->stance + kUp * kUnstuckDrop;
                    trip.velocity = place->axes.c1 * Dot(trip.velocity, place->axes.c1);
                }
                // Don't carry the car straight into a tree or over a drop while the camera is catching up.
                const auto ahead = trip.velocity * (0.65F * kHavokToGame);
                if ((!onward && !PlaceOn(box, GroundUnder(cell, place->origin, yaw), yaw.ApplyInverse(ahead))) ||
                    !BoxClear(*cell, box, {place->origin + ahead, place->axes}, &vehicle)) trip.velocity = {};
            }
        }
        trip.destination = at;
        trip.landing = RefRotation(ToVec(angle));
        if (trip.model) {
            const auto before = CrossingSeat();
            trip.model->local.rotate = ToNi(trip.landing);
            trip.model->local.translate = ToNi(at);
            UpdateNode(trip.model.get());
            // This frame's camera already stands over the copy where it came out.
            if (auto* camera = RE::PlayerCamera::GetSingleton(); before && camera && camera->cameraRoot) {
                camera->cameraRoot->local.translate += ToNi(*CrossingSeat() - *before);
                UpdateNode(camera->cameraRoot.get());
            }
        }
        vehicle.SetAngleOnReference(angle);
        MoveInto(vehicle, *cell, at, angle);
        spdlog::info("vehicles: crossing placed {:08X} at {:.1f},{:.1f},{:.1f}", vehicle.GetFormID(), at.x, at.y, at.z);
        BringRiders(*drive, *cell, {trip.landing, at});
    }
    player.SetPosition(ToNi(*trip.destination + trip.landing.Apply(drive->seatOnRoot)), true);
    HoldRider(player);
    for (const auto& actor : CompanionsAboard(*drive)) HoldRider(*actor);
    // Those who ride unseen have a new 3D, which is drawn until the vehicle carries them again.
    const auto hide = [](const RE::ObjectRefHandle& handle) {
        const auto actor = ActorOf(handle);
        if (auto* body = actor ? actor->Get3D() : nullptr) body->SetAppCulled(true);
    };
    for (const auto& rider : drive->passengers)
        if (rider.hidden) hide(rider.actor);
    for (const auto& gunner : drive->gunners)
        if (gunner.relieved) hide(gunner.actor);
    if (!drive->built) {
        const auto* from = vehicle.GetParentCell();
        if (!vehicle.Get3D() || !from || !SamePlace(*from, *cell)) return false;
        // The scene node can arrive a frame before the keyframed chassis in the new Havok world.
        if (!trip.positioned) {
            MoveUnbuilt(vehicle, {trip.landing, *trip.destination});
            // The copy is shown on until the vehicle drives: its own model has its gear down and no flames till then.
            if (trip.model) vehicle.Get3D()->SetAppCulled(true);
            else ShowOwnModel();
            trip.positioned = true;
            return false;
        }
        const auto* chassis = HullBody(vehicle);
        if (!chassis || !((ToVec(vehicle.Get3D()->world.translate) - *trip.destination).Length() < kExitSide))
            return false;
        if (SeatedVehicle(player).get() != &vehicle) {
            if (!trip.boarding && !drive->armoredDriver && player.DoGetSitSleepState() == RE::SIT_SLEEP_STATE::kNormal) {
                trip.boarding = SeatDriver(player, vehicle);
                if (trip.boarding) spdlog::info("vehicles: restored crossing chair {:08X}", vehicle.GetFormID());
            }
            if (!trip.boarding) return false;
        }
        if (drive->savedGroup == 0xFFFF'FFFF) {
            drive->savedGroup = chassis->m_collisionFilterInfo >> 16;
            RE::bhkWorld::SetCollisionGroup(vehicle.Get3D(), kCameraGroup, true, true);
            drive->savedPlayerGroup = SetRiderGroup(player, kCameraGroup);
        }
        drive->grid = ExteriorCell(*trip.destination);
        Build(*drive, vehicle);
    }
    if (!drive->built || !LiveChassis(*drive->built)) return false;
    drive->steady.started = false;
    if (trip.clearance > 0) {
        drive->gearDown = false;
        // Fly's airborne spawn assist would replace the carried speed and throttle a few frames later.
        if (config->plane) drive->airStart = 0;
    }
    auto& b = *drive->built;
    if (!HullBody(vehicle) || !std::isfinite(b.bodyOrigin.Length())) {
        spdlog::warn("vehicles: rebuilding misplaced crossing chassis {:08X}", vehicle.GetFormID());
        Unbuild(*drive);
        MoveUnbuilt(vehicle, {trip.landing, *trip.destination});
        return false;
    }
    if (!config->boat && !config->plane && !config->rotor) {
        SetBodyPose(b, trip.landing, *trip.destination);
        if (!b.wheels.empty()) drive->crossingSettle = 1.5F;
    }
    drive->haveVelocity = false;
    drive->crash = {};
    const auto& v = trip.velocity;
    b.np->SetBodyVelocity(BodyId(b.body), RE::hkVector4f{v.x, v.y, v.z, 0}, RE::hkVector4f{0,0,0,0});
    const int fresh = b.objects->instance.currentGear + 1;
    // One stopped by what it came out at starts again from first gear.
    if (v.Length() > 0) {
        havok::KeepRunning(*b.objects, trip.running);
        b.gear = trip.running.gear;
    }
    spdlog::info("vehicles: crossing resumed {:08X} in {:08X} at {:.1f} m/s after {:.3f} s",
        vehicle.GetFormID(), trip.crossing, v.Length(), trip.waited);
    spdlog::debug("vehicles: left in gear {} at {:.0f} rpm, built in gear {}, goes on in gear {} at {:.0f} rpm", trip.running.gear + 1, trip.running.rpm, fresh,
        b.objects->instance.currentGear + 1, b.objects->instance.rpm);
    ShowOwnModel();
    // The chair can take several more frames to report kIsSitting. Keep driving during that time.
    trip.resumed = true;
    return !trip.boarding;
}

// True once seated or the trip is over. A distant vehicle can take several frames to load after MoveTo.
bool ResumeDrive(RE::PlayerCharacter& player, float delta)
{
    if (trip.crossing) return FinishCrossing(player, delta);
    auto* cell = player.GetParentCell();
    auto& vehicle = *trip.vehicle;
    const auto* config = ConfigOf(&vehicle);
    if (!config || vehicle.IsDeleted() || vehicle.IsDisabled() || drive || player.IsDead(false) ||
        player.DoGetSitSleepState() != RE::SIT_SLEEP_STATE::kNormal || cell->IsInterior() || cell->worldSpace != trip.world ||
        (ToVec(player.data.location) - trip.arrival).Length() > kExitSide) return true;
    if ((trip.waited += delta) > kGroundWaitSeconds) {
        spdlog::warn("vehicles: timed out waiting for {:08X} after fast travel", vehicle.GetFormID());
        return true;
    }
    if (!cell->GetbhkWorld() || !player.Get3D()) return false;
    if (const auto why = dock::RefusalOf(RecallState(player, vehicle, true)); why != dock::Refusal::kNone) {
        Notify(dock::RefusalText(why).c_str());
        return true;
    }
    if (!trip.destination) {
        if (config->airship) trip.destination = HoverAbove(vehicle, *trip.world, trip.arrival);
        else {
            const auto spot = NearTerminal(player, *vehicle.GetObjectReference()->As<RE::TESFurniture>());
            if (!spot) {
                Notify(i18n::Text(config->boat ? "No open water nearby to move the boat to." : "No clear ground nearby to set the vehicle on.").c_str());
                return true;
            }
            trip.destination = spot->origin;
            RecallToSpot(vehicle, *config, *cell, *spot);
        }
    }
    const auto* root = vehicle.Get3D();
    const auto* from = vehicle.GetParentCell();
    if (!root || !from || !SamePlace(*from, *cell) || (ToVec(root->world.translate) - *trip.destination).Length() > kExitSide) return false;
    const bool seated = SeatDriver(player, vehicle);
    spdlog::info("vehicles: boarding {:08X} after fast travel: {}", vehicle.GetFormID(), seated);
    if (!seated && !RE::PowerArmor::PlayerInPowerArmor()) Notify(i18n::Text("You cannot board it from here.").c_str());
    return true;
}
}

bool RecallToBay(const RE::TESObjectREFR& bay, RE::TESObjectREFR& vehicle)
{
    auto* cell = bay.GetParentCell();
    if (!cell || RecallRefusal(bay, vehicle) != dock::Refusal::kNone) return false;
    const auto& config = *ConfigOf(&vehicle);
    const auto spot = RecallSpot(bay, vehicle);
    if (!spot) return false;
    spdlog::info("vehicles: {} {:08X} is recalled from {} to {:08X}, to {:.0f} {:.0f} {:.0f}", config.editorId, vehicle.GetFormID(), WhereFrom(&bay, vehicle), bay.GetFormID(),
        spot->origin.x, spot->origin.y, spot->origin.z);
    UnhookFrom(vehicle);
    RecallToSpot(vehicle, config, *cell, *spot);
    return true;
}

// --- Berths: an airship moored at a mooring tower -----------------------------------------------------------------
//
// The workshop's mooring tower (tools/make_mooring_tower.py) is built round the ship as it lies there: its front strut on
// the mooring deck, which is level with the fore deck, and the gangway on its nose under the head platform's plank. L at the
// helm near a tower glides it in (Berth); Return to dock flies it back to the tower it last moored at. Taking the helm and
// flying off casts off.

namespace {
// The moored ship in the tower's frame, facing it (make_mooring_tower.py ITEM_Y, SHIP_UP), and the tower's terminal
// (make_workshop.py TOWER_TERMINAL).
constexpr Vec3 kTowerBerth{0.0F, 5890.0F, 1923.0F}, kTowerTerminal{-356.0F, 60.0F, 0.0F};
// How near its berth (game units) a ship is moored by L.
constexpr float kBerthReach = 8000.0F;

bool IsMooringTower(const RE::TESObjectREFR& ref) { return BaseIs(ref, kMooringTower); }

// A ship the tower's terminal summoned from out of reach: set over its berth, it moors once its 3D has loaded.
struct Summons {
    std::uint32_t ship = 0, tower = 0;
};
std::optional<Summons> summoned;

// CommonLib declares IsDeleted and IsDisabled non-const; they only read flags.
bool Usable(const RE::TESObjectREFR* ref) { auto* r = const_cast<RE::TESObjectREFR*>(ref); return r && !r->IsDeleted() && !r->IsDisabled(); }

Spot BerthOf(const RE::TESObjectREFR& tower, const RE::TESForm* shipBase)
{
    // Both bridge wings must meet the same pair of lower gangways.
    constexpr Vec3 kPocketBerth{0.0F, 3634.0F, 1923.0F};
    const auto& berth = shipBase == PocketBase() ? kPocketBerth : kTowerBerth;
    return {ToVec(tower.data.location) + RotateZ(-tower.data.angle.z).Apply(berth), tower.data.angle.z + kPi};
}

// Where `ship` stands moored at `tower`; none while it is not loaded.
std::optional<Spot> BerthPose(const RE::TESObjectREFR& ship, const RE::TESObjectREFR& tower)
{
    return ship.Get3D() ? std::optional{BerthOf(tower, ship.GetObjectReference())} : std::nullopt;
}

// The usable mooring tower whose berth for `ship` is nearest it, within kBerthReach.
RE::TESObjectREFR* NearestTower(RE::TESObjectREFR& ship)
{
    auto* tes = RE::TES::GetSingleton();
    if (!tes || !ship.Get3D()) return nullptr;
    RE::TESObjectREFR* best = nullptr;
    float nearest = kBerthReach;
    tes->ForEachReferenceInRange(&ship, kBerthReach + kTowerBerth.Length(), [&](RE::TESObjectREFR* ref) {
        if (Usable(ref) && IsMooringTower(*ref) && !TowerBusy(*ref, &ship))
            if (const auto pose = BerthPose(ship, *ref)) {
                const float d = (pose->origin - ToVec(ship.data.location)).Length();
                if (d < nearest) {
                    nearest = d;
                    best = ref;
                }
            }
        return RE::BSContainer::ForEachResult::kContinue;
    });
    return best;
}

// The tower the land key would moor `ship` at; none while it lies there or is on its way in.
const RE::TESObjectREFR* TowerAhead(RE::TESObjectREFR& ship)
{
    constexpr float kMoored = 5.0F;
    if (berthing && berthing->ship == ship.GetFormID()) return nullptr;
    const auto* tower = NearestTower(ship);
    return tower && (BerthOf(*tower, ship.GetObjectReference()).origin - ToVec(ship.data.location)).Length() > kMoored ? tower : nullptr;
}

RE::TESObjectREFR* DockTower(const RE::TESObjectREFR& ship)
{
    const auto found = homeTowers.find(ship.GetFormID());
    auto* tower = found != homeTowers.end() ? RE::TESForm::GetFormByID<RE::TESObjectREFR>(found->second) : nullptr;
    const auto* config = ConfigOf(&ship);
    return Usable(tower) && config && config->airship && !Destroyed(ship) ? tower : nullptr;
}

void ReturnToDock(RE::TESObjectREFR& ship)
{
    auto* tower = DockTower(ship);
    if (tower && TowerBusy(*tower, &ship)) return Notify(i18n::Text("The mooring berth is occupied.").c_str());
    const auto* cell = tower ? tower->GetParentCell() : nullptr;
    if (!cell || cell->IsInterior() || !cell->worldSpace) return;
    const auto* shipCell = ship.GetParentCell();
    const bool sameWorld = shipCell && shipCell->worldSpace == cell->worldSpace;
    if (const auto pose = sameWorld ? BerthPose(ship, *tower) : std::nullopt;
        pose && (pose->origin - ToVec(ship.data.location)).Length() < kBerthReach && StartBerth(ship, tower))
        return;
    StartVoyage(ship, {.world = cell->worldSpace->GetFormID(), .x = tower->data.location.x, .y = tower->data.location.y,
                          .name = i18n::Text("its dock")});
    if (voyage) voyage->berth = tower->GetFormID();
}

// Each frame: the glide onto the berth (airship::BerthLegs), the hull carrying whoever walks its decks. A placed tower is no
// form at all until its cell loads, as after a load indoors: the ship waits for it, and gives up only a tower that is gone.
void Berth(float delta)
{
    if (summoned) {
        auto* ship = RE::TESForm::GetFormByID<RE::TESObjectREFR>(summoned->ship);
        auto* tower = RE::TESForm::GetFormByID<RE::TESObjectREFR>(summoned->tower);
        if (!ship || (tower && !Usable(tower)) || Destroyed(*ship)) summoned.reset();
        else if (tower && ship->Get3D() && StartBerth(*ship, tower)) summoned.reset();
    }
    if (!berthing) return;
    auto& b = *berthing;
    auto* ship = RE::TESForm::GetFormByID<RE::TESObjectREFR>(b.ship);
    const auto* tower = RE::TESForm::GetFormByID<RE::TESObjectREFR>(b.tower);
    const auto* config = ship ? ConfigOf(ship) : nullptr;
    if (!config || !config->airship || (tower && !Usable(tower)) || Destroyed(*ship)) return berthing.reset();
    if (!tower) return;
    auto* root = ship->Get3D();
    const auto pose = BerthPose(*ship, *tower);
    if (!root || !pose) return;
    b.gone += delta;
    const auto now = airship::BerthAt(b.from, b.legs, b.gone);
    const bool done = !now;
    const Vec3 origin = now ? pose->origin + RotateZ(-pose->heading).Apply(now->at) : pose->origin;
    const float heading = now ? pose->heading + now->heading : pose->heading;
    const Vec3 was = ToVec(ship->data.location);
    const float turned = std::remainder(heading - ship->data.angle.z, 2.0F * kPi);
    PlaceAirship(b.grid, *ship, *root, origin, heading);
    PushHull(*ship, done ? Vec3{} : (origin - was) * (kGameToHavok / delta), done ? 0.0F : turned / delta);
    if (!done) return;
    spdlog::info("vehicles: {:08X} moored at tower {:08X}", b.ship, b.tower);
    Notify(i18n::Format("{} is moored.", garage::DisplayName(*ship)).c_str());
    berthing.reset();
}

constexpr std::uint32_t kBerthsRecord = 'BRTH';

void SaveBerths(const F4SE::SerializationInterface* serial)
{
    const auto moor = berthing ? std::optional{Summons{berthing->ship, berthing->tower}} : summoned;
    if ((homeTowers.empty() && !moor) || !serial->OpenRecord(kBerthsRecord, 2)) return;
    const auto count = static_cast<std::uint32_t>(homeTowers.size());
    serial->WriteRecordData(count);
    for (const auto& [ship, tower] : homeTowers) {
        serial->WriteRecordData(ship);
        serial->WriteRecordData(tower);
    }
    const std::uint8_t mooring = moor.has_value();
    serial->WriteRecordData(mooring);
    if (moor) {
        serial->WriteRecordData(moor->ship);
        serial->WriteRecordData(moor->tower);
    }
}

bool LoadBerths(const F4SE::SerializationInterface* serial, std::uint32_t type, std::uint32_t version, std::uint32_t length)
{
    if (type != kBerthsRecord) return false;
    CoSaveReader record{*serial, length};
    std::uint32_t count = 0;
    if (version < 1 || version > 2 || !record.Read(count) || count > record.remaining / 8) return true;
    for (std::uint32_t i = 0; i < count; ++i) {
        std::uint32_t ship = 0, tower = 0;
        if (!record.Read(ship, tower)) return true;
        // A ship or tower from a plugin no longer loaded is dropped.
        const auto s = serial->ResolveFormID(ship), r = serial->ResolveFormID(tower);
        if (s && r) homeTowers[*s] = *r;
    }
    std::uint8_t mooring = 0;
    Summons moor;
    if (version < 2 || !record.Read(mooring) || mooring != 1 || !record.Read(moor.ship, moor.tower)) return true;
    const auto s = serial->ResolveFormID(moor.ship), r = serial->ResolveFormID(moor.tower);
    if (s && r) summoned = Summons{*s, *r};
    return true;
}

void RevertBerths()
{
    homeTowers.clear();
    berthing.reset();
    summoned.reset();
}

bool StartBerth(RE::TESObjectREFR& ship, RE::TESObjectREFR* tower)
{
    if (!tower) tower = NearestTower(ship);
    if (tower && TowerBusy(*tower, &ship)) return false;
    const auto pose = tower ? BerthPose(ship, *tower) : std::nullopt;
    if (!pose) return false;
    const Vec3 at = ToVec(ship.data.location);
    if (voyage && voyage->ship == ship.GetFormID()) EndVoyage({});
    if (drifter && drifter->ship == ship.GetFormID()) EndDrift();
    berthing = Berthing{.ship = ship.GetFormID(), .tower = tower->GetFormID(),
        .from = {RotateZ(-pose->heading).ApplyInverse(at - pose->origin), std::remainder(ship.data.angle.z - pose->heading, 2.0F * kPi)}, .grid = ExteriorCell(at)};
    berthing->legs = airship::BerthLegs(berthing->from);
    homeTowers[ship.GetFormID()] = tower->GetFormID();
    spdlog::info("vehicles: {:08X} moors at tower {:08X} in {} legs", ship.GetFormID(), tower->GetFormID(), berthing->legs.size());
    Notify(i18n::Format("{} is mooring.", garage::DisplayName(ship)).c_str());
    return true;
}

// The player's airship, if any: the one theAirship names, not wrecked.
RE::TESObjectREFR* PlayerAirship()
{
    auto* ship = theAirship ? RE::TESForm::GetFormByID<RE::TESObjectREFR>(theAirship) : nullptr;
    return Usable(ship) && ConfigOf(ship) && ConfigOf(ship)->airship && !Destroyed(*ship) ? ship : nullptr;
}

// Sets `ship` over `tower`'s berth, to moor there once its 3D has loaded.
void SetOverBerth(RE::TESObjectREFR& ship, RE::TESObjectREFR& tower, RE::TESWorldSpace& world)
{
    const auto berth = BerthOf(tower, ship.GetObjectReference());
    PlaceOnShip(ship, world, {ship.GetFormID(), world.GetFormID(), berth.origin + kUp * airship::kOverTower, berth.heading}, {});
    summoned = Summons{ship.GetFormID(), tower.GetFormID()};
}

// `ship` flies to moor at `tower` (ReturnToDock); from another worldspace it comes in out of sight, far astern of the
// berth. What to tell the player.
std::string SummonTo(RE::TESObjectREFR& ship, RE::TESObjectREFR& tower)
{
    // Well beyond the loaded cells round the tower, so it is seen flying in.
    constexpr float kFarOff = 30000.0F;
    auto* cell = tower.GetParentCell();
    auto* world = cell && !cell->IsInterior() ? cell->worldSpace : nullptr;
    auto* player = RE::PlayerCharacter::GetSingleton();
    const auto* config = ConfigOf(&ship);
    if (!world || !player || !config) return i18n::Text("No airship can reach you here.");
    // Moved from under the player, it would drop them.
    if ((voyage && voyage->riding) || (drive && drive->handle == ship.GetHandle()) || AboardShip(*player, ship, *config->airship))
        return i18n::Text("Your airship cannot come while you are aboard.");
    spdlog::info("vehicles: tower {:08X} recalls {:08X} from {:.0f} {:.0f} {:.0f}", tower.GetFormID(), ship.GetFormID(), ship.data.location.x,
        ship.data.location.y, ship.data.location.z);
    owned::Drive(ship);
    homeTowers[ship.GetFormID()] = tower.GetFormID();
    const auto* shipCell = ship.GetParentCell();
    if (!shipCell || shipCell->IsInterior() || shipCell->worldSpace != world) {
        if (voyage && voyage->ship == ship.GetFormID()) EndVoyage({});
        if (drifter && drifter->ship == ship.GetFormID()) EndDrift();
        EndBerth(ship);
        const auto berth = BerthOf(tower, ship.GetObjectReference());
        const Vec3 astern{-std::sin(berth.heading), -std::cos(berth.heading), 0};
        PlaceOnShip(ship, *world, {ship.GetFormID(), world->GetFormID(), berth.origin + astern * kFarOff + kUp * airship::kOverTower, berth.heading}, {});
    }
    ReturnToDock(ship);
    return i18n::Format("{} is on its way.", garage::DisplayName(ship));
}

void FlyUnseen(Voyage& v, RE::TESObjectREFR& ship, float cruise, float delta)
{
    // Moved a step a second: the engine moves an unloaded reference between cells (MoveTo).
    constexpr float kStepSeconds = 1.0F;
    if ((v.unseen += delta) < kStepSeconds) return;
    const float step = cruise * kHavokToGame * std::exchange(v.unseen, 0.0F);
    auto* tower = v.berth ? RE::TESForm::GetFormByID<RE::TESObjectREFR>(v.berth) : nullptr;
    if (v.berth && !Usable(tower)) return;
    auto* cell = tower ? tower->GetParentCell() : nullptr;
    auto* world = tower ? (cell && !cell->IsInterior() ? cell->worldSpace : nullptr) : RE::TESForm::GetFormByID<RE::TESWorldSpace>(v.to.world);
    const auto* shipCell = ship.GetParentCell();
    if (!world || !shipCell || shipCell->worldSpace != world) return;
    const Vec3 at = ToVec(ship.data.location), goal = tower ? BerthOf(*tower, ship.GetObjectReference()).origin : Vec3{v.to.x, v.to.y, at.z};
    const Vec3 ahead{goal.x - at.x, goal.y - at.y, 0};
    const float left = ahead.Length();
    if (tower && left < kBerthReach + step) {
        SetOverBerth(ship, *tower, *world);
        spdlog::info("vehicles: {:08X} reached tower {:08X} out of sight", ship.GetFormID(), tower->GetFormID());
        return EndVoyage({});
    }
    // Over its destination it waits for the player, then ends there at its height as a seen route does (airship::Pilot).
    constexpr float kThere = 1.0F;
    if (left < kThere) return;
    if (!tower && left <= step) spdlog::info("vehicles: {:08X} reached {:.0f} {:.0f} out of sight", ship.GetFormID(), goal.x, goal.y);
    Vec3 next = at + ahead * std::min(step / left, 1.0F);
    // shortcut: out of sight nothing picks the ground, so a plain route keeps its height (or a picked location's plus
    // kRouteHeight); over higher ground it would sit in it until loaded and climbing. Pick the ground on arrival if that shows.
    next.z = tower ? std::max(at.z, goal.z + airship::kOverTower) : std::max(at.z, v.to.z.value_or(at.z) + airship::kRouteHeight * kHavokToGame);
    PlaceOnShip(ship, *world, {ship.GetFormID(), world->GetFormID(), next, std::atan2(ahead.x, ahead.y)}, {});
}
}

std::vector<RE::TESObjectREFR*> OwnedAirships()
{
    std::vector<RE::TESObjectREFR*> ships;
    if (auto* ship = PlayerAirship()) ships.push_back(ship);
    if (auto* ship = PocketCarrier()) ships.push_back(ship);
    return ships;
}

bool TowerBusy(const RE::TESObjectREFR& tower, const RE::TESObjectREFR* ship)
{
    const auto id = ship ? ship->GetFormID() : 0;
    // A single glide can run at a time, even when the other tower is free.
    if ((summoned && summoned->ship != id) || (berthing && berthing->ship != id) ||
        (voyage && voyage->ship != id && voyage->berth == tower.GetFormID())) return true;
    // The first ship can still cover the gangways after it leaves the exact mooring pose.
    constexpr float kGangwayClearance = 1800.0F;
    for (const auto* other : OwnedAirships()) {
        const auto* cell = other->GetParentCell();
        if (other == ship || !cell || !tower.GetParentCell() || cell->worldSpace != tower.GetParentCell()->worldSpace) continue;
        if ((BerthOf(tower, other->GetObjectReference()).origin - ToVec(other->data.location)).Length() < kGangwayClearance) return true;
    }
    return false;
}

bool MooredAt(const RE::TESObjectREFR& ship, const RE::TESObjectREFR& tower)
{
    constexpr float kMoored = 5.0F;
    const auto* cell = ship.GetParentCell();
    return cell && tower.GetParentCell() && cell->worldSpace == tower.GetParentCell()->worldSpace && !(berthing && berthing->ship == ship.GetFormID()) &&
        (BerthOf(tower, ship.GetObjectReference()).origin - ToVec(ship.data.location)).Length() < kMoored;
}

bool IsMooringTerminal(const RE::TESObjectREFR& ref)
{
    constexpr float kAtTerminal = 220.0F;
    const auto* player = RE::PlayerCharacter::GetSingleton();
    return player && IsMooringTower(ref) &&
        (ToVec(player->data.location) - ToVec(ref.data.location) - RotateZ(-ref.data.angle.z).Apply(kTowerTerminal)).Length() < kAtTerminal;
}


std::string SummonAirship(RE::TESObjectREFR& tower, RE::TESObjectREFR& ship)
{
    if (!std::ranges::contains(OwnedAirships(), &ship) || MooredAt(ship, tower)) return {};
    if (TowerBusy(tower, &ship)) return i18n::Text("The mooring berth is occupied.");
    return SummonTo(ship, tower);
}

std::vector<RE::TESFurniture*> AirshipsForSale()
{
    static auto* const airship = fusionframework::forms::LookupForm<RE::TESFurniture>(0x000970, "B21_Vehicles.esp");
    std::vector<RE::TESFurniture*> bases;
    if (!theAirship && airship && VehicleConfig(*airship)) bases.push_back(airship);
    if (auto* pocket = PocketBase(); pocket && VehicleConfig(*pocket) && !PocketCarrier()) bases.push_back(pocket);
    return bases;
}

RE::TESObjectREFR* BuyAirshipAt(RE::TESObjectREFR& tower, RE::TESFurniture& airship)
{
    if (!std::ranges::contains(AirshipsForSale(), &airship) || TowerBusy(tower)) return nullptr;
    auto* data = RE::TESDataHandler::GetSingleton();
    auto* cell = tower.GetParentCell();
    if (!data || !cell || cell->IsInterior() || !cell->worldSpace) return nullptr;
    RE::NEW_REFR_DATA create;
    const auto berth = BerthOf(tower, &airship);
    create.location = ToNi(berth.origin + kUp * airship::kOverTower);
    create.direction = {0.0F, 0.0F, berth.heading};
    create.object = &airship;
    create.world = cell->worldSpace;
    create.forcePersist = true;
    const auto ship = data->CreateReferenceAtLocation(create).get();
    if (!ship) return nullptr;
    const auto id = ship->GetFormID();
    if (&airship != PocketBase()) theAirship = id;
    owned::Drive(*ship);
    homeTowers[id] = tower.GetFormID();
    summoned = Summons{id, tower.GetFormID()};
    spdlog::info("vehicles: bought {:08X} at tower {:08X}", id, tower.GetFormID());
    Notify(i18n::Format("{} is coming to moor.", garage::DisplayName(*ship)).c_str());
    return ship.get();
}

// --- Parking in a bay ---------------------------------------------------------------------------------------------
//
// The land key (L / A) near a free spot of a workshop bay that builds the vehicle's kind (Builds) sets it there at once,
// level and at rest (Ground, SettleBoat), its driver aboard; it is built again the next frame. Only an airship glides
// onto its berth.

namespace {
// How near its spot (game units) a vehicle is offered it.
constexpr float kBayParkReach = 1500.0F;
// A bay's spots lie within this of its origin (the long pier's, for the Yangtze).
constexpr float kSpotFromBay = 5500.0F;

std::optional<BaySpot> NearBay(RE::TESObjectREFR& vehicle, const Config& config)
{
    // Not onto what hangs under it.
    if (HoldsVehicle() || WinchOut()) return std::nullopt;
    auto* tes = RE::TES::GetSingleton();
    const auto* base = vehicle.GetObjectReference();
    // A docked aircraft is set on its ship every frame: it casts off first.
    if (!tes || !base || config.airship || config.spaceship || (drive && Dived(*drive)) || MooringOf(vehicle)) return std::nullopt;
    const bool submarine = config.boat && config.boat->dive;
    std::optional<BaySpot> best;
    float nearest = kBayParkReach;
    const Vec3 from = ToVec(vehicle.data.location);
    tes->ForEachReferenceInRange(vehicle.data.location, kBayParkReach + kSpotFromBay, [&](RE::TESObjectREFR* ref) {
        if (Usable(ref) && (!submarine || BayKind(*ref) == kLongPier) && Builds(BayKind(*ref), config, BoundsOf(*base)))
            if (const auto spot = FreeSpot(*ref, *base, &vehicle); spot && (spot->origin - from).Length() < nearest) {
                nearest = (spot->origin - from).Length();
                best = BaySpot{ref, {spot->origin, spot->heading}};
            }
        return RE::BSContainer::ForEachResult::kContinue;
    });
    return best;
}

bool ParkNear(Drive& d, RE::TESObjectREFR& vehicle)
{
    auto* root = vehicle.Get3D();
    const auto found = root ? NearBay(vehicle, *ConfigOf(&vehicle)) : std::nullopt;
    if (!found) return false;
    if (FlyingCar(*d.config)) SetFlightMode(d, vehicle, false);
    UnhookFrom(vehicle);
    Unbuild(d);
    d.felt = {};
    d.throttle = 0.0F;
    d.landing = false;
    d.dockPrompt.clear();
    if (d.config->boat || d.config->mech) {
        auto grid = ExteriorCell(ToVec(vehicle.data.location));
        PlaceAirship(grid, vehicle, *root, found->spot.at, found->spot.heading);
    } else MoveUnbuilt(vehicle, {RotateZ(-found->spot.heading), found->spot.at});
    if (FerryConfig(vehicle)) HaltFerry(vehicle);
    if (!d.config->boat || !SettleBoat(vehicle, *d.config->boat)) Ground(vehicle, *d.config);
    // The driver goes with it this frame (Driving's Place).
    d.placed = false;
    spdlog::info("vehicles: {:08X} parked at {:08X}", vehicle.GetFormID(), found->bay->GetFormID());
    const auto name = i18n::Text(RE::TESFullName::GetFullName(*found->bay->GetObjectReference()));
    const auto leave = Bindings(d).Hint(d.gamepad ? "A" : "E", d.gamepad);
    Notify((leave == "E" ? i18n::Format("Parked at {}. Hold E to get out.", name) : i18n::Format("Parked at {}. Hold {} to get out.", name, leave)).c_str());
    return true;
}
}

fusionframework::cosave::Handler BerthsCoSave() { return {.save = SaveBerths, .load = LoadBerths, .revert = RevertBerths}; }

void SpawnSparks(RE::TESObjectCELL& cell, Vec3 normal, Vec3 at, float scale)
{
    if (const auto model = groundfx::ModelOf(groundfx::Kind::kSparks)) SpawnParticle(&cell, *model, normal, at, scale);
}

RE::TESObjectREFR* AimedDocked(Vec3 eye, Vec3 look)
{
    constexpr float kReach = 800.0F, kFoldedHalf = 200.0F;
    for (const auto& parked : parkedNear) {
        const auto ref = parked.handle.get();
        const auto* mooring = ref ? MooringOf(*ref) : nullptr;
        const auto* spot = mooring ? DockOf(*mooring) : nullptr;
        const auto* config = spot ? ConfigOf(ref.get()) : nullptr;
        if (!config || !config->dock) continue;
        Box box = BoundsOf(*ref->GetObjectReference());
        // Its bounds are of its wings spread.
        if (!spot->deck && !config->dock->level) {
            box.min.x = std::max(box.min.x, -kFoldedHalf);
            box.max.x = std::min(box.max.x, kFoldedHalf);
        }
        const Basis rotation = RefRotation(ToVec(ref->data.angle));
        const auto enters = RayEnters(box, rotation.ApplyInverse(eye - ToVec(ref->data.location)), rotation.ApplyInverse(look));
        if (enters && *enters < kReach) return ref.get();
    }
    return nullptr;
}

RE::TESFurniture* HulkVehicle(const RE::TESObjectREFR& ref)
{
    if (keptWrecks.contains(ref.GetFormID())) return nullptr;
    const auto found = hulkVehicles.find(ref.GetObjectReference());
    return found != hulkVehicles.end() ? found->second : nullptr;
}

HulkFrame HulkFrameOf(const RE::TESObjectREFR& ref)
{
    const auto found = hulkFrames.find(ref.GetObjectReference());
    return found != hulkFrames.end() ? found->second : HulkFrame{};
}

std::optional<float> Condition(const RE::TESObjectREFR& ref)
{
    const auto* config = ConfigOf(&ref);
    if (!healthOn || !config) return std::nullopt;
    return Destroyed(ref) ? 0.0F : HealthFraction(ObjectHealth(ref), config->health);
}

bool Wrecked(const RE::TESObjectREFR& ref) { return Destroyed(ref); }

// PlayerCharacter::IsGodMode is static in the engine: bGodMode, which tgm toggles, on any difficulty but Survival's.
bool GodMode()
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    return player && player->IsGodMode();
}

float Durability() { return durability.load(std::memory_order_relaxed); }

void DamageUnresisted(RE::TESObjectREFR& ref, float damage, bool hit)
{
    static REL::Relocation<void (*)(RE::TESObjectREFR*, float, bool)> damageObject{ids::DamageObject};
    unresisted = true;
    pastShield = !hit;
    damageObject(&ref, damage, false);
    unresisted = pastShield = false;
}
bool InvulnerableAirship() { return invulnerableAirship.load(std::memory_order_relaxed); }

// Back to full health the engine's way, then down to `share` by damage, so its stages (smoke, fire) are the engine's.
void Restore(RE::TESObjectREFR& ref, float share)
{
    const auto* config = ConfigOf(&ref);
    if (!healthOn || !config) return;
    const bool wreck = Destroyed(ref);
    static REL::Relocation<void (*)(RE::TESObjectREFR*)> clear{ids::ClearDestruction};
    clear(&ref);
    vats::Repair(ref);
    ForCharEffects(ref, [](RE::ShaderReferenceEffect& effect) { effect.finished = true; });
    if (const float missing = (1.0F - std::clamp(share, 0.0F, 1.0F)) * static_cast<float>(config->health); missing >= 1.0F) {
        // DestructibleDamage scales it back.
        DamageUnresisted(ref, missing * durability.load(std::memory_order_relaxed) / config->damageTaken);
    } else if (share > 1.0F) {
        // Its own damage makes the engine's health extra, saved with the reference; more than full in it wears off first.
        DamageUnresisted(ref, durability.load(std::memory_order_relaxed) / config->damageTaken);
        auto* extra = ref.extraList ? ref.extraList->GetByType(RE::EXTRA_DATA_TYPE::kObjectHealth) : nullptr;
        if (extra) *reinterpret_cast<float*>(reinterpret_cast<std::byte*>(extra) + 0x18) = share * static_cast<float>(config->health);
        else share = 1.0F;
    }
    if (wreck) Settle(ref.GetFormID());
    spdlog::info("vehicles: {} {:08X} repaired to {:.0f}%{}", config->editorId, ref.GetFormID(), share * 100.0F, wreck ? " (rebuilt)" : "");
}

void Park(RE::TESObjectREFR& ref, const RE::TESObjectREFR& hulk) { parking.push_back({ref.GetFormID(), hulk.GetFormID()}); }

void Resettle(RE::TESObjectREFR& ref) { Settle(ref.GetFormID()); }

void Refitted(RE::TESObjectREFR& ref, const Config& before)
{
    const auto& now = *ConfigOf(&ref);
    auto* player = RE::PlayerCharacter::GetSingleton();
    const auto gunsOf = [](const Config& config) {
        auto guns = AssetsOf(config).guns;
        // One whose WEAP did not load has no form.
        std::ranges::copy_if(AssetsOf(config).doorGuns, std::back_inserter(guns), [](const Gun& gun) { return gun.form != nullptr; });
        return guns;
    };
    const auto guns = gunsOf(now);
    for (const auto& gun : gunsOf(before)) {
        const auto same = [&](const Gun& other) { return other.form == gun.form && other.slot == gun.slot && AmmoOf(other) == AmmoOf(gun) &&
            ammo::Capacity(other.config) >= ammo::Capacity(gun.config); };
        if (!gun.ammo || std::ranges::any_of(guns, same)) continue;
        if (const int rounds = ammo::TakeOut(ref, *gun.form, gun.slot); rounds > 0 && player)
            player->AddObjectToContainer(AmmoOf(gun), {}, rounds, nullptr, RE::ITEM_REMOVE_REASON::kNone);
    }
    // One whose load cannot move is left standing, load and all.
    if (auto* trailer = before.trailer ? TrailerOf(ref) : nullptr; trailer && (!now.trailer || now.trailer->form != before.trailer->form) && MoveInventory(*trailer, ref)) {
        Remove(trailer->GetHandle());
        trailers.erase(ref.GetFormID());
        flatbeds.erase(ref.GetFormID());
    }
    if (const float raise = now.stance - before.stance; raise != 0.0F && !MooringOf(ref) && !IsLifted(ref) && !IsTrailered(ref)) {
        const Vec3 angles = ToVec(ref.data.angle);
        MoveParked(ref, now, ToVec(ref.data.location) + RefRotation(angles).c2 * raise, angles);
    }
    if (now.trunk <= 0.0F && before.trunk > 0.0F && player) MoveInventory(ref, *player);
    spdlog::info("vehicles: {} {:08X} refitted: top speed {:.0f} km/h, torque {:.0f}, takes {:.2f} of damage, stands {:.1f} higher", now.editorId, ref.GetFormID(),
        now.physics.topSpeedKmh, now.physics.maxTorque, now.damageTaken, now.stance);
}
}
