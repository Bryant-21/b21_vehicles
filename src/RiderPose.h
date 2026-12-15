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
    // Third person: the highest the waist may be over the rider's origin along the tilted up. None = as animated.
    std::optional<float> waistTop;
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
    // The right hand off its grip, pointing the pistol it holds here (an offset as `hands`; ridegun::Raise gives it), the
    // body turned toward it in third person. The left hand keeps its grip.
    std::optional<Vec3> aim;
    // With `aim`: the left hand holds nothing and keeps its animation (a passenger on a plain seat).
    bool leftFree = false;
};

// The driver's waist as a pillion's hands hold it, from the driver's origin (RiderPose's sit: SPINE1 is at (0, -2, 39.5),
// and the driver leans from there up, so it stays put): each side of it a tube this thick.
inline constexpr Vec3 kWaistSide{6.5F, -1.0F, 44.0F};
inline constexpr float kWaistRadius = 6.0F;
inline constexpr float kSeatedWaistTop = 43.0F;

// A companion astride behind the driver, on the bike as it leans (`bike`: the chassis' rotation, leaned): their origin and
// the driver's are at `seat` and `driver`, the feet over `feet` (bike frame). They hang and bounce with the driver (`sway`).
inline Pose PillionPose(const Basis& bike, Vec3 seat, Vec3 driver, const std::array<Vec3, 2>& feet, const Sway& sway)
{
    Pose asked;
    asked.tilt = Compose(bike, Transposed(Stood(Heading(bike.c1), 0)));
    asked.forward = bike.c1;
    asked.right = bike.c0;
    asked.leanRoll = sway.lean.roll;
    asked.leanPitch = sway.lean.pitch;
    asked.bounce = sway.bounce;
    // A hit or a line of dialogue can end the sit for up to a second: they would stand up on the bike.
    asked.waistTop = kSeatedWaistTop;
    asked.grip = asked.steady = asked.pedal = true;
    asked.gripRadius = kWaistRadius;
    for (std::size_t side = 0; side < 2; ++side) {
        const float out = side == 0 ? -1.0F : 1.0F;
        asked.hands[side] = bike.Apply(driver - seat + Vec3{kWaistSide.x * out, kWaistSide.y, kWaistSide.z + sway.bounce});
        asked.grips[side] = bike.c2 * -1.0F;
        asked.palms[side] = bike.c0 * -out;
        asked.feet[side] = bike.Apply(feet[side] - seat + kAnkleOverPedal);
    }
    return asked;
}

// A companion on a plain seat at `seat` (chassis frame), facing `faces` (their 3D is turned that way): the soles on the
// seat's `footrest`, the pistol in the right hand at `aim` (from their origin), each when there is one; the rest of them
// keeps the sit. `chassis`: its rotation as drawn.
inline Pose SeatPose(const Basis& chassis, const Basis& faces, Vec3 seat, const std::optional<std::array<Vec3, 2>>& footrest, std::optional<Vec3> aim)
{
    Pose asked;
    asked.forward = faces.c1;
    asked.right = faces.c0;
    asked.grip = asked.leftFree = aim.has_value();
    asked.aim = aim;
    asked.pedal = footrest.has_value();
    for (std::size_t side = 0; footrest && side < 2; ++side) asked.feet[side] = chassis.Apply((*footrest)[side] - seat) + faces.Apply(kAnkleOverPedal);
    return asked;
}

// Whoever mans a door gun: facing as it is turned (`aim`, off its `door`'s line), a hand on each grip. `tilt`: its tilt
// node from their origin; `stood`: how the engine stands them.
inline Pose GunnerPose(const DoorGun& gun, const Basis& door, Aim aim, Vec3 tilt, const Basis& stood)
{
    const Basis turned = Compose(door, RotateZ(-aim.yaw)), aimed = Compose(turned, RotateX(aim.pitch));
    Pose asked;
    asked.tilt = Compose(turned, Transposed(stood));
    asked.forward = turned.c1;
    asked.right = turned.c0;
    asked.grip = true;
    asked.gripRadius = gun.gripRadius;
    for (std::size_t side = 0; side < 2; ++side) {
        asked.hands[side] = tilt + aimed.Apply(gun.grips[side]);
        asked.grips[side] = aimed.c2 * -1.0F;
    }
    return asked;
}

// The right hand of whoever sits at `seat` (chassis frame) on a boat's tiller: its node's origin at `pivot` (chassis
// frame), turned by `turn` about its Z. The left hand keeps its animation.
inline void HoldTiller(Pose& asked, const Basis& chassis, Vec3 seat, Vec3 pivot, float turn, const Seat::Tiller& tiller)
{
    const Basis turned = Compose(chassis, RotateZ(turn));
    asked.grip = asked.leftFree = true;
    asked.hands[1] = chassis.Apply(pivot - seat) + turned.Apply(tiller.grip);
    // Palm down, the thumb toward the tiller's end.
    asked.grips[1] = turned.c1 * -1.0F;
    asked.gripRadius = tiller.gripRadius;
}

// Load time.
void Install();
// Main thread, every seated frame. `slot`: 0 the driver, 1 up to kNpcSlot a door gunner or a pillion (their seat; no
// vehicle has both), kNpcSlot and up an NPC driver.
inline constexpr std::size_t kNpcSlot = 5, kSlots = kNpcSlot + 8;
void Set(RE::Actor& rider, const Pose& pose, std::size_t slot = 0);
// Main thread, at the draw: logs where what the driver wears hangs and how far it is drawn from there, once a ride and
// again (at most every ten seconds) while a part is off. Only at log level debug.
void LogWorn(const RE::Actor& driver);
// Main thread: the rider's animation is its own again.
void Clear(std::size_t slot = 0);

}
