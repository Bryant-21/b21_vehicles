#pragma once

#include "VehicleRules.h"

#include <array>
#include <cmath>
#include <optional>

// A crane's hook (catalog `hook`, Vehicles.cpp UpdateHook): the fire key takes hold of the loose object under the hook
// point, the next press lets it go. The load follows the hook by its velocity, with no joint, its spin damped, so it
// rides under the hook as the boom luffs and the house slews and is still pushed back by what it meets. The crane does
// not feel its weight. Places in game units, speeds in Havok's m/s.
namespace vehicles::hook {

// The picks start this far over the hook point, so an object touching the hook is found.
inline constexpr float kPickAbove = 20.0F;
// The least the load's origin hangs under the hook point: one taken from right at the hook still clears it.
inline constexpr float kMinHang = 20.0F;
// The load closes its gap to where it hangs over this long, never faster than kCatchUp (m/s): one caught on something
// is not flung.
inline constexpr float kFollowSeconds = 0.2F;
inline constexpr float kCatchUp = 8.0F;
// Its spin dies away at this rate (1/s), so it settles instead of twirling on the hook.
inline constexpr float kSpinDamping = 3.0F;
// The hook lets go of a load held this far from where it hangs (caught while the hook went on), and of one when the
// hook itself jumps that far in a frame (unstuck, a cell change): game units.
inline constexpr float kSlipDistance = 400.0F;

// Where to look for a load, each pick's start and end: straight down from just over the hook point, and four lines a
// third of `reach` out round it, `reach` deep.
inline std::array<std::array<Vec3, 2>, 5> Picks(Vec3 at, float reach)
{
    const float out = reach / 3.0F;
    const std::array<Vec3, 5> offsets{Vec3{}, Vec3{out, 0, 0}, Vec3{-out, 0, 0}, Vec3{0, out, 0}, Vec3{0, -out, 0}};
    std::array<std::array<Vec3, 2>, 5> picks;
    for (std::size_t i = 0; i < picks.size(); ++i) picks[i] = {at + offsets[i] + kUp * kPickAbove, at + offsets[i] - kUp * reach};
    return picks;
}

// How far under the hook point the load's origin hangs: as far as it was when taken, from kMinHang to the reach.
inline float HangOf(float hookZ, float loadZ, float reach) { return std::clamp(hookZ - loadZ, kMinHang, std::max(kMinHang, reach)); }

// The load's velocity: the hook's own, plus closing `gap` (from the load to where it hangs, metres) over kFollowSeconds,
// that part capped at kCatchUp.
inline Vec3 FollowVelocity(Vec3 gap, Vec3 hookVelocity)
{
    Vec3 closing = gap * (1.0F / kFollowSeconds);
    if (const float speed = closing.Length(); speed > kCatchUp) closing = closing * (kCatchUp / speed);
    return hookVelocity + closing;
}

// Its spin `dt` later.
inline Vec3 DampedSpin(Vec3 spin, float dt) { return spin * std::exp(-kSpinDamping * dt); }

// The hook lets go: the load is `gap` from where it hangs, or the hook moved `jump` since the last frame (game units).
inline bool Slipped(float gap, float jump) { return gap > kSlipDistance || jump > kSlipDistance; }

// A beam (`hook.beam`) draws its load up at kBeamReelSpeed (game units/s) to kBeamHang under the node, clear of the
// saucer's belly; one taken closer stays where it was.
inline constexpr float kBeamReelSpeed = 250.0F;
inline constexpr float kBeamHang = 120.0F;

// The light of a beam (tools/make_beam.py): its model is kBeamModel long. It is let down and drawn up in kBeamOut seconds, shows
// while it has a load, and for kBeamFlash on a press that takes nothing, so the player sees where it looks.
inline constexpr float kBeamModel = 1000.0F, kBeamOut = 0.3F, kBeamFlash = 1.5F;

// The model's stretch along its length for a beam let `out` (0..1) toward a ground `ground` under the node, `reach` deep at most
// and a little into the ground, as its foot fades; 0: not seen (shut, or the saucer stands on the ground).
inline float BeamStretch(float out, std::optional<float> ground, float reach)
{
    constexpr float kShortest = 30.0F, kPast = 1.08F;
    const float deep = std::min(ground.value_or(reach), reach);
    return out <= 0.0F || deep < kShortest ? 0.0F : deep * kPast * std::min(out, 1.0F) / kBeamModel;
}

// How far under the node a beam's load hangs `dt` later.
inline float Reeled(float hang, float dt) { return hang > kBeamHang ? std::max(kBeamHang, hang - kBeamReelSpeed * dt) : hang; }
}
