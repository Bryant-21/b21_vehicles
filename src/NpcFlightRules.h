#pragma once

#include "NpcDriveRules.h"
#include "RotorRules.h"

namespace vehicles::npcflight {

// Game units above the highest ground, roof or water in the way, and the band in which the pilot holds a hover.
inline constexpr float kHeight = 1000.0F, kNear = 1900.0F, kFar = 2150.0F;
inline constexpr float kScanSeconds = 0.2F;

// Above everything on a planned route: 50 m, a rotor radius for uneven obstacles between two samples, and room for one scan and
// for braking out of a full-rate descent.
inline float RouteHeight(const rotor::Tuning& flight)
{
    return (50.0F + flight.sink * (kScanSeconds + flight.sink / (2.0F * flight.vertical))) * kHavokToGame + rotor::kEdgeRadius;
}

struct Pilot {
    float lookIn = 0, hover = 0;
    std::optional<float> top;
};

struct Course {
    rotor::Controls controls;
    float speedLimit = 0;  // m/s
};

template <class Look>
Course Step(Pilot& pilot, Vec3 origin, Vec3 forward, Vec3 velocity, Vec3 post, std::optional<Vec3> target,
    bool left, bool right, const rotor::Tuning& flight, float delta, Look&& look)
{
    const Vec3 offset = npcdrive::Level(target.value_or(post) - origin);
    const float distance = offset.Length();
    const float gap = target ? distance - std::clamp(distance, kNear, kFar) : std::max(0.0F, distance - 120.0F);
    float error = distance > 120.0F ? npcdrive::TurnTo(forward, offset) : 0.0F;
    // At a hover let each occupied door face the player in turn, without orbiting.
    if (target && std::abs(gap) < 60.0F && (left || right)) {
        pilot.hover = std::fmod(pilot.hover + delta, 18.0F);
        const float side = left && pilot.hover >= 4 && pilot.hover < 10 ? -1.0F : right && pilot.hover >= 12 ? 1.0F : 0.0F;
        error = std::remainder(error - side * 55.0F * kDegToRad, 2.0F * kPi);
    } else pilot.hover = 0;
    Course course;
    course.controls.turn = std::clamp(error / 0.65F, -1.0F, 1.0F);

    if ((pilot.lookIn -= delta) <= 0) {
        pilot.lookIn = kScanSeconds;
        const Vec3 drift = npcdrive::Level(velocity);
        const float speed = drift.Length();
        const Vec3 way = speed > 1.0F ? Unit(drift) : gap < 0 ? forward * -1.0F : forward;
        // Cover a full stop even when the next scan comes just after a turn.
        const float stop = (speed * kScanSeconds + speed * speed / (2.0F * rotor::kHardBrake)) * kHavokToGame;
        const float reach = rotor::kEdgeRadius + std::max(stop, std::min(std::abs(gap), 1500.0F));
        pilot.top = look(way, reach);
    }
    if (!pilot.top) return course;
    float height = *pilot.top + kHeight;
    if (target) height = std::max(height, target->z + 350.0F);
    const float climb = (height - origin.z) * kGameToHavok;
    course.controls.climb = std::clamp(climb / (climb > 0 ? flight.climb : flight.sink), -1.0F, 1.0F);
    if (origin.z < *pilot.top + kHeight * 0.6F || std::abs(error) > 0.5F) return course;

    // The rotor model coasts with a neutral stick. Limit its speed as well so it brakes before overshooting.
    const float room = std::abs(gap) * kGameToHavok;
    course.speedLimit = std::min(room, std::sqrt(2.0F * flight.brake * room));
    const float full = gap < 0 ? -flight.cruise * rotor::kReverseShare : flight.cruise;
    course.controls.forward = std::clamp(course.speedLimit / full, -1.0F, 1.0F);
    return course;
}

// How far off something on the route is, and its top.
struct Ahead {
    float distance, top;
};

struct RoutePilot {
    float lookIn = 0;
    std::optional<float> height;  // to fly at
    float limit = 0;              // m/s, as fast as it can still climb over what is ahead
};

// Below kPass over an obstacle it does not move on. It counts on kClimbShare of its climb rate, so that it is up in good time.
inline constexpr float kPass = 15.0F * kHavokToGame, kClimbShare = 0.7F;

// A planned route at full speed: it sees far enough ahead to be climbing long before a hill, and only slows down for what it could
// not get over in time. `look(way)` returns what stands ahead.
template <class Look>
Course StepRoute(RoutePilot& pilot, Vec3 origin, Vec3 forward, Vec3 velocity, Vec3 to, const rotor::Tuning& flight, bool boost, float delta, Look&& look)
{
    constexpr float kSettleSeconds = 2.0F, kEaseDown = 0.4F, kArriveBrake = 0.5F;
    const Vec3 offset = npcdrive::Level(to - origin);
    const float distance = offset.Length(), full = boost ? flight.boost : flight.cruise;
    const float error = distance > 120.0F ? npcdrive::TurnTo(forward, offset) : 0.0F;
    if ((pilot.lookIn -= delta) <= 0) {
        pilot.lookIn = kScanSeconds;
        const Vec3 drift = npcdrive::Level(velocity);
        const float climb = flight.climb * kClimbShare;
        constexpr float kNothing = std::numeric_limits<float>::lowest();
        float needed = kNothing, highest = kNothing;
        pilot.limit = full;
        for (const auto& [away, top] : look(drift.Length() > 5.0F ? Unit(drift) : distance > 120.0F ? Unit(offset) : forward)) {
            const float room = std::max(0.0F, away - rotor::kEdgeRadius);
            highest = std::max(highest, top + RouteHeight(flight));
            needed = std::max(needed, top + RouteHeight(flight) - room * climb / full);
            if (const float rise = top + kPass - origin.z; rise > 0) pilot.limit = std::min(pilot.limit, room * climb / rise);
        }
        // It stays up while anything as high is still in sight, instead of dipping into every valley, and comes down gently.
        const float held = pilot.height.value_or(origin.z);
        const float lower = held - flight.sink * kEaseDown * kScanSeconds * kHavokToGame;
        pilot.height = highest == kNothing ? held : std::max(needed, std::min(held, std::max(highest, lower)));
    }
    Course course{.speedLimit = rotor::kNoEdge};
    course.controls.turn = std::clamp(error / 0.65F, -1.0F, 1.0F);
    const float climb = (*pilot.height - origin.z) * kGameToHavok;
    course.controls.climb = std::clamp(climb / (kSettleSeconds * (climb > 0 ? flight.climb : flight.sink)), -1.0F, 1.0F);
    const float room = distance * kGameToHavok;
    const float speed = std::min({pilot.limit, room, std::sqrt(2.0F * flight.brake * kArriveBrake * room)});
    course.controls.boost = boost;
    course.controls.hold = true;
    course.controls.forward = std::clamp(speed / full * std::clamp(1.4F - std::abs(error), 0.0F, 1.0F), 0.0F, 1.0F);
    return course;
}
}
