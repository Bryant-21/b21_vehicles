#pragma once

#include "fusionframework/CoSave.h"

namespace RE { class TESObjectREFR; }

// Looting a world wreck (rules: LootRules.h): the vehicle menu's Loot entry on the wrecks Restore offers opens
// that wreck's own container, placed and filled once (co-save record LOOT: wreck, container). Main thread.
namespace vehicles::loot {
// Plugin load, for fusionframework::cosave::Add.
fusionframework::cosave::Handler CoSave();
// kGameDataReady: the Loot entry.
void Register();
// From [Vehicles] bLootWrecks: off, no wreck is Lootable (containers already placed keep what is in them).
void SetEnabled(bool on);
// A world wreck (repair::Wreck) while looting is on.
bool Lootable(RE::TESObjectREFR& wreck);
// The crosshair pick (main thread): a Lootable wreck is handed over as its container, placed the first time, so the
// game's quick-container list (Fusion HUD's quick loot) shows its loot. Anything else is returned as it is.
RE::TESObjectREFR* Pick(RE::TESObjectREFR* ref);
// The wreck a loot container stands for (its R menu is the wreck's); anything else as it is.
RE::TESObjectREFR* WreckFor(RE::TESObjectREFR* ref);
// A wreck restored into its vehicle (and disabled): its container is out of reach from then on, so it is deleted with
// whatever was left in it.
void Restored(const RE::TESObjectREFR& wreck);
}
