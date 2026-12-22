#pragma once

#include "PlaneRules.h"
#include "VehicleRules.h"

#include "fusionframework/CoSave.h"

namespace RE { class TESObjectREFR; }

// [Vehicles] bVehiclePartDamage: a shot part of a catalog vehicle (PartRules.h) takes its share of the damage and comes off at
// its share of the vehicle's health, and VATS targets the vehicles others drive and their parts. Which parts are off is kept in the co-save until a repair. Main thread, except
// the hit queue and the co-save handler.
namespace vehicles::vats {
// Main thread. The first time on installs the hooks; off, every part is back on and forgotten.
void SetEnabled(bool on);
// Before loading another save, while the old references and their hidden parts are still available.
void ResetParts();
// Even with optional part damage off, the Gunner crew's hull is a target.
void SetCrewTarget(std::uint32_t id);
// Plugin load, for fusionframework::cosave::Add.
fusionframework::cosave::Handler CoSave();
// Every frame: the parts the hits since the last frame took off, and the ones off kept hidden on a reloaded 3D.
void Frame(float delta);
// Every repair (Restore): its parts back on.
void Repair(RE::TESObjectREFR& ref);
// Before its mods change: the parts off are shown, and the next Frame hides those it still has. A mod may take away a part that is off.
void Refit(RE::TESObjectREFR& ref);
// Bit i: wheel i of the vehicle (its FormID, havok::VehicleObjects::ref) is off. Any thread: the wheel casts read it.
std::uint32_t LostWheels(std::uint32_t ref);
plane::Wings WingsOf(const RE::TESObjectREFR& ref);
// A rotor or a wing is off: a rotorcraft cannot fly on.
bool LostLift(const RE::TESObjectREFR& ref);
}
