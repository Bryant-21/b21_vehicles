#pragma once

#include "RideGunRules.h"

#include <array>
#include <cmath>
#include <optional>

// A two-handed gun fired from a seat: the stock at the right shoulder, the left hand on the fore-end. Pure math;
// RiderSolve.h ShoulderGun poses the arms. The gun's axes are its WEAPON bone's: right, barrel, up. Every number was
// sampled from vanilla's third-person clips (`modkit anim sample`), each gun's hold from its wpnassemblypose.hkx.
namespace vehicles::longgun {

// The way it points (radians, from the way the seat faces). To the right the hips have to turn on the seat too, as the
// chest is turned right of the barrel (kBlade).
inline constexpr ridegun::AimReach kReach{100.0F * kDegToRad, 100.0F * kDegToRad, 40.0F * kDegToRad, 35.0F * kDegToRad};

// Where the wrists sit on a gun, and which of the two ways its grip is held.
struct Hold {
    Vec3 right, left;
    // A stock's own wrist (a hunting rifle), not a pistol grip under the receiver.
    bool straight = false;
};

// A gun's hold goes by the animation keywords it carries, as its clips do (HumanRaceSubGraphData): both, when `with` is
// set. The first row that fits is the gun's.
struct Row {
    std::uint32_t keyword;
    const char* plugin;
    std::uint32_t with;
    Hold hold;
};
inline constexpr const char* kFallout4 = "Fallout4.esm";
inline constexpr Hold kStraight{{3.80F, -2.96F, 1.47F}, {-4.79F, 17.48F, 0.12F}, true}, kAssault{{2.90F, -6.54F, -2.82F}, {-5.05F, 14.13F, -4.55F}};
inline constexpr std::array<Row, 21> kRows{{
    {0x0B9560, kFallout4, 0, {{3.80F, -2.96F, 1.47F}, {-5.17F, 23.00F, -2.94F}, true}},           // AnimsCombatShotgun
    {0x166703, kFallout4, 0, {{4.07F, -3.76F, 2.36F}, {-5.41F, 16.75F, -2.36F}, true}},           // animsDoubleBarrelShotgun
    {0x0D1EB1, kFallout4, 0, {{2.91F, -6.50F, -2.82F}, {-5.04F, 14.34F, -4.89F}}},                // AnimsGaussRifle
    {0x058E37, kFallout4, 0, {{3.80F, -3.11F, 1.47F}, {-5.48F, 16.58F, -1.75F}, true}},           // AnimsHuntingRifle
    {0x01F946, kFallout4, 0, {{3.70F, -7.55F, 1.78F}, {-4.76F, 12.89F, -0.35F}, true}},           // AnimsLaserMusket
    {0x099833, kFallout4, 0x099830, {{3.66F, -7.54F, -0.08F}, {-5.22F, 14.52F, -8.86F}, true}},   // AnimsLaserBarrelRapid, AnimsLaserGripRifle
    {0x099834, kFallout4, 0x099830, {{3.66F, -7.54F, -0.08F}, {-5.22F, 14.52F, -8.86F}, true}},   // AnimsLaserBarrelSuper, AnimsLaserGripRifle
    {0x099830, kFallout4, 0, {{3.62F, -8.74F, -0.42F}, {-5.51F, 16.83F, -4.97F}, true}},          // AnimsLaserGripRifle
    {0x03655A, kFallout4, 0, {{3.84F, -7.55F, 1.45F}, {-5.59F, 12.92F, -4.12F}, true}},           // AnimsRecieverHandmadeRevolver
    {0x0723A1, kFallout4, 0, {{4.24F, -7.50F, -0.44F}, {-5.31F, 13.00F, -4.61F}, true}},          // AnimsReceiverHandmadePipeSA
    {0x0464F0, kFallout4, 0, {{3.83F, -7.56F, 0.52F}, {-5.16F, 12.94F, -4.57F}, true}},           // AnimsRecieverHandmadePipe
    {0x11BCD4, kFallout4, 0, {{2.87F, -8.44F, -3.44F}, {-5.08F, 14.19F, -4.51F}}},                // AnimsPlasmaRifle
    {0x123DBB, kFallout4, 0, {{3.81F, -4.69F, 1.47F}, {-5.45F, 10.96F, -7.30F}, true}},           // AnimsRailwayRifle
    {0x1A6AEF, kFallout4, 0, {{3.05F, 7.75F, -3.22F}, {-4.31F, 29.96F, -2.47F}}},                 // AnimsSubmachineGun
    {0x18FDD2, kFallout4, 0, {{2.65F, -8.63F, -6.58F}, {-5.03F, 14.17F, -4.55F}}},                // AnimsSyringer
    {0x02F834, "DLCCoast.esm", 0, {{4.39F, -3.71F, 2.15F}, {-4.35F, 20.14F, -1.86F}, true}},      // AnimsLeverAction
    {0x025FE6, "DLCCoast.esm", 0, {{3.85F, -4.99F, 2.16F}, {-5.29F, 18.84F, -2.88F}, true}},      // AnimsGammaRifle
    {0x00F9A7, "DLCNukaWorld.esm", 0, {{2.83F, -6.92F, -3.91F}, {-4.82F, 14.11F, -0.89F}}},       // AnimsHandmadeAssaultRifle
    {0x004183, "DLCRobot.esm", 0, {{2.91F, -6.50F, -2.82F}, {-5.04F, 14.34F, -4.89F}}},           // AnimsLightningGun
    {0x01F947, kFallout4, 0, kAssault},                                                           // AnimsGripRifleAssault
    {0x0464EF, kFallout4, 0, kStraight},                                                          // AnimsGripRifleStraight
}};

// `has(keyword, plugin)`: whether the gun carries it. A mod's gun with clips of its own and none of these is held as an
// assault rifle.
template <class Has>
constexpr const Hold& HoldOf(Has has)
{
    for (const auto& row : kRows)
        if (has(row.keyword, row.plugin) && (!row.with || has(row.with, kFallout4))) return row.hold;
    return kAssault;
}

// What a gun is to someone in a seat. A launcher or a heavy gun is held at the hip or over the shoulder with nowhere to
// put it on a bench, and its blast reaches the vehicle.
enum class Kind { kNone, kPistol, kLong };
struct Traits {
    bool gun = false, pistol = false, pistolGrip = false, heavy = false, explosive = false;
    // The radius of what its projectile goes off with; 0 = nothing that hurts.
    float blast = 0;
};
// Wider than the explosive legendary's rounds (200), narrower than a missile's (500).
inline constexpr float kBlastRadius = 250.0F;
inline constexpr Kind KindOf(const Traits& t)
{
    if (!t.gun) return Kind::kNone;
    if (t.pistol) return Kind::kPistol;
    return t.pistolGrip || t.heavy || t.explosive || t.blast > kBlastRadius ? Kind::kNone : Kind::kLong;
}

// The gun in the right hand (as ridegun::kGunInHand, which is the pistol grip's) by its stock, and the left hand under
// the fore-end in the gun's axes.
inline constexpr Basis kStockInHand{{-0.3175F, 0.9430F, 0.0987F}, {0.7654F, 0.3164F, -0.5603F}, {-0.5597F, -0.1023F, -0.8225F}};
inline constexpr Basis kLeftOnGun{{0.9071F, 0.4128F, 0.0821F}, {0.0740F, 0.0356F, -0.9967F}, {-0.4142F, 0.9101F, 0.0017F}};
inline constexpr float kForeEndRadius = 1.9F;
// The right wrist from the right shoulder, and each elbow from its own shoulder, in the gun's axes: the same in every
// vanilla clip within a unit or two, so it puts any gun's butt at the shoulder.
inline constexpr Vec3 kWristFromShoulder{3.4F, 21.7F, -9.2F};
inline constexpr Vec3 kElbows[2]{{-1.5F, 11.5F, -13.8F}, {11.6F, 5.5F, -12.6F}};

// The chest turns this far right of the barrel, which brings the left hand to the fore-end. The back takes kTwistLimit of
// the turn from the way they sit, half at the waist and half between the shoulders; hips free to turn on the seat (not
// astride) take kHipShare of it over planted feet. Radians, right positive.
inline constexpr float kBlade = 52.0F * kDegToRad, kTwistLimit = 65.0F * kDegToRad, kHipShare = 0.48F;
struct BodyTurn {
    float hips = 0, back = 0;
};
inline BodyTurn TurnFor(Vec3 toward, Vec3 forward, Vec3 right, bool hipsTurn)
{
    const float share = hipsTurn ? kHipShare : 0.0F, limit = kTwistLimit / (1.0F - share);
    const float turn = std::clamp(std::atan2(Dot(toward, right), Dot(toward, forward)) + kBlade, -limit, limit);
    return {turn * share, turn * (1.0F - share)};
}
// How far the shoulders lean over the waist into the stock, to the barrel's right and along it (units).
inline constexpr float kLeanRight = 10.0F, kLeanIn = 5.0F;
// The right shoulder is raised to the stock: the way from its collarbone's joint to it, in the gun's axes.
inline constexpr Vec3 kCollarOnGun{0.6011F, -0.7989F, 0.0343F};
// The cheek on the stock: the way from the neck joint to the head's, and the head, in the gun's axes.
inline constexpr Vec3 kNeckOnGun{0.4977F, 0.7030F, 0.5080F};
inline constexpr Basis kHeadOnGun{{0.2535F, 0.3696F, 0.8940F}, {0.0170F, 0.9223F, -0.3861F}, {-0.9671F, 0.1131F, 0.2275F}};
// Seconds from sitting to the gun at the shoulder, and back.
inline constexpr float kRaiseSeconds = 0.35F;

// The left wrist as far out as its arm (`length`) reaches: back along the barrel (unit) from `wrist` when the chest
// could not turn far enough.
inline Vec3 OnForeEnd(Vec3 shoulder, Vec3 wrist, Vec3 barrel, float length)
{
    const Vec3 to = wrist - shoulder;
    const float reach = length * 0.98F, along = Dot(to, barrel);
    if (to.Length() <= reach) return wrist;
    const float across = std::sqrt(std::max(0.0F, Dot(to, to) - along * along));
    const float kept = std::sqrt(std::max(0.0F, reach * reach - across * across));
    return wrist - barrel * std::max(0.0F, along - kept);
}

// The gun off its aim and the left hand off the fore-end, both in the gun's axes; `kick` rocks the whole upper body back.
struct Motion {
    Vec3 gun, left;
    float pitch = 0, yaw = 0, roll = 0, kick = 0;
};

struct Key {
    float at;
    Vec3 gun;
    float pitch, yaw, roll;
    // From the fore-end.
    Vec3 left;
};
template <std::size_t N>
inline Motion Sampled(const std::array<Key, N>& keys, float at)
{
    if (at <= keys.front().at || at >= keys.back().at) return {};
    std::size_t i = 0;
    while (keys[i + 1].at < at) ++i;
    const Key &a = keys[i], &b = keys[i + 1];
    float t = (at - a.at) / (b.at - a.at);
    t = t * t * (3.0F - 2.0F * t);
    Motion m;
    m.gun = a.gun + (b.gun - a.gun) * t;
    m.left = a.left + (b.left - a.left) * t;
    m.pitch = std::lerp(a.pitch, b.pitch, t) * kDegToRad;
    m.yaw = std::lerp(a.yaw, b.yaw, t) * kDegToRad;
    m.roll = std::lerp(a.roll, b.roll, t) * kDegToRad;
    return m;
}
// Shares of a reload: the machine gun's wpnreload.hkx, the magazine out, to the belt and back in, the bolt, the fore-end.
inline constexpr std::array<Key, 10> kReload{{
    {0.00F, {}, 0, 0, 0, {}},
    {0.12F, {2.3F, 1.6F, -9.5F}, -11.5F, 7.6F, -10.2F, {-7.8F, -1.2F, -6.7F}},
    {0.24F, {0.5F, 2.7F, -16.7F}, -26.3F, 11.9F, -14.0F, {-7.1F, -16.0F, 0.0F}},
    {0.36F, {-5.9F, 5.7F, -17.1F}, -27.5F, 2.6F, -20.3F, {-26.0F, -34.0F, -11.2F}},
    {0.47F, {-4.8F, 7.1F, -16.0F}, -28.1F, 6.4F, -17.0F, {-28.8F, -40.0F, -12.8F}},
    {0.58F, {3.0F, 2.5F, -15.0F}, -29.2F, 12.0F, -10.7F, {-10.0F, -14.6F, 1.0F}},
    {0.66F, {4.7F, 0.8F, -13.2F}, -27.0F, 16.0F, -5.3F, {-7.4F, -15.2F, 9.0F}},
    {0.74F, {3.2F, 0.4F, -8.8F}, -21.0F, 7.5F, -7.7F, {-14.0F, -14.0F, 5.0F}},
    {0.83F, {0.3F, 0.7F, -2.5F}, -4.1F, 1.6F, -3.2F, {-1.8F, -2.8F, -4.7F}},
    {1.00F, {}, 0, 0, 0, {}},
}};
// Seconds after a bolt gun's shot: the hunting rifle's wpnboltchargeready.hkx, where the left hand works the bolt.
inline constexpr std::array<Key, 8> kBolt{{
    {0.25F, {}, 0, 0, 0, {}},
    {0.55F, {4.6F, 5.8F, -2.5F}, -4.6F, 2.8F, 10.1F, {-2.0F, -11.2F, 1.5F}},
    {0.75F, {5.2F, 8.8F, -3.5F}, -8.4F, 2.7F, 11.6F, {-1.5F, -15.8F, 10.0F}},
    {1.00F, {7.5F, 8.9F, -3.1F}, -9.5F, 6.8F, 9.6F, {-5.4F, -11.0F, 7.5F}},
    {1.25F, {7.8F, 5.3F, -6.3F}, -19.7F, 9.1F, 5.8F, {-5.3F, -16.5F, 7.5F}},
    {1.45F, {7.4F, 4.8F, -5.6F}, -21.0F, 8.8F, 3.4F, {-5.3F, -11.0F, 6.6F}},
    {1.70F, {1.1F, 2.7F, -1.1F}, -7.4F, 1.0F, 4.1F, {-1.6F, -2.5F, -2.7F}},
    {2.00F, {}, 0, 0, 0, {}},
}};
inline constexpr float kBoltSeconds = 2.0F;

// How far a shot rocks the shoulders back (WPNFireSingleReady of the straight grip, half of it: a seat backs them),
// `seconds` after it.
inline float Kick(float seconds)
{
    constexpr std::array<float, 11> kBack{0, 1.9F, 2.8F, 3.7F, 4.2F, 4.4F, 4.0F, 3.1F, 2.0F, 1.0F, 0};
    constexpr std::array<float, 11> kFrame{0, 1, 2, 3, 4, 5, 7, 10, 14, 17, 21};
    const float frame = seconds * 30.0F;
    for (std::size_t i = 0; i + 1 < kBack.size(); ++i)
        if (frame < kFrame[i + 1]) return std::lerp(kBack[i], kBack[i + 1], (frame - kFrame[i]) / (kFrame[i + 1] - kFrame[i]));
    return 0;
}

// Seconds a reload takes: the gun's own (its reload clip's length over its reload speed). Laser guns have none in their
// data and pipe guns a stand-in of 10.
inline float ReloadSeconds(float seconds, float speed)
{
    return std::clamp((seconds > 0 ? seconds : 2.5F) / (speed > 0 ? speed : 1.0F), ridegun::kReloadSeconds, 4.5F);
}

// The shot after a bolt gun's waits for the bolt.
inline float ShotInterval(float attackDelay, float speed, bool automatic, bool bolt)
{
    const float gap = ridegun::ShotInterval(attackDelay, speed, automatic);
    return bolt ? std::max(gap, kBoltSeconds) : gap;
}

// `reload`: seconds left of one that takes `reloadSeconds`, 0 = none.
inline Motion MotionAt(float sinceShot, bool bolt, float reload, float reloadSeconds)
{
    Motion m = reload > 0 ? Sampled(kReload, 1.0F - reload / reloadSeconds) : bolt ? Sampled(kBolt, sinceShot) : Motion{};
    m.kick = Kick(sinceShot);
    return m;
}

}
