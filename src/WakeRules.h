#pragma once

#include "SkidRules.h"
#include "VehicleRules.h"

#include <algorithm>
#include <cmath>
#include <vector>

// A boat's foam wake and bow spray, the engine-free half (TyreMarks.cpp draws the foam as strips, Vehicles.cpp InWater
// lays them and plays the spray). Game units, world space; speeds through the water in km/h.
namespace vehicles::wake {

// The Kelvin half-angle: a moving hull's waves stand inside this angle either side of its track, whatever its speed.
// Below kMinKmh no foam, below kSprayKmh no spray; foam fades out over kFoamLifetime seconds.
inline constexpr float kKelvinDeg = 19.47F, kMinKmh = 3, kSprayKmh = 8, kFoamLifetime = 30;

// Where a strip of foam grows this frame. `drift` (game units/s) is how its points move once laid: the bow lines' spread
// square to the course, so foam laid at the stem stands on the Kelvin line behind it.
struct FoamHead {
    int lane;
    Vec3 at;
    Vec3 drift;
    float width;
    float alpha;
};

// The speed through the water along the course (km/h; negative astern): the chassis' level forward part of its velocity
// (m/s), so sideslip and bobbing do not count.
inline float CourseKmh(const Basis& chassis, Vec3 velocity)
{
    const Vec3 course = skid::Normalized({chassis.c1.x, chassis.c1.y, 0}, kForward);
    return (velocity.x * course.x + velocity.y * course.y) * 3.6F;
}

// How bright the foam is: none at kMinKmh, 0.8 at the top speed, quickest to show at low speed.
inline float Alpha(float speedKmh, float topKmh)
{
    if (speedKmh < kMinKmh) return 0.0F;
    const float share = topKmh > kMinKmh ? std::clamp((speedKmh - kMinKmh) / (topKmh - kMinKmh), 0.0F, 1.0F) : 1.0F;
    return 0.8F * std::sqrt(share);
}

// `speedKmh` is CourseKmh's. Lane 0 and 1 the port and starboard bow lines from the stem, lane 2 the churned band as wide as the stern behind it;
// none under kMinKmh. The bow lines are a third of the half beam wide at rest, up to two thirds at the top speed.
inline std::vector<FoamHead> Heads(const Boat& b, const Basis& chassis, Vec3 origin, float waterZ, float speedKmh)
{
    if (speedKmh < kMinKmh) return {};
    const Vec3 course = skid::Normalized({chassis.c1.x, chassis.c1.y, 0}, kForward);
    const Vec3 right = Cross(course, kUp);
    const float along = speedKmh / 3.6F * kHavokToGame;
    const Vec3 spread = right * (along * std::tan(kKelvinDeg * kDegToRad));
    const float alpha = Alpha(speedKmh, b.topSpeedKmh);
    const float share = std::clamp(speedKmh / b.topSpeedKmh, 0.0F, 1.0F);
    const auto onWater = [&](Vec3 local) {
        Vec3 at = origin + chassis.Apply(local);
        at.z = waterZ + skid::kLift;
        return at;
    };
    const Vec3 stem = onWater({0, b.halfLength, 0});
    const float bowWidth = b.halfBeam * (1.0F + share) / 3.0F;
    return {{0, stem, spread * -1.0F, bowWidth, alpha}, {1, stem, spread, bowWidth, alpha}, {2, onWater({0, -b.halfLength, 0}), {}, 2 * b.halfBeam, alpha}};
}

// Seconds between bow splashes: every 2 s at kSprayKmh, twice as often at twice the speed, at most 4 a second; 0 = none.
inline float SprayInterval(float speedKmh)
{
    if (speedKmh < kSprayKmh) return 0.0F;
    return std::max(0.25F, 2.0F * kSprayKmh / speedKmh);
}

// BGSWaterCollisionManager::PlaySplashEffects' size: its kg, as a body falling in is. Past fSplashSoundLight (5) it
// plays CWaterSmall with small particles (x0.4), past Medium (25) CWaterMedium (x0.75), past Heavy (50) CWaterLarge (x1);
// at or under Light it is silent with full-size particles, so a spray never goes there. A hundredth of the hull's mass at
// full speed: the small boats' stays small, a tug's or a frigate's is large from the first splash.
inline float SpraySize(float massKg, float speedKmh, float topKmh)
{
    return std::clamp(massKg * 0.01F * std::clamp(speedKmh / topKmh, 0.0F, 1.0F), 6.0F, 60.0F);
}

// A head within skid::kJump of its last point carries its strip on; further (a teleport, an unstuck) starts a new one.
inline bool Continues(Vec3 last, Vec3 now) { return (now - last).Length() <= skid::kJump; }

// Foam points are laid this far apart along a strip: half its width, from the tyre marks' spacing to four times it, so
// a frigate's band is not hundreds of slivers.
inline float Spacing(float width) { return std::clamp(width * 0.5F, skid::kSpacing, 4.0F * skid::kSpacing); }

// A strip's points as they stand at `now`, each moved on at its own drift since it was laid, in the frame of the chunk
// whose node has moved `nodeOffset` since it opened.
inline std::vector<skid::StripPoint> Drifted(std::vector<skid::StripPoint> points, double now, Vec3 nodeOffset)
{
    for (auto& p : points) p.at = p.at + p.drift * static_cast<float>(now - p.laid) - nodeOffset;
    return points;
}

// The fade a foam chunk of `age` (seconds since its last point) is drawn at: from full to none over kFoamLifetime, in
// skid::kFadeSteps steps.
inline float SteppedFade(float age)
{
    const float fade = std::clamp((kFoamLifetime - age) / kFoamLifetime, 0.0F, 1.0F);
    return fade <= 0.0F ? 0.0F : std::ceil(fade * skid::kFadeSteps) / skid::kFadeSteps;
}
}
