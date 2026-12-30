#pragma once

#include "ModRules.h"

#include "fusionframework/CoSave.h"

#include <string>
#include <vector>

// Vehicle mods, the engine's half (ModRules.h the rules): the files read, the mods each vehicle reference has fitted,
// kept in the co-save, the config it drives on with them, and their parts on its 3D.
namespace vehicles::mods {

// Before the catalogs' vehicles are set up (ReadVehicleData).
void Load();
const Library& All();
RE::NiPointer<RE::NiNode> PlainPart(RE::NiNode& model);
RE::NiPointer<RE::NiNode> LoadPart(const std::string& path, const Config& config, const char* where);

// `vehicle`'s config with its mods fitted, `own` (its base's) with none. Any thread; what it returns is never freed.
const Config& With(const RE::TESObjectREFR& vehicle, const Config& own);
// The same for a vehicle that is only shown.
const Config& With(const std::vector<std::string>& ids, const Config& own);

// The mods fitted to `vehicle`, those whose file is gone too. Any thread.
std::vector<std::string> Of(const RE::TESObjectREFR& vehicle);
// Fits exactly `ids`, on a vehicle nobody drives. Main thread.
void Set(RE::TESObjectREFR& vehicle, std::vector<std::string> ids);
// Whether the Launch Deck's runway now holds walkers. Main thread.
bool SyncLaunchDeck(RE::TESObjectREFR& vehicle, const Config& config);

bool Pending(const RE::TESObjectREFR& vehicle);

// The existing nearby-reference pass also sees scriptless poles, which can skip TESObjectLoadedEvent.
void ObserveCloth(RE::TESObjectREFR& ref);
// Each frame (main thread), before garage::Update paints: puts the mods' parts on vehicles whose 3D (re)loaded.
void Update(float delta);
void ResetModels();
// Puts `ids`' parts on a model that has never been drawn (the garage's preview) of the vehicle `own` is the config of.
void DressModel(RE::NiAVObject& model, const Config& own, const std::vector<std::string>& ids);

// Plugin load, for fusionframework::cosave::Add.
fusionframework::cosave::Handler CoSave();

}
