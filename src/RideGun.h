#pragma once

#include "LongGunRules.h"

#include <optional>

namespace RE {
class Actor;
}

// A rider's own gun. A pistol is fired one-handed from the saddle: the right hand leaves its grip and aims it, the left
// keeps its grip and steers (pose::Pose::aim poses the arm; rules in RideGunRules.h). Someone with both hands free may
// fire a two-handed gun too (pose::Pose::stock, LongGunRules.h). The one path for the player (Vehicles.cpp RiderGun) and
// any NPC rider. Main thread.
namespace vehicles::ridegun {
// Once a setting that lets someone shoot is on ([Vehicles] bMountedShooting, bRaiderEncounters, bCompanionShooting), at load or later; again does nothing.
void Install();
// What the right hand holds (kNone: nothing anyone fires from a seat).
longgun::Kind Carried(RE::Actor& rider);
// Every frame the rider sits on a vehicle that lets them shoot (catalog rider.gun). `target` (world) raises the pistol
// toward it, none puts it away. `from`, `forward`, `right`: the rider's origin (pose::Pose's, where the seated skeleton
// stands) and facing, world. While the pistol is up: the point it aims at, held inside the arm's reach (AimWithin);
// pose::Pose::aim takes it less `from`. None when the right hand holds no pistol (FO4's WeaponTypePistol), nor a
// two-handed gun with `bothHands` free for one.
std::optional<Vec3> Raise(RE::Actor& rider, std::optional<Vec3> target, Vec3 from, Vec3 forward, Vec3 right, float delta, bool bothHands = false);
// Once the frame's pose has reached the skeleton: the trigger, held or not. Shots go where Raise last aimed, as the
// pistol fires them (its projectiles, spread, sounds, rounds and damage); an empty magazine refills by itself.
void Trigger(RE::Actor& rider, bool held, bool reload = false);
ShotMotion Motion(const RE::Actor& rider, bool first);
// While a two-handed gun is up: how it is held, and where its shot, bolt or reload has it.
std::optional<longgun::Hold> Stock(const RE::Actor& rider);
longgun::Motion Handling(const RE::Actor& rider);
// Someone on their feet with their weapon holstered carries it in the hand, where their clip has it (`shown`), or not.
void Carry(RE::Actor& rider, bool shown);
// The rider is off the seat: the pistol goes back out of sight, where the engine keeps a holstered weapon.
void Release(RE::Actor& rider);
}
