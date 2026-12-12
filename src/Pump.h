#pragma once

#include "fusionframework/CoSave.h"

namespace RE { class TESObjectREFR; }

// Coolant pumps (rules: PumpRules.h): the bases in Data/F4SE/Plugins/B21_Vehicles/Pumps/*.json get the R prompt
// R) Collect (a vehicle menu entry without a vehicle, as a world wreck's Restore), which gives Coolant once a game day
// per placed reference. When each was last collected is kept in the co-save. Main thread, except the co-save handler.
namespace vehicles::pump {
// kGameDataReady: reads the pump catalogs and adds the Collect entry.
void Register();
// A placed pump that can be offered (whether or not it is dry); the static-pick hook (Repair.cpp) lets it through.
bool Collectable(RE::TESObjectREFR& ref);
// Plugin load, for fusionframework::cosave::Add.
fusionframework::cosave::Handler CoSave();
}
