#pragma once

#include "VehicleRules.h"

#include <nlohmann/json.hpp>

#include <optional>
#include <random>
#include <vector>

// Coolant pumps, the engine-free half (Pump.cpp is the engine's): a placed reference of a catalog's pump base gives
// the player kMinYield..kMaxYield Coolant, then nothing until kRefillDays of game time have passed.
namespace vehicles::pump {

// 24 in-game hours, in GameDaysPassed.
inline constexpr float kRefillDays = 1.0F;
inline constexpr int kMinYield = 1;
inline constexpr int kMaxYield = 25;

// Last collected on game day `last` (none: never): it can be collected on `today`.
inline bool Ready(std::optional<float> last, float today) { return !last || today - *last >= kRefillDays; }

// Game hours until it can be collected again; 0 when it can.
inline float HoursLeft(std::optional<float> last, float today) { return Ready(last, today) ? 0.0F : (kRefillDays - (today - *last)) * 24.0F; }

template <class Rng>
int Yield(Rng& rng)
{
    return std::uniform_int_distribution<int>(kMinYield, kMaxYield)(rng);
}

// A pump catalog: {"coolant_pumps": {"Plugin|ObjectID": "EditorID", ...}}. A malformed key is skipped.
inline std::vector<FormKey> ParseBases(const nlohmann::json& document)
{
    std::vector<FormKey> out;
    const auto pumps = document.is_object() ? document.find("coolant_pumps") : document.end();
    if (pumps == document.end() || !pumps->is_object()) return out;
    for (const auto& [key, _] : pumps->items())
        if (auto parsed = ParseKey(key)) out.push_back(std::move(*parsed));
    return out;
}

}
