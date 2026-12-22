#pragma once

#include "NpcDriveRules.h"
#include "RotorRules.h"

namespace vehicles::npcflight {

// Game units above the highest ground, roof or water in the way, and the band in which the pilot holds a hover.
inline constexpr float kHeight = 1000.0F, kNear = 1900.0F, kFar = 2150.0F;
inline constexpr float kScanSeconds = 0.2F;

struct Clearance {
    float advance, cruise;
};

inline Clearance RouteClearance(const rotor::Tuning& flight)
{
    // Allow a rotor radius for uneven obstacles between probes before advancing.
    constexpr float advance = 50.0F * kHavokToGame + rotor::kEdgeRadius;
    // Leave room for one terrain scan and braking out of a full-rate descent.
    const float reserve = flight.sink * (kScanSeconds + flight.sink / (2.0F * flight.vertical));
    return {advance, advance + reserve * kHavokToGame};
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
    bool left, bool right, const rotor::Tuning& flight, float delta, Look&& look, Clearance clearance = {kHeight * 0.6F, kHeight})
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
    float height = *pilot.top + clearance.cruise;
    if (target) height = std::max(height, target->z + 350.0F);
    const float climb = (height - origin.z) * kGameToHavok;
    course.controls.climb = std::clamp(climb / (climb > 0 ? flight.climb : flight.sink), -1.0F, 1.0F);
    if (origin.z < *pilot.top + clearance.advance || std::abs(error) > 0.5F) return course;

    // The rotor model coasts with a neutral stick. Limit its speed as well so it brakes before overshooting.
    const float room = std::abs(gap) * kGameToHavok;
    course.speedLimit = std::min(room, std::sqrt(2.0F * flight.brake * room));
    const float full = gap < 0 ? -flight.cruise * rotor::kReverseShare : flight.cruise;
    course.controls.forward = std::clamp(course.speedLimit / full, -1.0F, 1.0F);
    return course;
}
}
