#pragma once

#include "RiderRules.h"

// A rider's own pistol, fired one-handed from the saddle (RideGun.cpp): the right arm aims it, the left hand stays on
// its grip. Pure math; RiderSolve.h poses the arm.
namespace vehicles::ridegun {

// The right arm's reach from the rider's facing: radians of yaw (to the right positive) and pitch (up positive).
// Behind the left shoulder it cannot point the gun at all.
inline constexpr float kAimLeft = 60.0F * kDegToRad, kAimRight = 150.0F * kDegToRad, kAimUp = 50.0F * kDegToRad, kAimDown = 45.0F * kDegToRad;
// How far a gun turns from the way its holder faces, each way (radians).
struct AimReach {
    float left, right, up, down;
};
inline constexpr AimReach kArmReach{kAimLeft, kAimRight, kAimUp, kAimDown};

// The way the gun points for a target the way `toward` goes from the rider (world, any length), the rider facing
// `forward` and `right` (unit, world): the target's own way, held inside the arm's reach.
inline Vec3 AimWithin(Vec3 toward, Vec3 forward, Vec3 right, const AimReach& reach = kArmReach)
{
    const Vec3 up = Cross(right, forward);
    const float ahead = Dot(toward, forward), side = Dot(toward, right), rise = Dot(toward, up);
    const float yaw = std::clamp(std::atan2(side, ahead), -reach.left, reach.right);
    const float pitch = std::clamp(std::atan2(rise, std::hypot(ahead, side)), -reach.down, reach.up);
    return (forward * std::cos(yaw) + right * std::sin(yaw)) * std::cos(pitch) + up * std::sin(pitch);
}

// Third person: the body turns at the waist with the aim (pose::Pose::twist's sense, the right shoulder forward), a
// share of the aim's yaw, so a shot to the side or behind comes from a shoulder turned that way.
inline constexpr float kTwistShare = 0.35F, kAimTwistMax = 40.0F * kDegToRad;
inline float AimTwist(Vec3 toward, Vec3 forward, Vec3 right)
{
    return std::clamp(-kTwistShare * std::atan2(Dot(toward, right), Dot(toward, forward)), -kAimTwistMax, kAimTwistMax);
}

// Third person: the head turns on from the twisted chest (`twist`, the body's turn about `up`) toward the aim, a share
// of the yaw left and of the pitch, held to what a seated rider's neck turns: the rider looks along the gun ("head/body
// should move a little to the target", 2026-12-09 play test). The turn about the neck.
inline constexpr float kLookShare = 0.7F, kLookYawMax = 50.0F * kDegToRad, kLookPitchMax = 25.0F * kDegToRad;
inline Basis HeadLook(Vec3 toward, Vec3 forward, Vec3 right, Vec3 up, float twist)
{
    const float ahead = Dot(toward, forward), side = Dot(toward, right);
    const float yaw = std::clamp(kLookShare * (std::atan2(side, ahead) + twist), -kLookYawMax, kLookYawMax);
    const float pitch = std::clamp(kLookShare * std::atan2(Dot(toward, up), std::hypot(ahead, side)), -kLookPitchMax, kLookPitchMax);
    return Compose(AxisRotation(AxisRotation(up, twist - yaw).Apply(right), pitch), AxisRotation(up, -yaw));
}

// The arm reaches toward the target this share of its length: a pistol held out, the elbow a little bent.
inline constexpr float kAimStretch = 0.96F;

// Only the firing arm may leave the seat pose. Wrist travel and pitch follow the timing of the first- and
// third-person pistol WPNFireSingleReady clips, relative to the rider's current aim.
struct ShotMotion {
    float back = 0, lift = 0, pitch = 0, slide = 0, roll = 0;
};

inline ShotMotion FiringPose(float seconds, bool first)
{
    static constexpr ShotMotion firstPerson[] = {
        {}, {4.8F, -0.9F, 7.7F, 3.6F}, {4.7F, -1.2F, 10.2F, 5}, {4.5F, -0.9F, 6.6F, 4.8F}, {3.9F, -0.5F, 2.7F, 3},
        {3.1F, -0.4F, 1.9F}, {2.1F, -0.2F, 1.3F}, {1.2F, -0.1F, 0.8F}, {0.5F, 0, 0.3F}, {}};
    static constexpr ShotMotion thirdPerson[] = {
        {}, {0.6F, 0.3F, 16.6F, 3.6F}, {2.4F, 1.5F, 5.4F, 5}, {2.2F, 0.7F, 1.6F, 4.8F}, {2.1F, 0.2F, -0.2F, 3},
        {1.8F, -0.3F, -1.1F}, {1.5F, -0.7F, -1.5F}, {1.1F, -1, -1.7F}, {0.7F, -1, -1.2F}, {0.3F, -0.9F, -0.2F},
        {0.1F, -0.8F, -0.4F}, {0, -0.5F, -0.1F}, {0, -0.2F, 0.2F}, {}};
    const float frame = seconds * 30.0F;
    if (frame >= (first ? std::size(firstPerson) : std::size(thirdPerson)) - 1) return {};
    const auto i = static_cast<std::size_t>(frame);
    const auto* clip = first ? firstPerson : thirdPerson;
    const auto& a = clip[i];
    const auto& b = clip[i + 1];
    const float t = frame - static_cast<float>(i);
    return {std::lerp(a.back, b.back, t), std::lerp(a.lift, b.lift, t), std::lerp(a.pitch, b.pitch, t) * kDegToRad, std::lerp(a.slide, b.slide, t)};
}

// How a pistol sits in the right hand (RArm_Hand's axes): its WEAPON bone's turn (columns: the gun's right, barrel and
// up) and place, constant through every vanilla pistol clip (sampled from weapon/pistol/player/sneakwpnidleready.hkx
// and _1stperson 44pistol/wpnidleready.hkx). The first-person hands are bigger, so the gun sits further out in them.
inline constexpr Basis kGunInHand{{-0.1207F, 0.9868F, 0.1073F}, {0.9905F, 0.1128F, 0.0771F}, {0.0640F, 0.1156F, -0.9914F}};
inline constexpr Vec3 kGunInHandThird{6.389F, -2.098F, -3.132F}, kGunInHandFirst{9.251F, -1.595F, -4.800F};
// The pistol grip the fingers close round (radius, game units).
inline constexpr float kGunGripRadius = 1.6F;

// Seconds from one shot to the next: the weapon's attack delay over its speed. A semi-automatic gun's own rate is in
// its fire animation, which a rider does not play, so it gets a floor (B21_DualWield's rule for its left gun).
inline constexpr float kSemiAutoSeconds = 0.2F;
inline float ShotInterval(float attackDelay, float speed, bool automatic)
{
    if (speed > 0) attackDelay /= speed;
    if (automatic) return attackDelay > 0 ? attackDelay : kSemiAutoSeconds;
    return std::max(attackDelay, kSemiAutoSeconds);
}

inline constexpr float kReloadSeconds = 1.5F;

inline bool Reloads(std::uint32_t loaded, std::uint32_t available, bool manual)
{
    return available > loaded && (manual || loaded == 0);
}

// Keep the steering hand on the bars. The firing hand brings the pistol in, dips to the belt and returns to aim.
inline ShotMotion ReloadPose(float remaining, bool first)
{
    const float t = 1.0F - remaining / kReloadSeconds;
    const auto blend = [t](float start, float end) {
        const float u = std::clamp((t - start) / (end - start), 0.0F, 1.0F);
        return u * u * (3.0F - 2.0F * u);
    };
    const float fold = blend(0.06F, 0.32F) - blend(0.74F, 1.0F);
    const float dip = blend(0.32F, 0.54F) - blend(0.59F, 0.75F);
    return {fold * 15.0F, 4.0F * fold - (first ? 12.0F : 23.0F) * dip,
        (32.0F * fold - 20.0F * dip) * kDegToRad, 0, -45.0F * fold * kDegToRad};
}

// The player's pistol stays up this long after the trigger and the aim are let go, then the hand goes back to the bars.
inline constexpr float kHoldSeconds = 3.0F;

}
