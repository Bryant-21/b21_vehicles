#pragma once

#include "LongGunRules.h"
#include "MountRules.h"

namespace RE {
class Actor;
}

// Poses a seated rider's skeleton right after its animation pass, every frame the driving code asks.
namespace vehicles::pose {

// World axes; offsets are from the rider's own origin (where the skeleton stands this frame).
struct Pose {
    // Turns the rider as the engine stood them onto the chassis.
    Basis tilt;
    // A standing rider follows the platform even when locomotion turns or offsets the animated root.
    std::optional<Vec3> platformOrigin;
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
    // PowerArmorRace has no chair animation. Seat the frame by the midpoint of its thigh joints instead.
    std::optional<Vec3> powerBenchHips;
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
    // Cabin floor above the rider's origin along the tilted up. None keeps the animated sit or pedal pose.
    std::optional<float> floor;
    // Feet on pedals or footpegs (third person): where the left and right ankles go, as `hands`.
    bool pedal = false;
    Vec3 feet[2];
    // Astride a creature's barrel: the knees go forward and out round it, the feet lie along its body (with `groundUp`
    // and `footFlat` its up and 1).
    bool straddle = false;
    // A boot on the ground: the ground's up, and how far each foot is turned to stand flat on it
    // (0 as the leg leaves it, 1 flat, RiderRules.h FlatFoot).
    Vec3 groundUp{0, 0, 1};
    float footFlat = 0, rightFootFlat = 0;
    // The right hand off its grip, pointing the pistol it holds here (an offset as `hands`; ridegun::Raise gives it), the
    // body turned toward it in third person. The left hand keeps its grip.
    std::optional<Vec3> aim;
    ridegun::ShotMotion shot;
    // With `aim`: the left hand holds nothing and keeps its animation (a passenger on a plain seat).
    bool leftFree = false;
    // With `aim`, third person: the gun is a two-handed one, held so (RiderSolve.h ShoulderGun); neither hand grips anything
    // else.
    std::optional<longgun::Hold> stock;
    longgun::Motion handling;
    // With `aim`: how far off the seat they rise over planted feet to shoot over a bed's side or a door's sill, and how far a
    // two-handed gun, or anyone who rises, has come up from the pose without the gun (0..1).
    float raised = 1, rise = 0;
    // Getting on or off a two-wheeler (MountRules.h): the clip the graph plays is taken part by part toward the pose
    // above (RiderSolve.h ApplyMount), and a foot standing on the ground is moved by `pinShift` to stay where it stood
    // (the origin's path off the clip's, world axes).
    std::optional<mount::Weights> mounting;
    Vec3 pinShift;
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

// Crank nodes are at the axle, about 1.5 units below the tread. Both pedals stay level as the crank turns.
inline void CrankFeet(Pose& asked, const Basis& seated, Vec3 left, Vec3 right)
{
    asked.pedal = true;
    asked.groundUp = seated.c2;
    asked.footFlat = asked.rightFootFlat = 1.0F;
    const Vec3 ankle = seated.Apply({0, -7, 8});
    asked.feet[0] = left + ankle;
    asked.feet[1] = right + ankle;
}

inline void SeatFeet(Pose& asked, const Basis& chassis, const Basis& faces, Vec3 seat, const std::optional<std::array<Vec3, 2>>& footrest,
    std::optional<float> floor)
{
    if (floor) asked.floor = *floor - seat.z;
    asked.pedal = footrest.has_value();
    for (std::size_t side = 0; footrest && side < 2; ++side) asked.feet[side] = chassis.Apply((*footrest)[side] - seat) + faces.Apply(kAnkleOverPedal);
}

// A companion on a plain seat at `seat` (chassis frame), facing `faces` (their 3D is turned that way): the soles on the
// seat's `footrest`, the pistol in the right hand at `aim` (from their origin), each when there is one; the rest of them
// keeps the sit. `chassis`: its rotation as drawn.
inline Pose SeatPose(const Basis& chassis, const Basis& faces, Vec3 seat, const std::optional<std::array<Vec3, 2>>& footrest, std::optional<Vec3> aim,
    std::optional<float> floor = std::nullopt)
{
    Pose asked;
    asked.forward = faces.c1;
    asked.right = faces.c0;
    asked.grip = asked.leftFree = aim.has_value();
    asked.aim = aim;
    SeatFeet(asked, chassis, faces, seat, footrest, floor);
    return asked;
}

// The truck's rear benches are 34 units above the floor. The frame's hip pivots are 16.5 above its seat
// and its boots 8.8 deep. Sit a little forward to clear the bows with the tank.
inline Pose PowerBenchPose(const Basis& faces)
{
    Pose asked;
    asked.forward = faces.c1;
    asked.right = faces.c0;
    asked.powerBenchHips = faces.Apply({0, 5, 50.5F});
    asked.leanPitch = 8.0F * kDegToRad;
    asked.pedal = asked.grip = true;
    asked.groundUp = faces.c2;
    asked.footFlat = asked.rightFootFlat = 1.0F;
    for (std::size_t side = 0; side < 2; ++side) {
        const float out = side == 0 ? -1.0F : 1.0F;
        asked.feet[side] = faces.Apply({20 * out, 60, 8.8F});
        asked.hands[side] = faces.Apply({16 * out, 35, 73});
    }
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
// Raised, or on its way up or down, whichever view it was opened from.
bool PipboyUp();
// Slot 0 is the driver. A passenger in seat 1 and a gunner at mount 0 can both require hand or foot IK.
inline constexpr std::size_t kMaxRiders = 16, kMaxGunners = 6;
inline constexpr std::size_t kGunnerSlot = 1 + kMaxRiders, kNpcSlot = kGunnerSlot + kMaxGunners, kSlots = kNpcSlot + 8;
void Set(RE::Actor& rider, const Pose& pose, std::size_t slot = 0);
// Main thread, at the draw: logs where what the driver wears hangs and how far it is drawn from there, once a ride and
// again (at most every ten seconds) while a part is off. Only at log level debug.
void LogWorn(const RE::Actor& driver);
// Main thread: the rider's animation is its own again.
void Clear(std::size_t slot = 0);
// Main thread: the pose last drawn is kept (from the rider's origin) and drawn over what comes next by Pose::mounting's
// `held`, as the stand-up resets the graph under a rider getting off.
void HoldLast(std::size_t slot = 0);

}
