#pragma once

#include "VehicleRules.h"

#include <nlohmann/json.hpp>

#include <algorithm>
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

// A base that is a pump, or whose model has pumps in it: each one's bounds in the model's frame, in `parts`.
struct PumpBase {
    FormKey key;
    std::vector<Box> parts;
};

inline std::optional<Box> ParsePart(const nlohmann::json& bounds)
{
    if (!bounds.is_array() || bounds.size() != 6 || !std::ranges::all_of(bounds, [](const auto& n) { return n.is_number(); })) return std::nullopt;
    const auto at = [&](std::size_t i) { return bounds[i].template get<float>(); };
    return Box{{at(0), at(1), at(2)}, {at(3), at(4), at(5)}};
}

// A pump catalog: {"coolant_pumps": {"Plugin|ObjectID": "EditorID", ...}}, or {"parts": [[min x, y, z, max x, y, z], ...]}
// for a model with pumps in it. A malformed entry is skipped: without its parts a whole building would be a pump.
inline std::vector<PumpBase> ParseBases(const nlohmann::json& document)
{
    std::vector<PumpBase> out;
    const auto pumps = document.is_object() ? document.find("coolant_pumps") : document.end();
    if (pumps == document.end() || !pumps->is_object()) return out;
    for (const auto& [key, value] : pumps->items()) {
        auto parsed = ParseKey(key);
        if (!parsed) continue;
        PumpBase base{std::move(*parsed), {}};
        if (value.is_object()) {
            for (const auto& bounds : value.value("parts", nlohmann::json::array()))
                if (const auto part = ParsePart(bounds)) base.parts.push_back(*part);
            if (base.parts.empty()) continue;
        }
        out.push_back(std::move(base));
    }
    return out;
}

}
