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

// What the raised arm grips, from the dock.
inline constexpr Vec3 kGripPoint{0, -640, 430};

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

// The side (1 right, -1 left, from its nose-out heading) a level vehicle comes in from; 0 for one that comes up from below.
inline float SideOf(const Dock& dock, const Docking& docking)
{
    if (!docking.level) return 0.0F;
    return RotateZ(-dock.at.heading).ApplyInverse(dock.exit - dock.at.at).x > 0 ? -1.0F : 1.0F;
}

// Its heading there, in the airship's frame: splayed about the arm's grip.
inline float HeadingOf(const Dock& dock, const Docking& docking) { return dock.at.heading + SideOf(dock, docking) * docking.splayDeg * kDegToRad; }

// Where a vehicle whose model point `mark` sits on the dock has its origin, in the airship's frame. A level one's mark is
// that of one coming in from the right.
inline Vec3 Place(const Dock& dock, const Docking& docking, float time)
{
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
