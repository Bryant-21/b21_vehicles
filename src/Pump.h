#pragma once

#include "fusionframework/CoSave.h"

namespace RE { class TESObjectREFR; }

#include <span>

namespace vehicles { struct Box; }

// Coolant pumps (rules: PumpRules.h): the bases in Data/F4SE/Plugins/B21_Vehicles/Pumps/*.json get the R prompt
// R) Collect (a vehicle menu entry without a vehicle, as a world wreck's Restore), which gives Coolant once a game day
// per placed reference. When each was last collected is kept in the co-save. Main thread, except the co-save handler.
namespace vehicles::pump {
// kGameDataReady: reads the pump catalogs and adds the Collect entry.
void Register();
// A placed pump that can be offered (whether or not it is dry); the static-pick hook (Repair.cpp) lets it through.
bool Collectable(RE::TESObjectREFR& ref);
// The pumps in the model of a larger object (a whole Red Rocket station), in its frame; empty for one that is a pump itself.
std::span<const Box> Parts(const RE::TESObjectREFR& ref);
// The one of its Parts the camera looks at, which Collect then empties.
void Aim(const RE::TESObjectREFR& ref, std::size_t part);
// kGameDataReady: the general stores always have a tank of coolant.
void StockVendors();
// Plugin load, for fusionframework::cosave::Add.
fusionframework::cosave::Handler CoSave();
}
