#pragma once

#include "RiderRules.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <vector>

// A vehicle wrecked off the ground comes down (WreckFall.inl moves it: a wreck's body is a static with no motion of its
// own, so Havok cannot). Pure rules; game units and seconds.
namespace vehicles::wreck {
// With nothing nearer than this under its bottom a wreck hangs. A driven vehicle dies with its suspension and bumps under
// it, and the wreck models reach up to 60 under their vehicles.
inline constexpr float kHangs = 15.0F;
// Steeper than this it would slide off what holds it up.
inline constexpr float kSteepest = 0.7F;

// The height over its origin and the slope a flat-bottomed wreck comes to rest at on `points`, whose middle is `middle`: the plane
// fitted to them where they are near one, however steep; else the face of their upper hull over the middle, as a thing dropped
// on rough ground tips until three points hold it. A point that would hold it up too steeply (a pole, a tree, a wall's top
// under one end) is passed through, the highest first.
// shortcut: such a thing then stands through the wreck; slide the wreck off it if that looks bad in game.
inline GroundFit RestOn(std::vector<Vec3> points, Vec3 middle)
{
    if (const auto fit = FitGround(points); fit.worst <= kUnstuckBump) return fit;
    std::ranges::sort(points, {}, &Vec3::z);
    for (; points.size() >= 3; points.pop_back()) {
        std::optional<GroundFit> held;
        float height = 0;
        for (std::size_t i = 0; i < points.size(); ++i)
            for (std::size_t j = i + 1; j < points.size(); ++j)
                for (std::size_t k = j + 1; k < points.size(); ++k) {
                    const Vec3 a = points[i], u = points[j] - a, v = points[k] - a, p = middle - a;
                    const float area = u.x * v.y - u.y * v.x;
                    if (std::abs(area) < 1.0F) continue;
                    const float s = (p.x * v.y - p.y * v.x) / area, t = (u.x * p.y - u.y * p.x) / area;
                    if (s < -0.001F || t < -0.001F || s + t > 1.001F) continue;
                    const GroundFit face{{middle.x, middle.y, a.z + u.z * s + v.z * t}, (u.z * v.y - v.z * u.y) / area, (v.z * u.x - u.z * v.x) / area};
                    const auto slope = [](const GroundFit& f) { return std::hypot(f.slopeX, f.slopeY); };
                    // Two faces meet over the middle: the flatter.
                    if (held && (face.middle.z < height - 0.1F || (face.middle.z < height + 0.1F && slope(face) >= slope(*held)))) continue;
                    held = face;
                    height = face.middle.z;
                }
        if (held && std::hypot(held->slopeX, held->slopeY) <= kSteepest) return *held;
    }
    return points.empty() ? GroundFit{middle} : GroundFit{{middle.x, middle.y, points.front().z}};
}

// What is under a wreck, in the frame turned to its heading with its origin where it is now.
struct Under {
    // Nothing holds it.
    bool hangs = false;
    // Ground was found under all of it (part of it can be over a cell that is not loaded).
    bool known = false;
    // The ground is near a plane.
    bool smooth = false;
    // Its origin's height at rest, and its axes there.
    float rest = 0;
    Basis axes;
};

// `box`: the vehicle's bounds, whose bottom its wreck models share; for an aircraft only the part it stands on
// (LevelFootprint), not its rotor disc or wings. `up`: the wreck's up, in the same frame. `ground(x, y, top)`: as
// ChooseRest's. None with no ground known under its middle.
template <class Ground>
std::optional<Under> UnderWreck(const Box& box, Vec3 up, Ground&& ground, bool rotor = false)
{
    const Vec3 middle = box.Middle();
    std::vector<Vec3> hits;
    bool held = false;
    const auto samples = FootprintSamples(box);
    for (const auto s : samples) {
        const auto height = ground(s.x, s.y, box.max.z);
        if (height) hits.push_back({s.x, s.y, *height});
        held |= height && s.x == middle.x && std::abs(s.y - middle.y) < 0.5F;
    }
    if (!held) return std::nullopt;
    const float highest = std::ranges::max(hits, {}, &Vec3::z).z;
    // On its side or roof it rests on that, its origin up where its bottom is.
    const float bottom = up.z >= 0.5F ? box.min.z : -std::max({box.max.z, box.max.x, -box.min.x});
    const auto fit = RestOn(hits, middle);
    const bool known = hits.size() == samples.size();
    // A branch brushing the edge of a gunship cannot support its hull. Use the same support plane it lands on.
    const bool hangs = highest < bottom - kHangs || (rotor && known && fit.At(0, 0) < bottom - kHangs);
    return Under{hangs, known, FitGround(hits).worst <= kUnstuckBump, fit.At(0, 0) - box.min.z, UprightOn(fit)};
}

// The turn from `from` to `to`, `share` of the way round.
inline Basis Toward(const Basis& from, const Basis& to, float share)
{
    if (share >= 1.0F) return to;
    const Basis turn = Compose(to, Transposed(from));
    const float angle = std::acos(std::clamp((turn.c0.x + turn.c1.y + turn.c2.z - 1.0F) * 0.5F, -1.0F, 1.0F));
    Vec3 axis = Unit({turn.c1.z - turn.c2.y, turn.c2.x - turn.c0.z, turn.c0.y - turn.c1.x});
    // Half a turn has no axis to read off it: it rolls over.
    if (axis.Length() < 0.5F) axis = from.c1;
    return Compose(AxisRotation(axis, angle * share), from);
}

inline constexpr float kGravity = 9.8F * kHavokToGame;
// The fastest it falls (60 m/s), and sinks.
inline constexpr float kFastest = 60.0F * kHavokToGame, kSinks = 250.0F;
// How fast the air takes its way off it, and water its speed, a second. The player gets out where it was hit and has to
// find it again, inside the loaded cells.
inline constexpr float kAirDrag = 0.8F, kWaterDrag = 3.0F;
// It turns over as it falls, nose down and to one side, slowing: about 50 degrees in all. Under kShortDrop it only drops.
inline constexpr float kTumble = 0.5F, kTumbleFades = 0.5F, kShortDrop = 300.0F;
// It comes round to the lie of the ground over the last of its way down.
inline constexpr float kRightsIn = 0.6F;

struct Fall {
    Vec3 at;
    Basis axes;
    Vec3 velocity;
    // Right-handed, the world's axes, radians a second.
    Vec3 spin;
    bool wet = false;
};

// `velocity`: the vehicle's own, game units a second. `drop`: how far it has to fall. `side`: 1 or -1.
inline Fall Begin(Vec3 at, const Basis& axes, Vec3 velocity, float drop, float side, bool wet)
{
    const Vec3 spin = wet || drop < kShortDrop ? Vec3{} : axes.Apply({-kTumble, 0.5F * side * kTumble, 0});
    return {at, axes, velocity, spin, wet};
}

// Seconds until something falling `drop` at `down` (its speed down) gets there.
inline float SecondsDown(float drop, float down, bool wet)
{
    if (drop <= 0.0F) return 0.0F;
    return wet ? drop / std::max(down, kSinks) : (std::sqrt(down * down + 2.0F * kGravity * drop) - down) / kGravity;
}

// One frame. `rest`: the height its origin comes to rest at, here; `axes`: how it lies there (both the world's). The speed
// down it hits with once it is there, at rest; else none.
inline std::optional<float> Step(Fall& f, float rest, const Basis& axes, float dt)
{
    const float drag = std::exp(-(f.wet ? kWaterDrag : kAirDrag) * dt);
    f.velocity.x *= drag;
    f.velocity.y *= drag;
    f.velocity.z = f.wet ? -kSinks + (f.velocity.z + kSinks) * drag : std::max(f.velocity.z - kGravity * dt, -kFastest);
    if (const float left = SecondsDown(f.at.z - rest, -f.velocity.z, f.wet); left < kRightsIn) {
        f.axes = Toward(f.axes, axes, std::min(1.0F, dt / std::max(left, dt)));
    } else if (const float turn = f.spin.Length() * dt; turn > 0.0F) {
        f.axes = Compose(AxisRotation(Unit(f.spin), turn), f.axes);
        f.spin = f.spin * std::exp(-kTumbleFades * dt);
    }
    f.at = f.at + f.velocity * dt;
    if (f.at.z > rest) return std::nullopt;
    f.at.z = rest;
    f.axes = axes;
    return std::max(0.0F, -f.velocity.z);
}

// Which wrecks come down: this mod's own vehicles, wrecked. Not an airship (its wreck hangs where the ship was). A mech's is down
// on the ground by its own fall (StepMechFalls), and is laid on a slope as any. The world's own wrecks have no catalog entry of their own and never get here.
inline bool ComesDown(const Config& config) { return !config.airship && !IsCreature(config); }

// Off to the tail side of the way it is going (its nose's with no way on), past its bounds: where its riders are put out in the air,
// so it does not come down on them. From its origin, the world's axes.
inline Vec3 BehindIt(const Box& box, float heading, Vec3 velocity)
{
    constexpr float kGap = 200.0F, kStill = 70.0F;
    const Basis yaw = RotateZ(-heading);
    const Vec3 level{velocity.x, velocity.y, 0};
    const Vec3 back = yaw.ApplyInverse(level.Length() > kStill ? Unit(level) * -1.0F : yaw.c1 * -1.0F);
    const Vec3 middle = box.Middle();
    const float edge = std::abs(back.x) * (box.max.x - box.min.x) * 0.5F + std::abs(back.y) * (box.max.y - box.min.y) * 0.5F;
    return yaw.Apply({middle.x + back.x * (edge + kGap), middle.y + back.y * (edge + kGap), 0});
}
}
