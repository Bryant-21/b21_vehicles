#pragma once

#include "fusionframework/CoSave.h"

#include <cstdint>
#include <vector>

namespace RE {
class PlayerCharacter;
class TESObjectREFR;
}

// The player's vehicles (rules: RepairRules.h Owners): theirs from the first drive, kept in the co-save, marked with
// their name on Fusion HUD's compass (FUSIONHUD_Provider::compassMarkers) while within repair::kCompassRange and on
// FusionMap wherever they are (its marker message; repair::MapStale).
namespace vehicles::owned {
// Plugin load, for fusionframework::cosave::Add.
fusionframework::cosave::Handler CoSave();
// kGameDataReady: the compass provider (nothing without Fusion HUD).
void Register();
// Main thread, getting in: the first drive makes the vehicle the player's.
void Drive(const RE::TESObjectREFR& vehicle);
bool Owns(const RE::TESObjectREFR& vehicle);
// Main thread: no longer the player's (Scrap vehicle): off the list, its map marker cleared, the compass refreshed.
void Forget(RE::TESObjectREFR& vehicle);
// A temporary reference (a console spawn, one a plugin placed) leaves memory with its cell, where nothing can find or move
// it. The engine's own promotion keeps it, as it does a linked reference, and is saved with it; the base as its owner, since
// SetLinkedRef takes back one owned by the reference itself.
void Keep(RE::TESObjectREFR& vehicle);
// The player's vehicles, by FormID (ascending).
std::vector<std::uint32_t> Ids();
// How many of them are temporary references the engine unloaded: out of the form table until their cell loads, so nothing
// can name or move them. Only those not seen since the plugin keeps owned vehicles in memory (Keep).
std::size_t OutOfReach();
// [Vehicles] bCompassMarkers: off, the provider hands Fusion HUD no points (the map keeps its markers). Any thread.
void SetCompass(bool on);
void HomeMarkerMoved();
// Main thread, every frame: the compass points, refreshed a few times a second, and the map markers every
// two seconds. `driving`: the vehicle the player sits in, which has no compass point.
void Update(RE::PlayerCharacter& player, const RE::TESObjectREFR* driving, RE::TESObjectREFR* trader, float delta);
}
