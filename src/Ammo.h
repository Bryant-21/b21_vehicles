#pragma once

#include "VehicleRules.h"

#include "fusionframework/CoSave.h"

namespace RE {
class NiPoint3;
class TESAmmo;
class TESObjectREFR;
class TESObjectWEAP;
}

// Limited ammo (rules: AmmoRules.h): the rounds left in each vehicle reference's magazines, kept in the co-save.
// Main thread, except the co-save handler.
namespace vehicles::ammo {
// [Vehicles] bAmmo. Off: every gun refills for free.
void SetEnabled(bool on);
bool Enabled();
// Plugin load, for fusionframework::cosave::Add.
fusionframework::cosave::Handler CoSave();
// Each frame (main thread): forgets what a vehicle deleted since had, before a new reference can get its form id.
void Prune();
// The rounds of `ammo` the player and `vehicle`'s trunk hold.
int Reserve(const RE::TESObjectREFR& vehicle, const RE::TESAmmo& ammo);
// Getting in: `meter` holds what `weapon`'s magazine (its `slot`: AmmoRules.h) in `vehicle` was left with (none kept: empty, so it loads).
void Restore(const RE::TESObjectREFR& vehicle, const RE::TESObjectWEAP& weapon, std::uint32_t slot, const Weapon& config, PowerMeter& meter);
// The rounds in that magazine, which is forgotten.
int TakeOut(const RE::TESObjectREFR& vehicle, const RE::TESObjectWEAP& weapon, std::uint32_t slot);
// One frame of the reload: the meter loads from the player's rounds, then the trunk's, which are used up, and the magazine
// is kept for the vehicle.
void Reload(RE::TESObjectREFR& vehicle, const RE::TESObjectWEAP& weapon, std::uint32_t slot, RE::TESAmmo& type,
    const Weapon& config, PowerMeter& meter, float dt);
// The trigger pulled: an empty magazine with nothing to load clicks dry at `at`, saying so once until it loads again.
void Trigger(const RE::TESObjectREFR& vehicle, RE::TESAmmo& type, const Weapon& config, const PowerMeter& meter, const RE::NiPoint3& at);
}
