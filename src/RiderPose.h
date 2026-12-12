#pragma once

#include "RiderRules.h"

namespace RE {
class Actor;
}

// Poses a seated rider's skeleton right after its animation pass, every frame the driving code asks.
namespace vehicles::pose {

// World axes; offsets are from the rider's own origin (where the skeleton stands this frame).
struct Pose {
    // Turns the rider as the engine stood them onto the chassis.
    Basis tilt;
    // First person draws only the arms, from a skeleton of its own that sits behind the camera: everything above
    // its waist is moved so the shoulders are behind `chest` (the middle of the grips with the steering centred,
    // lowered) by what the arms' length asks, and nothing leans.
    bool firstPerson = false;
    Vec3 chest;
    // The tilted rider's forward and right, and the spine's lean about them (radians: to the right, forward); its twist
    // about the tilted up (radians: the right shoulder forward).
    Vec3 forward{0, 1, 0}, right{1, 0, 0};
    float leanRoll = 0, leanPitch = 0, twist = 0;
    // Third person: units the whole body has risen along the tilted up (negative = sunk into the seat; Sway).
    float bounce = 0;
    // What the left and right hand hold: the middle of each grip and the way its tube runs under the hand, index
    // finger to little finger (unit).
    Vec3 hands[2];
    Vec3 grips[2]{{0, 0, -1}, {0, 0, -1}};
    // The side of each grip its palm goes on (a steering wheel's hub); zero = whichever keeps the wrist straightest.
    Vec3 palms[2];
    // The forearm line each hand is closed for (unit; a rim's RimLine); zero = the forearm as posed this frame.
    Vec3 lines[2];
    // Third person, a hand on a catalog grip (steering bars, a stick, levers): closed for the forearm of the body seated
    // still (before its lean, twist and bounce), so it stays put on its grip while the body sways (RiderSolve.h Apply).
    bool steady = false;
    // Each hand on a steering wheel's rim (RiderRules.h RimHold; its palm and line go in palms and lines): how much it
    // is held RimLine's way. Below zero: not on a rim.
    float rimHeld[2]{-1, -1};
    // How thick that tube is (radius).
    float gripRadius = kRimRadius;
    // The catalog's rider.arm_reach.
    float armReach = kArmBend;
    bool grip = false;
    // The underside of the roof over the rider: its height above the rider's origin along the tilted up (third
    // person; the head ducks under it, DuckUnder). None = no roof.
    std::optional<float> headroom;
    // Feet on pedals or footpegs (third person): where the left and right ankles go, as `hands`.
    bool pedal = false;
    Vec3 feet[2];
    // The left foot stood on the ground (FootDown): the ground's up, and how far the foot is turned to stand flat on it
    // (0 as the leg leaves it, 1 flat, RiderRules.h FlatFoot).
    Vec3 groundUp{0, 0, 1};
    float footFlat = 0;
};

// Load time.
void Install();
// Main thread, every seated frame. `slot`: 0 the driver, 1 and up a door gunner.
inline constexpr std::size_t kSlots = 5;
void Set(RE::Actor& rider, const Pose& pose, std::size_t slot = 0);
// Main thread: the rider's animation is its own again.
void Clear(std::size_t slot = 0);

}
