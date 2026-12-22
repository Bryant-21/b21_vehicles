#pragma once

#include "NpcDriveRules.h"

namespace vehicles::plazaspawn {

struct Entry {
    FormKey key;
    std::uint32_t weight, minLevel = 1;
};

inline std::size_t Append(const nlohmann::json& document, std::vector<Entry>& entries)
{
    const auto list = document.find("gunner_plaza");
    if (list == document.end()) return 0;
    if (!list->is_object()) return 1;
    std::size_t skipped = 0;
    for (const auto& [id, item] : list->items()) {
        const auto key = ParseKey(id);
        const auto positive = [&](const char* field, std::uint32_t fallback) -> std::uint32_t {
            const auto value = item.find(field);
            if (value == item.end()) return fallback;
            if (!value->is_number_integer()) return 0;
            const auto number = value->get<std::uint64_t>();
            return number <= 0xFFFF'FFFF ? static_cast<std::uint32_t>(number) : 0;
        };
        const auto weight = positive("weight", 0), minLevel = positive("min_level", 1);
        if (key && key->local && weight && minLevel) entries.push_back({*key, weight, minLevel});
        else ++skipped;
    }
    return skipped;
}

inline bool Compatible(const Config& c)
{
    if (!c.health || c.trunk <= 0 || c.damageTaken <= 0 || c.weapons.empty()) return false;
    const auto& main = c.weapons.front();
    if (main.drop || main.lob || main.broadside) return false;
    if (!c.rotor) return npcdrive::GroundCrew(c, true);
    if (c.plane || c.boat || c.hover || c.airship || c.mech || c.trailer || c.wheels.empty() || c.rotor->rotors.empty() ||
        c.rotor->rpm <= 0 || main.muzzles.empty() || c.gunners.size() > 2) return false;
    return std::ranges::all_of(c.gunners, [](const DoorGun& station) { return !station.onTrailer && npcdrive::HullGun(station.weapon); });
}

// Resolve after merging all catalogs. A missing plugin, model or driver seat must not consume a share of the roll.
template <class Loaded>
std::optional<FormKey> Choose(std::uint32_t level, float roll, const std::vector<Entry>& additions, Loaded loaded)
{
    std::vector<Entry> pool;
    std::uint64_t total = 0;
    const auto offer = [&](const Entry& entry) {
        if (level < entry.minLevel || !loaded(entry.key)) return;
        total += entry.weight;
        pool.push_back(entry);
    };
    offer({npcdrive::kPlazaApc, level < 20 ? 60u : level < 40 ? 30u : 20u});
    offer({npcdrive::kPlazaTank, level < 20 ? 30u : level < 40 ? 50u : 35u});
    offer({{"B21_Vehicles.esp", 0x0009B0}, level < 20 ? 10u : level < 40 ? 20u : 45u});
    for (const auto& entry : additions) offer(entry);
    if (pool.empty()) return {};
    std::uint64_t through = 0;
    for (const auto& entry : pool) {
        through += entry.weight;
        if (roll < static_cast<float>(through) / static_cast<float>(total)) return entry.key;
    }
    return pool.back().key;
}

}
