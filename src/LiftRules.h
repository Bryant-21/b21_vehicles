#pragma once

#include "HookRules.h"
#include "TrailerRules.h"
#include "WreckRules.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <optional>
#include <vector>

// A parked vehicle on a crane's hook or in the UFO's beam, the engine-free half (Lift.inl drives it). Its body is keyframed, so it
// is set in its place every frame, as a ferry's cargo is: level, the middle of its top under the hook, turning with it.
// Let go, it comes down as a wreck does (WreckRules.h), but upright, to rest as a parked vehicle. Game units and seconds.
namespace vehicles::lift {

enum class Refusal : std::uint8_t { kNone, kTooBig, kRidden, kDocked, kCovered, kTooHeavy };

// Liberty Prime is a flagship too, so check the mech exception first.
inline bool Liftable(const Config& load, bool allowMech)
{
    if (load.mech) return allowMech;
    return !load.airship && load.buildClass != BuildClass::kFlagship && !(load.boat && load.boat->ferry);
}

// `box`: LoadBox. `god`: god mode. `covered`: something solid stands between it and the hook (a carport's roof).
inline Refusal RefusalOf(const Hook& hook, const Config& load, const Box& box, bool ridden, bool docked, bool covered, bool god = false)
{
    const float width = std::min(box.max.x - box.min.x, box.max.y - box.min.y);
    const bool winchMech = load.mech && hook.maxMechHeight > 0.0F;
    const float maxHeight = winchMech ? hook.maxMechHeight : hook.maxHeight;
    if (!Liftable(load, winchMech || (god && hook.beam)) || width > hook.maxWidth || box.max.z - box.min.z > maxHeight) return Refusal::kTooBig;
    if (!hook.classes.empty() && std::ranges::find(hook.classes, load.buildClass) == hook.classes.end()) return Refusal::kTooHeavy;
    if (docked) return Refusal::kDocked;
    if (ridden) return Refusal::kRidden;
    return covered ? Refusal::kCovered : Refusal::kNone;
}

// A vehicle's bounds, in its frame, with its trailer's behind it.
inline Box LoadBox(Box box, const Trailer* trailer, const Box& trailerBox)
{
    if (!trailer) return box;
    const Pose behind = ParkedPose({}, 0.0F, *trailer);
    for (int i = 0; i < 8; ++i) {
        const Vec3 p = behind.origin + behind.rotation.Apply({(i & 1 ? trailerBox.max : trailerBox.min).x, (i & 2 ? trailerBox.max : trailerBox.min).y,
                                           (i & 4 ? trailerBox.max : trailerBox.min).z});
        box.min = {std::min(box.min.x, p.x), std::min(box.min.y, p.y), std::min(box.min.z, p.z)};
        box.max = {std::max(box.max.x, p.x), std::max(box.max.y, p.y), std::max(box.max.z, p.z)};
    }
    return box;
}

// The heading a load keeps against the hook's, from the one it was `found` at: the same, unless its long side would reach into
// the crane (Hook::maxWidth); then that goes across the boom, the shorter way round.
inline float HangTurn(float found, const Box& box, float maxWidth)
{
    const float width = box.max.x - box.min.x, length = box.max.y - box.min.y;
    if (std::max(width, length) <= maxWidth) return found;
    const float across = length >= width ? kPi * 0.5F : 0.0F;
    return across + std::round((found - across) / kPi) * kPi;
}

// Where the load's origin is with its top `gap` under the hook.
inline Vec3 HangAt(Vec3 hook, float heading, const Box& box, float gap)
{
    const Vec3 middle = box.Middle();
    return hook - kUp * gap - RotateZ(-heading).Apply({middle.x, middle.y, box.max.z});
}

// How fast a crane draws its load up to kMinHang, how fast either turns it (rad/s) and levels it (1/s).
inline constexpr float kHoistSpeed = 120.0F, kTurnRate = 0.8F, kLevels = 2.0F;

struct Hang {
    float gap = 0, turn = 0;
    // What it still is from where it will hang: its place, its heading, and its lean off level.
    Vec3 lag;
    float turnLag = 0;
    Basis tilt;
};
struct Stand {
    Vec3 at;
    float heading = 0;
    Basis axes;
};

inline Hang Take(const Hook& config, Vec3 hook, float hookHeading, const Box& box, Vec3 at, const Basis& axes)
{
    const float heading = UprightHeading(axes), found = std::remainder(heading - hookHeading, 2.0F * kPi);
    Hang h{.gap = config.beam ? hook::kBeamHang : hook::kMinHang, .turn = HangTurn(found, box, config.maxWidth)};
    h.lag = at - HangAt(hook, heading, box, h.gap);
    h.turnLag = std::remainder(found - h.turn, 2.0F * kPi);
    h.tilt = Compose(RotateZ(heading), axes);
    return h;
}

inline Stand Step(Hang& h, const Hook& config, Vec3 hook, float hookHeading, const Box& box, float dt)
{
    const float far = h.lag.Length(), step = (config.beam ? hook::kBeamReelSpeed : kHoistSpeed) * dt;
    h.lag = far > step ? h.lag * ((far - step) / far) : Vec3{};
    h.turnLag = Approach(h.turnLag, 0.0F, kTurnRate * dt);
    h.tilt = wreck::Toward(h.tilt, {}, 1.0F - std::exp(-kLevels * dt));
    const float heading = std::remainder(hookHeading + h.turn + h.turnLag, 2.0F * kPi);
    return {HangAt(hook, heading, box, h.gap) + h.lag, heading, Compose(RotateZ(-heading), h.tilt)};
}

// How far under its carrier's origin the bottom of a load hangs, its hook `hookDepth` under that origin.
inline float Below(float hookDepth, const Hang& h, const Box& box) { return hookDepth + h.gap + box.max.z - box.min.z; }

// The hook itself jumped (an unstuck, a cell change), more than its carrier flies in a frame however long.
inline bool Jumped(float moved, float dt)
{
    constexpr float kFastest = 8000.0F;
    return moved > std::max(hook::kSlipDistance, kFastest * dt);
}

// The least height a hung load's bottom may have: on the highest land under it, and on what is under most of it (a road, a
// deck, a roof), so a post or a tree under one corner does not lift it. `solid`: what the picks from its own top down to its
// bottom met, of `picks`.
inline std::optional<float> Floor(std::vector<float> solid, std::size_t picks, std::optional<float> land)
{
    const std::size_t most = picks / 2;
    if (solid.size() <= most) return land;
    std::ranges::sort(solid, std::ranges::greater{});
    return land ? std::max(*land, solid[most]) : solid[most];
}

// Where a vehicle let go at `origin` would stand: its origin's height over where it is and its axes, in the frame turned to
// its heading. `ground(x, y, top)` as ChooseRest's, to any depth; `over`: a hover car's height. None with nothing under it.
template <class Ground>
std::optional<UnstuckPlace> RestUnder(const Box& box, Ground&& ground, float over = 0.0F)
{
    if (auto place = ChooseRest(box, ground, over)) return place;
    const Vec3 middle = box.Middle();
    const std::optional<float> under = ground(middle.x, middle.y, box.max.z);
    if (!under) return std::nullopt;
    // It stands there already; or part of what is under it is not known, and it goes by its middle.
    const float gap = box.min.z - (*under + over);
    return UnstuckPlace{{0, 0, gap <= kRestAbove && gap >= -kRestBelow ? 0.0F : -gap}, {}};
}
}
