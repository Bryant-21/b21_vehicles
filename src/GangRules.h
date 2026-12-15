#pragma once

#include "RiderRules.h"
#include "VehicleRules.h"

// When a raider gang rides in on the player (NpcDrive.inl, [Vehicles] bRaiderBikers, off by default), and when what it
// leaves behind is removed. Game units (70 a metre) and seconds.
namespace vehicles {
// The early features' settings ([Vehicles] bRideGun, bRaiderBikers, bVehicleParts, bVehicleHealthBar,
// bOwnVehicleHealthBar, bPassengerGuns) where the file does not say; the shipped
// file says the same.
inline constexpr bool kRideGunDefault = false, kRaiderBikersDefault = false, kVehiclePartsDefault = false,
                      kVehicleHealthBarDefault = false, kOwnVehicleHealthBarDefault = false, kPassengerGunsDefault = false;
}

namespace vehicles::gang {

inline constexpr int kSmallest = 2, kLargest = 4;
// Outdoor play from one gang gone to the next one riding in; only moments that allow one count (MayRideIn).
inline constexpr float kWaitShortest = 25.0F * 60.0F, kWaitLongest = 50.0F * 60.0F;
// Not during the prologue or a new character's first steps.
inline constexpr int kLowestLevel = 5;
// How far off they start: inside the loaded cells (at least 8192 each way), too far to be noticed appearing.
inline constexpr float kStartNear = 5500.0F, kStartFar = 7500.0F;
// Between their vehicles, and the most their ground is over or under the player (who may be on a roof or an airship).
inline constexpr float kApart = 300.0F, kMostClimb = 1500.0F;
// A spot this far (cosine) off the camera's way is out of view; nearer it must be behind something.
inline constexpr float kInViewCos = 0.3F;
// A rider or bike this far from the player, or not in the same place, for this long is removed.
inline constexpr float kLeftBehind = 10000.0F, kLeftSeconds = 60.0F;

// What the player is in the middle of. `grounded`: on foot or in a ground vehicle.
struct Moment {
    bool commonwealth = false, settlement = false, combat = false, talking = false, grounded = true;
    int level = 1;
};

inline bool MayRideIn(const Moment& m)
{
    return m.commonwealth && !m.settlement && !m.combat && !m.talking && m.grounded && m.level >= kLowestLevel;
}

// `roll`: 0 up to 1.
inline float WaitOf(float roll) { return kWaitShortest + (kWaitLongest - kWaitShortest) * roll; }
inline int SizeOf(float roll) { return std::min(kLargest, kSmallest + static_cast<int>(roll * static_cast<float>(kLargest - kSmallest + 1))); }

// Whether the `index`th of `count` riders comes on the armed Raider Monowheel: the last of a gang of three or more.
inline bool OnMonowheel(int index, int count) { return count >= 3 && index == count - 1; }

// The Raider Monowheel's guns are Fallout 4's strongest tripod gun (TurretTripodMachineGunMkVII, explosive rounds): one
// burst kills a new character. A raider fires the mark Fallout4.esm makes for about the player's `level`: MkI (10
// damage), MkIII (15), MkV (45).
inline constexpr std::uint32_t kStrongestGun = 0x1B5EDD;
inline std::uint32_t GunFor(int level) { return level < 20 ? 0x0BB6C0 : level < 45 ? 0x1B5ED8 : 0x1B5EDA; }

// Whether a gang rides in now. One at a time: the wait stands still while one is about (`active`).
inline bool Due(float& wait, bool active, bool may, float dt)
{
    if (active || !may) return false;
    wait = std::max(0.0F, wait - dt);
    return wait <= 0.0F;
}

inline bool OutOfView(Vec3 view, Vec3 toward) { return Dot(Unit(view), Unit(toward)) < kInViewCos; }

// Counts how long one has been left behind; true once it is to go.
inline bool Left(float& away, bool near, float dt)
{
    away = near ? 0.0F : away + dt;
    return away >= kLeftSeconds;
}

}
