#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string_view>

// What a round does to an armor plate (catalog `ballistics` and `penetration`; Armor.cpp). Pure rules: millimetres,
// kilograms, metres, degrees off the plate's normal (0 = straight on).
namespace vehicles::ballistics {

enum class Kind : std::uint8_t {
    kAp,      // a solid full-calibre shot, bullets too
    kCored,   // APCR, APDS: `caliber` and `mass` are the core's
    kRod,     // APFSDS
    kHeat,    // a shaped charge: range takes nothing off it
    kHesh,    // squashes on: neither range nor slope takes much off it
    kHe,      // its blast alone
    kEnergy,  // lasers, plasma
    kFire,
};

struct Round {
    Kind kind = Kind::kAp;
    float caliber = 0, mass = 0, velocity = 0;
    // De Marre's constant and thickness exponent.
    float k = 2000.0F, n = 1.4F;
    // What it goes through straight on at the muzzle; 0: worked out from the above.
    float penetration = 0;
    // From this angle on it glances off a plate it does not overmatch (kinetic), or fails to go off (HEAT, HESH).
    float ricochetDeg = 70.0F;
};

inline constexpr float kDegrees = 57.29578F;

inline bool Kinetic(Kind kind) { return kind == Kind::kAp || kind == Kind::kCored || kind == Kind::kRod; }

inline std::optional<Kind> KindNamed(std::string_view name)
{
    if (name == "ap") return Kind::kAp;
    if (name == "apcr" || name == "apds") return Kind::kCored;
    if (name == "apfsds") return Kind::kRod;
    if (name == "heat") return Kind::kHeat;
    if (name == "hesh") return Kind::kHesh;
    if (name == "he") return Kind::kHe;
    if (name == "energy") return Kind::kEnergy;
    if (name == "fire") return Kind::kFire;
    return std::nullopt;
}

// A round of `kind` before its own numbers.
inline Round Typical(Kind kind)
{
    Round r{.kind = kind};
    if (kind == Kind::kCored || kind == Kind::kRod) r.n = 1.15F;
    if (kind == Kind::kRod) r.ricochetDeg = 82.0F;
    if (kind == Kind::kHeat || kind == Kind::kHesh) r.ricochetDeg = 80.0F;
    return r;
}

// De Marre: M (V cos a)^2 / D^3 = K^2 (T / D)^n D^-s, s = 0.1, solved for T. M in kg, V in m/s and D and T in decimetres,
// the units its K of 2000 to 2400 is for. The slope is in it, so the plate's line-of-sight thickness is never used beside it.
inline float DeMarre(const Round& r, float velocity, float cosine)
{
    const float d = r.caliber / 100.0F;
    if (!(d > 0) || !(r.mass > 0) || !(r.k > 0) || !(r.n > 0)) return 0;
    const float across = velocity * std::max(0.0F, cosine);
    return 100.0F * d * std::pow(r.mass * across * across * std::pow(d, 0.1F - 3.0F) / (r.k * r.k), 1.0F / r.n);
}

// The share of its muzzle speed left after `metres`. FO4's projectiles keep theirs, so the air is ours: exponential, by
// sectional density (kDrag fits a 76 mm shot losing 7% in 500 m and a .308 losing 10% in 100 m).
inline constexpr float kDrag = 0.18F, kUnknownDrag = 0.0005F;
inline float SpeedLeft(const Round& r, float metres)
{
    const float d = r.caliber / 1000.0F;
    const float rate = r.mass > 0 && d > 0 ? kDrag * d * d / r.mass : kUnknownDrag;
    return std::exp(-rate * std::max(0.0F, metres));
}

// What `r` goes through (the plate's own thickness, mm) at `angleDeg` after `metres`; `speed`: the share of its muzzle speed
// it set off with (a shot that has already glanced off something).
inline float Penetration(const Round& r, float angleDeg, float metres, float speed = 1.0F)
{
    const float cosine = std::cos(std::clamp(angleDeg, 0.0F, 90.0F) / kDegrees);
    if (!Kinetic(r.kind)) return r.kind == Kind::kHeat ? r.penetration * std::max(0.0F, cosine) : r.penetration;
    const float left = speed * SpeedLeft(r, metres);
    if (r.penetration > 0) return r.penetration * std::pow(std::max(0.0F, left * cosine), 2.0F / r.n);
    return DeMarre(r, r.velocity * left, cosine);
}

enum class Outcome : std::uint8_t { kPenetrated, kStopped, kRicochet };
struct Verdict {
    Outcome outcome;
    float penetration;
};

// A shell this many times as wide as the plate is thick breaks in whatever the angle.
inline constexpr float kOvermatch = 3.0F;

inline Verdict Judge(const Round& r, float plate, float angleDeg, float metres, float speed = 1.0F)
{
    const float through = Penetration(r, angleDeg, metres, speed);
    if (angleDeg >= r.ricochetDeg) {
        if (Kinetic(r.kind) && r.caliber < kOvermatch * plate) return {Outcome::kRicochet, through};
        if (r.kind == Kind::kHeat || r.kind == Kind::kHesh) return {Outcome::kStopped, through};
    }
    return {through >= plate ? Outcome::kPenetrated : Outcome::kStopped, through};
}

// --- Rounds nobody has described ---

// Millimetres a point of damage is worth. A rifle's 40 gives 8 mm, a cannon's 300 60 mm; a blast's 120 (a missile's) 10 mm.
inline constexpr float kShotMmPerDamage = 0.2F, kBlastMmPerDamage = 0.08F, kEnergyMmPerDamage = 0.15F, kMeleeMmPerDamage = 0.04F, kFireMm = 1.0F;

inline Round Blast(float damage)
{
    auto r = Typical(Kind::kHe);
    r.penetration = std::max(0.0F, damage) * kBlastMmPerDamage;
    return r;
}

struct Shot {
    float physical = 0, energy = 0;  // damage
    float blast = 0;                 // its explosion's, 0 without one
    bool flame = false;
};
// A round from its shot's damage: one that hurts more by its blast is a high-explosive one.
inline Round Estimate(const Shot& s)
{
    if (s.flame) {
        auto r = Typical(Kind::kFire);
        r.penetration = kFireMm;
        return r;
    }
    if (s.blast > s.physical + s.energy) return Blast(s.blast);
    if (s.energy > s.physical) {
        auto r = Typical(Kind::kEnergy);
        r.penetration = s.energy * kEnergyMmPerDamage;
        return r;
    }
    auto r = Typical(Kind::kAp);
    r.penetration = std::max(0.0F, s.physical) * kShotMmPerDamage;
    // About as wide as what it goes through, as rifle rounds are.
    r.caliber = std::clamp(r.penetration, 5.0F, 120.0F);
    return r;
}

// Whether a hit on a track breaks it: every shell and missile, no small arms (a .50's 20 mm).
inline constexpr float kTrackMm = 25.0F, kTrackBlast = 40.0F;
inline bool BreaksTrack(const Round& r, float metres, float blast, float speed = 1.0F)
{
    return blast >= kTrackBlast || (r.kind != Kind::kFire && r.kind != Kind::kEnergy && Penetration(r, 0, metres, speed) >= kTrackMm);
}
// A blast that hit nothing itself (a mine, a grenade) breaks one this near it (game units).
inline constexpr float kTrackBlastAlone = 100.0F, kTrackBlastReach = 40.0F;

// --- Known rounds ---

// Ball rounds, which are not made to pierce.
inline constexpr float kBall = 2800.0F;
struct Known {
    std::string_view plugin;
    std::uint32_t local;  // an AMMO's or a PROJ's
    Round round;
};
inline constexpr Round Ball(float caliber, float mass, float velocity) { return {.caliber = caliber, .mass = mass, .velocity = velocity, .k = kBall}; }
inline constexpr Round Shell(float caliber, float mass, float velocity) { return {.caliber = caliber, .mass = mass, .velocity = velocity}; }
inline constexpr Round Fixed(Kind kind, float caliber, float penetration, float ricochet) { return {.kind = kind, .caliber = caliber, .penetration = penetration, .ricochetDeg = ricochet}; }

inline constexpr std::array kKnown{
    Known{"Fallout4.esm", 0x04CE87, Ball(9.0F, 0.0102F, 270)},     // .38
    Known{"Fallout4.esm", 0x01F276, Ball(10.0F, 0.0117F, 400)},    // 10 mm
    Known{"Fallout4.esm", 0x01F66A, Ball(11.43F, 0.0149F, 260)},   // .45
    Known{"Fallout4.esm", 0x09221C, Ball(10.9F, 0.0156F, 450)},    // .44
    Known{"Fallout4.esm", 0x01F66C, Ball(5.0F, 0.0035F, 850)},     // 5 mm
    Known{"Fallout4.esm", 0x1943D0, Ball(5.0F, 0.0035F, 850)},
    Known{"Fallout4.esm", 0x01F278, Ball(5.56F, 0.004F, 940)},
    Known{"Fallout4.esm", 0x01F66B, Ball(7.62F, 0.0095F, 840)},    // .308
    Known{"Fallout4.esm", 0x01F279, Ball(12.7F, 0.046F, 890)},     // .50
    Known{"Fallout4.esm", 0x01F673, Ball(8.4F, 0.0035F, 400)},     // a shotgun's pellet
    Known{"Fallout4.esm", 0x0FE269, Fixed(Kind::kAp, 12.0F, 8.0F, 70)},      // railway spike
    Known{"Fallout4.esm", 0x18ABDF, Fixed(Kind::kCored, 2.0F, 40.0F, 70)},   // 2 mm electromagnetic
    Known{"Fallout4.esm", 0x0FD11C, {.caliber = 100, .mass = 4, .velocity = 300, .k = 3000}},  // cannonball
    Known{"Fallout4.esm", 0x0CABA3, Fixed(Kind::kHeat, 70.0F, 150.0F, 80)},  // missile
    Known{"Fallout4.esm", 0x0C1897, Fixed(Kind::kEnergy, 0, 5.0F, 90)},      // fusion cell
    Known{"Fallout4.esm", 0x075FE4, Fixed(Kind::kEnergy, 0, 5.0F, 90)},      // fusion core
    Known{"Fallout4.esm", 0x01DBB7, Fixed(Kind::kEnergy, 0, 6.0F, 90)},      // plasma cartridge
    Known{"Fallout4.esm", 0x1025AA, Fixed(Kind::kEnergy, 0, 8.0F, 90)},      // alien blaster
    Known{"Fallout4.esm", 0x0CAC78, Fixed(Kind::kFire, 0, kFireMm, 90)},     // flamer fuel
    Known{"B21_Vehicles.esp", 0x000924, Shell(37, 0.87F, 880)},              // the APC's own shell, [Vehicles] bTankShells off
    Known{"B21_Vehicles.esp", 0x000925, Shell(76, 7.0F, 792)},               // the tanks'
    Known{"B21_Vehicles.esp", 0x000F9D, Shell(37, 0.87F, 880)},
    Known{"B21_Vehicles.esp", 0x000F93, Shell(76, 7.0F, 792)},
    Known{"B21_Vehicles.esp", 0x000F94, Shell(90, 10.9F, 853)},
    Known{"B21_Vehicles.esp", 0x000F95, Shell(120, 23.1F, 1067)},
    Known{"B21_Vehicles.esp", 0x000FE1, Fixed(Kind::kHeat, 152.0F, 400.0F, 80)},  // the gun-launcher's missile
};

// --- Tracks (PartRules.h Kind::kTrack) ---

inline constexpr std::uint8_t kLeftTrack = 1, kRightTrack = 2;

// How hard, -1 to 1 (right positive), a vehicle with `lost` tracks slews: the track left drives it round the broken one.
// `pedal` as Havok's: under 0 ahead.
inline float BrokenTrackTurn(std::uint8_t lost, float pedal, float steer)
{
    if (lost == (kLeftTrack | kRightTrack)) return 0;
    return std::clamp(steer - pedal * (lost == kRightTrack ? 1.0F : -1.0F), -1.0F, 1.0F);
}
}
