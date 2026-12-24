#pragma once

#include "RotorRules.h"

// Docking a rotorcraft with a `dock` entry to one of an airship's `docks` (Vehicles.cpp Moorings). The whole motion runs
// on one clock: from kStart, hanging in a hover under and outboard of the dock, to kDocked, up in the arm with its wings
// folded and its rotors still. Leaving runs it backwards, down to kFree. The path, the arm and the fold are timed to each
// other, so the arm's grip stays on the tail. Seconds and game units.
namespace vehicles::dock {

inline constexpr float kStart = 0.0F, kDocked = 12.0F, kFree = 4.0F;
inline constexpr float kLeaveRate = 1.5F;
// How near the path's start a dock takes a rotorcraft in, and how fast it is then flown to it.
inline constexpr float kReach = 4000.0F, kApproachSpeed = 900.0F;
// The same for a plane, which is past a dock in a moment.
inline constexpr float kPlaneReach = 12000.0F, kPlaneApproachSpeed = 2500.0F;
// The path hangs this far under the deck: an airship lower than this can neither take a rotorcraft in nor let one go.
inline constexpr float kRoomUnder = 1700.0F;
// The arm is down at kArmDown, holds the tail from kGrip and is up again at kArmUp.
inline constexpr float kArmDown = 2.67F, kGrip = 8.13F, kArmUp = 11.33F;
inline constexpr float kFoldFrom = 7.5F, kFoldTo = 9.5F;

// Where it is at each second, from its docked place: ahead along the dock's heading, and up.
inline constexpr std::array<std::array<float, 2>, 13> kPath{{{459, -1339}, {432, -1346}, {415, -1373}, {416, -1384}, {402, -1343}, {383, -1276}, {353, -1196},
    {317, -1057}, {397, -912}, {170, -776}, {-53, -387}, {-2, -33}, {0, 0}}};

// A wide vehicle that cannot fold (`level`) glides in at the dock's height instead, from this far ahead and to the side
// away from the boarding deck, and is there at kGrip; the arm only lifts clear of it, by this share of its way down.
inline constexpr float kLevelAhead = 2000.0F, kLevelAside = 900.0F, kLevelLift = -0.15F;

// One that stands on top of the ship (`roof`) comes down onto its wheels from this far astern and up, and takes off ahead.
inline constexpr float kRoofAlong = 1800.0F, kRoofUp = 1200.0F;

// One that stands on a carrier's deck does the same, steeper, so it clears the one parked behind or ahead of it.
inline constexpr float kDeckAlong = 900.0F;

// What the raised arm grips, from the dock.
inline constexpr Vec3 kGripPoint{0, -640, 430};

// Why the shipyard cannot hang an owned aircraft in a dock at once (Vehicles.cpp HangInDock); kNotListed: it is none of
// its business (a car, a boat, an airship, or one that already hangs in a dock).
enum class Refusal : std::uint8_t { kNone, kNotListed, kNoModel, kNoFit, kWrecked, kRidden, kNoBay, kTooLow, kDocked, kHeld, kOnFerry, kLaden, kWrongPlace };

// What it stands for of one owned vehicle: `room` is whether a free dock has the height its path needs (RoomUnder).
struct Away {
    bool aircraft = false, docked = false, model = true, fits = false, wrecked = false, ridden = false;
    std::size_t freeDocks = 0;
    bool room = false;
};

// An airship docks at a ramp, and a rocket ship lands only on water.
inline bool IsAircraft(const Config& c) { return (c.plane || c.rotor) && !c.airship && !RocketShip(c); }

inline Refusal RefusalOf(const Away& a)
{
    if (!a.aircraft || a.docked) return Refusal::kNotListed;
    if (!a.model) return Refusal::kNoModel;
    if (!a.fits) return Refusal::kNoFit;
    if (a.wrecked) return Refusal::kWrecked;
    if (a.ridden) return Refusal::kRidden;
    if (a.freeDocks == 0) return Refusal::kNoBay;
    return a.room ? Refusal::kNone : Refusal::kTooLow;
}

// The same for a workshop bay's terminal (Vehicles.cpp RecallToBay). `listed`: the player's.
struct FromBay {
    bool listed = false, wrecked = false, ridden = false, docked = false, held = false, onFerry = false, laden = false, wrongPlace = false, room = true;
};

inline Refusal RefusalOf(const FromBay& a)
{
    if (!a.listed) return Refusal::kNotListed;
    if (a.wrongPlace) return Refusal::kWrongPlace;
    if (a.wrecked) return Refusal::kWrecked;
    if (a.ridden) return Refusal::kRidden;
    if (a.docked) return Refusal::kDocked;
    if (a.held) return Refusal::kHeld;
    if (a.onFerry) return Refusal::kOnFerry;
    if (a.laden) return Refusal::kLaden;
    return a.room ? Refusal::kNone : Refusal::kNoBay;
}

// The workshop items that take a vehicle of `box` bounds (Builds), for the terminal of one that does not.
inline std::string PlacesFor(const Config& config, const Box& box)
{
    if (IsCreature(config)) return i18n::Text("Needs a Brahmin and Horse Pen");
    if (config.airship) return i18n::Text("Needs a mooring tower");
    if (config.spaceship) return i18n::Text("Needs a Spaceship Terminal");
    if (config.boat) return i18n::Text("Needs a pier");
    if (config.rotor) return i18n::Text("Needs a helipad or landing strip");
    if (config.plane) return i18n::Text("Needs a landing strip");
    const bool garage = Builds(kLargeGarage, config, box);
    if (Builds(kCarport, config, box)) return i18n::Text(garage ? "Needs a carport, garage or motor pool" : "Needs a carport or motor pool");
    return i18n::Text(garage ? "Needs a large garage or motor pool" : "Needs a motor pool");
}

// Why an owned vehicle cannot come now; empty when it can, or for what hangs on the vehicle (Repair.cpp WhyNot).
inline std::string RefusalText(Refusal why)
{
    switch (why) {
    case Refusal::kNoModel: return i18n::Text("Model not installed");
    case Refusal::kNoFit: return i18n::Text("Does not fit the docks");
    case Refusal::kWrecked: return i18n::Text("Wrecked");
    case Refusal::kRidden: return i18n::Text("In use");
    case Refusal::kNoBay: return i18n::Text("No free docking bay");
    case Refusal::kTooLow: return i18n::Text("Airship too low");
    case Refusal::kDocked: return i18n::Text("Already docked");
    case Refusal::kHeld: return i18n::Text("Held by a crane or the UFO");
    case Refusal::kOnFerry: return i18n::Text("Aboard a ship");
    case Refusal::kLaden: return i18n::Text("Vehicles aboard");
    default: return {};
    }
}

// How far off it is, game units in, as the driving HUD's units go.
inline std::string DistanceText(float units, bool imperial)
{
    const float metres = units / 70.0F;
    if (imperial) {
        const float feet = metres * 3.28084F;
        return feet < 1000.0F ? i18n::Format("{:.0f} ft", feet) : i18n::Format("{:.1f} mi", feet / 5280.0F);
    }
    return metres < 1000.0F ? i18n::Format("{:.0f} m", metres) : i18n::Format("{:.1f} km", metres / 1000.0F);
}

// An owned vehicle's row: where it is, or why it cannot come.
inline menu::Option DescribeRecall(std::string name, std::string where, Refusal why)
{
    if (why == Refusal::kNone) return {.label = std::move(name), .cost = std::move(where)};
    return {.label = std::move(name), .cost = RefusalText(why), .note = i18n::Format("Where it is: {}", where), .enabled = false};
}

// The last row: the owned vehicles out of the game's memory (Owned.cpp Keep), which nothing can name or move.
inline menu::Option DescribeOutOfReach(std::size_t count)
{
    return {.label = i18n::Format("Other vehicles out of reach: {}", count), .note = i18n::Text("Go near a vehicle once to recall it later."), .enabled = false};
}

inline float Ease(float x)
{
    x = std::clamp(x, 0.0F, 1.0F);
    return x * x * (3.0F - 2.0F * x);
}

inline Vec3 PathAt(float time)
{
    const float t = std::clamp(time, kStart, kDocked);
    const int i = std::min(static_cast<int>(t), static_cast<int>(kPath.size()) - 2);
    const float u = t - static_cast<float>(i);
    const auto key = [](int k) { return kPath[static_cast<std::size_t>(std::clamp(k, 0, static_cast<int>(kPath.size()) - 1))]; };
    const auto along = [&](std::size_t axis) {
        const float a = key(i - 1)[axis], b = key(i)[axis], c = key(i + 1)[axis], d = key(i + 2)[axis];
        return b + 0.5F * u * (c - a + u * (2.0F * a - 5.0F * b + 4.0F * c - d + u * (3.0F * (b - c) + d - a)));
    };
    return {0, along(0), along(1)};
}

// How far down the arm is, 0..1.
inline float ArmDown(float time) { return time < kGrip ? Ease(time / kArmDown) : 1.0F - Ease((time - kGrip) / (kArmUp - kGrip)); }

inline float Folded(float time) { return Ease((time - kFoldFrom) / (kFoldTo - kFoldFrom)); }

inline DockMove::Key MoveAt(const DockMove& move, float time)
{
    const auto next = std::ranges::upper_bound(move.keys, time, {}, &DockMove::Key::time);
    if (next == move.keys.begin()) return move.keys.front();
    if (next == move.keys.end()) return move.keys.back();
    const auto &a = next[-1], &b = *next;
    const float u = (time - a.time) / (b.time - a.time);
    return {time, std::lerp(a.deg, b.deg, u), std::lerp(a.y, b.y, u), std::lerp(a.z, b.z, u)};
}

// What is heard as the clock passes `time` docking (way 1) or leaving (-1): FO4's own docking sounds (Fallout4.esm SNDRs).
enum class Part : std::uint8_t { kArm, kHook, kWings };
struct Cue {
    int way = 1;
    float time = 0;
    Part part = Part::kArm;
    std::uint32_t sound = 0;
};
inline constexpr std::uint32_t kAlarmA = 0x1886E1, kAlarmB = 0x1886E4, kArmExtend = 0x1886E7, kArmRelease = 0x1886EB, kHookSlide = 0x1886F2, kWingsTurn = 0x1886F5;
inline constexpr std::array<Cue, 10> kCues{{{1, kStart, Part::kArm, kAlarmA}, {1, kStart, Part::kArm, kArmExtend}, {1, 5.2F, Part::kHook, kHookSlide},
    {1, kFoldFrom, Part::kWings, kWingsTurn}, {1, kGrip, Part::kArm, kArmRelease}, {-1, kDocked, Part::kArm, kAlarmB}, {-1, kDocked, Part::kArm, kArmExtend},
    {-1, kFoldTo, Part::kWings, kWingsTurn}, {-1, kGrip, Part::kArm, kArmRelease}, {-1, 8.0F, Part::kHook, kHookSlide}}};

inline bool Passes(const Cue& cue, float from, float to) { return cue.way > 0 ? from <= cue.time && cue.time < to : from >= cue.time && cue.time > to; }

// The turn (radians) the rotors still have to run down, from `rate` rad/s at kStart to rest as the wings fold.
inline float SpinLeft(float time, float rate)
{
    const float left = std::max(kFoldFrom - time, 0.0F);
    return rate * left * left / (2.0F * kFoldFrom);
}

inline bool HasDavits(const Config& c) { return c.editorId == "B21_Veh_Constitution"; }
inline bool Takes(const Dock& dock, const Docking& docking) { return dock.davit == docking.davit && (dock.deck || dock.roof == docking.roof); }

inline std::span<const Dock> DocksOf(const Config& c)
{
    if (c.airship) return c.airship->docks;
    if (IsCarrier(c)) return c.boat->ferry->docks;
    if (HasDavits(c)) {
        static const std::array stern{Dock{.at = {{0, -1398, 747.5F}, 90.0F * kDegToRad}, .exit = {0, -1110, 853}, .davit = true}};
        return stern;
    }
    return {};
}

// A launch deck's aircraft flies straight off ahead, so one moored at `other`, ahead of it within this much to either side,
// is in its way.
inline constexpr float kLaunchLane = 700.0F;
inline bool InLaunchPath(const Dock& from, const Dock& other)
{
    const Vec3 local = RotateZ(-from.at.heading).ApplyInverse(other.at.at - from.at.at);
    return local.y > 1.0F && std::abs(local.x) < kLaunchLane;
}

// Whether a vehicle stands on the dock on its wheels, landing from astern and leaving ahead; and how high over the ship's
// origin it must then be flown in from, over all that is built on it.
inline bool Stands(const Dock& dock, const Docking& docking) { return dock.deck || docking.roof; }
inline float TopOf(const Config& c) { return c.airship ? c.airship->hullMax.z : c.boat->ferry->houseMax.z; }

// The side (1 right, -1 left, from its nose-out heading) a level vehicle comes in from; 0 for one that comes up from below.
inline float SideOf(const Dock& dock, const Docking& docking)
{
    if (!docking.level || dock.deck) return 0.0F;
    return RotateZ(-dock.at.heading).ApplyInverse(dock.exit - dock.at.at).x > 0 ? -1.0F : 1.0F;
}

// Its heading there, in the airship's frame: splayed about the arm's grip.
inline float HeadingOf(const Dock& dock, const Docking& docking) { return dock.at.heading + SideOf(dock, docking) * docking.splayDeg * kDegToRad; }

// At the bottom of the winch the rowboat drifts clear of the stern before its oars swing out.
inline constexpr float kSternWaterline = 406.0F, kDrift = 3.0F, kDavitReach = 500.0F, kDavitDrop = 152.0F;

// Where a vehicle whose model point `mark` sits on the dock has its origin, in the airship's frame. A level one's mark is
// that of one coming in from the right. `leaving` is a roof one's take-off.
inline Vec3 Place(const Dock& dock, const Docking& docking, float time, bool leaving = false)
{
    if (dock.davit) {
        const float lift = Ease((time - kDrift) / (kDocked - kDrift));
        return {dock.at.at.x, std::lerp(-1700.0F, dock.at.at.y, Ease(time / kDrift)), std::lerp(kSternWaterline - docking.mark.z, dock.at.at.z, lift)};
    }
    if (Stands(dock, docking)) {
        const float left = 1.0F - Ease(time / kDocked), along = dock.deck ? kDeckAlong : kRoofAlong;
        return dock.at.at + RotateZ(-dock.at.heading).Apply(Vec3{0, (leaving ? along : -along) * left * left, kRoofUp * left} - (dock.deck ? Vec3{} : docking.mark));
    }
    const float side = SideOf(dock, docking);
    Vec3 mark = docking.mark, path = PathAt(time);
    if (side != 0) {
        const float left = 1.0F - Ease(time / kGrip);
        // A splayed one's nose already points clear of the boarding deck.
        path = {docking.splayDeg > 0 ? 0.0F : side * kLevelAside * left, kLevelAhead * left, 0};
        mark.x *= side;
    }
    return dock.at.at + RotateZ(-dock.at.heading).Apply(kGripPoint) + RotateZ(-HeadingOf(dock, docking)).Apply(path - mark - kGripPoint);
}

}
