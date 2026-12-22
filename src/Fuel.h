#pragma once

#include "FuelRules.h"
#include "fusionframework/CoSave.h"

#include <optional>

#include <cstdint>
#include <string>
#include <vector>

namespace RE { class TESObjectREFR; class TESBoundObject; }
namespace vehicles { struct Config; }

// Fuel (rules: FuelRules.h): the charge in each vehicle reference, kept in the co-save: its fusion core's, or for a
// Coolant or Oil vehicle its tank of the player's Coolant or Oil.
// Main thread, except the co-save handler.
namespace vehicles::fuel {
// [Vehicles] bFuel. Off: no drain, no meter, nothing taken from the inventory.
void SetEnabled(bool on);
void SetAutoScrapOil(bool on);
RE::TESBoundObject* RefillItem(const Config& config);
// [Vehicles] fFuelUse: scales the burn, clamped to 0.1..5.
void SetUse(float scale);
// Plugin load, for fusionframework::cosave::Add.
fusionframework::cosave::Handler CoSave();
// Each frame (main thread): forgets what a vehicle deleted since had, before a new reference can get its form id.
void Prune();
// Getting in: a vehicle without a core, or with a spent one, takes the player's most charged core; a tanked one
// fills its tank with what it has room for of the player's Coolant or Oil. What the player lacks comes from its trunk.
void Board(RE::TESObjectREFR& vehicle, const Config& config);
// A vehicle just built comes fuelled.
void FillNew(const RE::TESObjectREFR& vehicle);
// One frame at `load` (0..1) in a vehicle burning `rate` cores per half hour at full load: the charge left, 0 when
// the engine is dead. A core that runs dry is used up and the player's next one goes in; a dry tank fills again.
// Always 1 with fuel off. Without `refill` (nobody aboard) a spent core or tank stays spent.
float Burn(RE::TESObjectREFR& vehicle, float rate, float load, float seconds, const Config& config, float* retrySeconds = nullptr, bool refill = true);
// The engine as the player left it, running or off. Kept in the co-save.
void LeaveEngine(const RE::TESObjectREFR& vehicle, bool running);
// Ran dry with nobody aboard, or was bailed out of: as if never left.
void ForgetEngine(std::uint32_t vehicle);
// The vehicles left running.
std::vector<std::uint32_t> Running();
// What the HUD meter says it burns: MeterName, or an item fuel's name in capitals.
std::string MeterName(const Config& config);
// The HUD meter's charge, a double for the burn rate's frame-to-frame steps; none with fuel off.
std::optional<double> Shown(const RE::TESObjectREFR& vehicle);
// [Vehicles] bAntifreeze: with Nuclear Winter loaded and fuel on, Burn drains NeedsAntifreeze engines' anti-freeze
// (FuelRules.h) and a seized one burns 0.
void SetAntifreeze(bool on);
// The HUD's engine temperature: heat 0..1 and the anti-freeze level; none when the rule is off for it.
struct ColdEngine {
    float heat = kRunningHeat;
    double antifreeze = 1.0;
};
std::optional<ColdEngine> Cold(const RE::TESObjectREFR& vehicle, const Config& config);
}
