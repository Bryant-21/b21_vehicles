#pragma once

#include "VehicleRules.h"

#include "UiText.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

// Limited ammo, the engine-free half (Ammo.cpp is the engine's): a mounted gun whose catalog names an `ammo` holds a
// magazine of shots_per_charge rounds. Its power meter is that magazine: a shot spends a round, and the recharge is
// the reload, which goes no further than the rounds the player carries and takes in what it loads from them.
namespace vehicles::ammo {

// Whether a gun's rounds come from the inventory: limited ammo on ([Vehicles] bAmmo) and its catalog names an ammo.
// Otherwise it refills for free.
inline bool Limited(bool on, const Weapon& w) { return on && w.ammo.has_value(); }

// The AMMO a gun loads: its calibre's `shell` with tank shells on ([Vehicles] bTankShells), else its `ammo`.
inline const std::optional<FormKey>& AmmoKey(bool shells, const Weapon& w) { return shells && w.shell ? w.shell : w.ammo; }

// Two entries may fire one WEAP (the Constitution's broadsides), so a magazine is told apart by how many earlier
// entries share its WEAP.
inline std::uint32_t Slot(const std::vector<Weapon>& weapons, std::size_t index)
{
    return static_cast<std::uint32_t>(std::count_if(weapons.begin(), weapons.begin() + static_cast<std::ptrdiff_t>(index),
        [&](const Weapon& earlier) { return earlier.form == weapons[index].form; }));
}

// A door gun's slots start here, so it shares no magazine with one of the vehicle's own guns of the same WEAP.
inline constexpr std::uint32_t kDoorGunSlot = 1000;

// Saves from before slots kept one magazine per WEAP: the first entry's.
inline constexpr std::uint32_t kV1Slot = 0;

inline std::tuple<std::uint32_t, std::uint32_t, std::uint32_t> MagazineKey(std::uint32_t vehicle, std::uint32_t weapon, std::uint32_t slot)
{
    return {vehicle, weapon, slot};
}

inline int Capacity(const Weapon& w) { return PerBarrel(w) ? static_cast<int>(w.muzzles.size()) : std::max(1, static_cast<int>(w.shotsPerCharge)); }

// The rounds a meter's charge holds: a round counts once its whole share is in (a little slack for float steps).
inline int Loaded(float charge, int capacity)
{
    return std::clamp(static_cast<int>(std::floor(charge * static_cast<float>(capacity) + 1e-3F)), 0, capacity);
}

inline float ChargeFor(int loaded, int capacity) { return std::clamp(static_cast<float>(loaded) / static_cast<float>(capacity), 0.0F, 1.0F); }

// One frame of the reload (PowerMeter::Step) with `reserve` rounds in the inventory: the rounds it loaded, which
// leave the inventory. A full reload so takes min(the magazine's space, the reserve).
inline int Reload(PowerMeter& meter, const Weapon& w, float dt, int reserve)
{
    const int capacity = Capacity(w), before = Loaded(meter.charge, capacity);
    meter.Step(dt, w, std::max(0, reserve));
    meter.charge = std::min(meter.charge, ChargeFor(before + std::max(0, reserve), capacity));
    return Loaded(meter.charge, capacity) - before;
}

// The trigger pulled with an empty magazine and nothing to load: the gun clicks dry.
inline bool Dry(int loaded, int reserve) { return loaded == 0 && reserve <= 0; }

// "No Cannonballs" for AmmoCannonBall's "Cannonball". The plural "{}s" is English grammar: other tables translate it "{}".
inline std::string NoneLeft(std::string_view name)
{
    return i18n::Format("No {}", name.empty() || name.back() == 's' ? std::string(name) : i18n::Format("{}s", name));
}

}
