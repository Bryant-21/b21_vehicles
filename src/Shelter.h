#pragma once

#include "fusionframework/CoSave.h"

namespace RE { class PlayerCharacter; class TESObjectREFR; }
namespace vehicles { struct Config; }

// A rider seated in an `enclosed` vehicle is out of the weather: they are spared a share of the rads they take (a
// radiation storm's, the Glowing Sea's, the ground's), and with Nuclear Winter loaded its open-sky check finds a roof. A Heater
// (catalog `heater`) warms them while its engine runs, with Nuclear Winter's own heat marker.
// Nothing of Nuclear Winter is a master: its forms are looked up by id, and without it only the radiation is spared.
// Main thread, except the co-save handler.
namespace vehicles::shelter {
// kGameDataReady.
void Install();
// Plugin load, for fusionframework::cosave::Add: the heat marker placed for the Heater.
fusionframework::cosave::Handler CoSave();
// The share of the rads spared, 0 to 1.
void SetRadiation(float share);
// `config`'s Heater warms its riders, so its engine runs on for it.
bool Heats(const Config& config);
// Every frame: `seated`, the vehicle the player sits in (its fitted config), and whether its engine runs.
void Frame(RE::PlayerCharacter& player, RE::TESObjectREFR* seated, const Config* config, bool engineRunning);
}
