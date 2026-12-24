#pragma once

#include "RiderRules.h"
#include "VehicleRules.h"

// When a raider gang rides in on the player (NpcDrive.inl, [Vehicles] bRaiderEncounters), and when what it
// leaves behind is removed. Game units (70 a metre) and seconds.
namespace vehicles {
inline constexpr bool kRideGunDefault = true, kRaiderBikersDefault = true, kVehiclePartsDefault = false,
                      kVehicleHealthBarDefault = true, kPassengerGunsDefault = true;
}

namespace vehicles::gang {

inline constexpr int kSmallest = 2, kLargest = 4;
inline constexpr float kReserveSeconds = 5.0F, kRetreatSeconds = 4.0F, kRetreatHealth = 0.45F;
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

// What the player is in the middle of. `grounded`: on foot or in a ground vehicle; `afloat`: in a boat.
struct Moment {
    bool commonwealth = false, wastes = false, atlantic = false, settlement = false, combat = false, talking = false, grounded = true, afloat = false;
    int level = 1;
};

inline bool MayManeuver(const Moment& m)
{
    return !m.settlement && !m.talking && m.grounded && m.level >= kLowestLevel;
}

inline bool MayRideIn(const Moment& m) { return (m.commonwealth || m.wastes) && !m.combat && MayManeuver(m); }

// The same for a raider boat, which also comes out to a boat.
inline bool MaySailIn(Moment m)
{
    m.commonwealth |= m.atlantic;
    m.grounded |= m.afloat;
    return MayRideIn(m);
}

inline constexpr float kFlareChance = 0.20F, kEndFight = 15.0F;
inline constexpr int kFlareBikes = 2, kEdgeTries = 5;

struct FlareClock {
    float wait = 0, quiet = 0;

    void Step(bool combat, float dt)
    {
        wait = std::max(0.0F, wait - dt);
        if (quiet > 0) quiet = combat ? kEndFight : std::max(0.0F, quiet - dt);
    }

    bool Try(const Moment& m, float roll)
    {
        if (wait > 0 || quiet > 0 || !m.commonwealth || !m.combat || !MayManeuver(m)) return false;
        quiet = kEndFight;
        return roll < kFlareChance;
    }
};

// Leave room for both bikes and the riders standing beside them, including at negative cell coordinates.
inline Vec3 FarEdge(Vec3 player, int attempt)
{
    constexpr float half = kExteriorCellUnits * 0.5F, inset = 320.0F;
    constexpr float offsets[kEdgeTries]{0, -700, 700, -1400, 1400};
    const auto [x, y] = ExteriorCell(player);
    const Vec3 middle{static_cast<float>(x) * kExteriorCellUnits + half, static_cast<float>(y) * kExteriorCellUnits + half, player.z};
    const Vec3 from = player - middle;
    const bool eastWest = std::abs(from.x) > std::abs(from.y);
    const float across = (eastWest ? from.x : from.y) < 0 ? half - inset : inset - half;
    return middle + (eastWest ? Vec3{across, offsets[attempt], 0} : Vec3{offsets[attempt], across, 0});
}

// `roll`: 0 up to 1.
inline float WaitOf(float roll) { return kWaitShortest + (kWaitLongest - kWaitShortest) * roll; }
inline int SizeOf(float roll) { return std::min(kLargest, kSmallest + static_cast<int>(roll * static_cast<float>(kLargest - kSmallest + 1))); }
// A raider boat's: a driver, and someone to shoot over either side; two more on a ship with more than one deck to walk (Boat::walks).
inline int CrewOf(float roll, std::size_t decks = 0) { return std::max(3, SizeOf(roll)) + (decks > 1 ? 2 : 0); }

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
