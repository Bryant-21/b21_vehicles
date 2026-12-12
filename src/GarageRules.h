#pragma once

#include "VehicleRules.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// The vehicle menu (R on foot at a vehicle): Customize (its paint, its trailer's, its horn) and the trunk, the vehicle
// reference's own inventory, which holds up to the catalog's `trunk` weight.
namespace vehicles::garage {

// The horns Customize offers after the vehicle's own: this mod's SNDRs (B21_Vehicles.esp).
struct Horn {
    std::string_view name;
    std::uint32_t local;
};
inline constexpr std::array<Horn, 14> kHorns{{{"Beeper", 0x830}, {"Motorcycle", 0x831}, {"Work Horn", 0x832}, {"Vintage", 0x833},
    {"Classic", 0x834}, {"Compact", 0x835}, {"Air Horn", 0x836}, {"Big Rig", 0x837}, {"Truck", 0x838}, {"Industrial", 0x839},
    {"Sedan", 0x83A}, {"Sports", 0x83B}, {"Clown", 0x83C}, {"Bike Bell", 0x83D}}};

// How many of `count` items weighing `unitWeight` each go into a trunk holding `stored` of its `capacity`. Weightless
// ones all do.
inline std::uint32_t TrunkFits(float stored, float unitWeight, std::uint32_t count, float capacity)
{
    if (unitWeight <= 0.0F) return count;
    // A hair of slack: the stored weight is a float sum.
    const double room = static_cast<double>(capacity) - stored + 1e-3;
    return room <= 0.0 ? 0 : static_cast<std::uint32_t>(std::min<double>(count, std::floor(room / unitWeight)));
}

// Whether Customize has anything to choose: two paints for the vehicle or its trailer, a horn or a drive layout.
inline bool Customizable(const Config& c)
{
    return c.paints.size() > 1 || (c.trailer && c.trailer->vehicle.paints.size() > 1) || c.sounds.contains("horn") || DriveChoosable(c);
}

// Customize's Drive row: its values in DriveLayout's order, the first naming the catalog's own ("Default (Rear)").
inline constexpr std::array<std::string_view, 4> kDriveRow{"Default", "Front", "Rear", "All wheels"};

enum class Entry : std::uint8_t { kCustomize, kRename, kTrunk };

// The menu's own entries (other features' follow them). A wreck is only searched.
inline std::vector<Entry> MenuEntries(const Config& c, bool wrecked)
{
    std::vector<Entry> entries;
    if (!wrecked && Customizable(c)) entries.push_back(Entry::kCustomize);
    if (!wrecked) entries.push_back(Entry::kRename);
    if (c.trunk > 0.0F) entries.push_back(Entry::kTrunk);
    return entries;
}

// The longest name Rename keeps, in UTF-8 bytes.
inline constexpr std::size_t kMaxName = 32;

// A typed name as kept: control characters (a line break would split the activate prompt) dropped, spaces trimmed,
// cut to kMaxName bytes on a character boundary. Empty: the vehicle goes by its own name again.
inline std::string CleanName(std::string_view typed)
{
    std::string name;
    for (const char c : typed)
        if (static_cast<unsigned char>(c) >= 0x20 && c != 0x7F) name.push_back(c);
    const auto first = name.find_first_not_of(' ');
    if (first == std::string::npos) return {};
    name = name.substr(first, name.find_last_not_of(' ') - first + 1);
    if (name.size() > kMaxName) {
        std::size_t cut = kMaxName;
        while (cut > 0 && (static_cast<unsigned char>(name[cut]) & 0xC0) == 0x80) --cut;
        name.resize(cut);
        name.erase(name.find_last_not_of(' ') + 1);
    }
    return name;
}

// The player's name for a vehicle, else `own`.
inline std::string_view ShownName(std::string_view custom, std::string_view own) { return custom.empty() ? own : custom; }

// shortcut: a paint is post-war by its catalog name (Rusty, Dirty, Weathered); give Paint a flag if a name ever misleads.
inline bool Prewar(std::string_view paint)
{
    std::string lower(paint);
    std::ranges::transform(lower, lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return std::ranges::none_of(std::array<std::string_view, 3>{"rust", "dirty", "weathered"}, [&](auto word) { return lower.contains(word); });
}

// The vehicle menu's Restore: the first pre-war paint, for a vehicle painted post-war (`current`); none when it has no
// pre-war paint or already wears one.
inline std::optional<std::size_t> PrewarPaint(const std::vector<Paint>& paints, std::size_t current)
{
    if (current >= paints.size() || Prewar(paints[current].name)) return std::nullopt;
    const auto found = std::ranges::find_if(paints, [](const Paint& p) { return Prewar(p.name); });
    return found == paints.end() ? std::nullopt : std::optional{static_cast<std::size_t>(found - paints.begin())};
}

// The paint a carport builds `paints`' vehicle in over its pre-war `current`: the first post-war one;
// none when it has none or `current` is post-war already.
inline std::optional<std::size_t> CarportPaint(const std::vector<Paint>& paints, std::size_t current)
{
    if (current >= paints.size() || !Prewar(paints[current].name)) return std::nullopt;
    const auto worn = std::ranges::find_if(paints, [](const Paint& p) { return !Prewar(p.name); });
    return worn == paints.end() ? std::nullopt : std::optional{static_cast<std::size_t>(worn - paints.begin())};
}

// A material path as a swap compares it: lower case, without a leading "data\" or "materials\".
inline std::string MaterialKey(std::string_view path)
{
    std::string out(path);
    std::ranges::transform(out, out.begin(), [](unsigned char c) { return c == '/' ? '\\' : static_cast<char>(std::tolower(c)); });
    for (const std::string_view prefix : {"data\\", "materials\\"})
        if (out.starts_with(prefix)) out.erase(0, prefix.size());
    return out;
}

// Whether any paint's look (`looks[i]`, as HulkPaint takes them) has a material of `hulk`.
inline bool SharesAny(const std::vector<std::vector<std::string>>& looks, const std::vector<std::string>& hulk)
{
    return std::ranges::any_of(looks, [&](const auto& look) {
        return std::ranges::any_of(look, [&](const std::string& m) { return std::ranges::find(hulk, m) != hulk.end(); });
    });
}

// A restored world wreck keeps its colour: the paint whose swap shares the most replacement materials with the hulk's
// own swap (`looks[i]`: paint i's replacements, `hulk`: the hulk's, both MaterialKey), if one shares more than every
// other; else the first post-war paint (a hulk is post-war); else none (the model's own look).
inline std::optional<std::size_t> HulkPaint(const std::vector<Paint>& paints, const std::vector<std::vector<std::string>>& looks,
    const std::vector<std::string>& hulk)
{
    std::size_t best = 0, bestShared = 0, ties = 0;
    for (std::size_t i = 0; i < looks.size() && i < paints.size(); ++i) {
        const auto shared = static_cast<std::size_t>(std::ranges::count_if(looks[i], [&](const std::string& m) { return std::ranges::find(hulk, m) != hulk.end(); }));
        if (shared > bestShared) best = i, bestShared = shared, ties = 0;
        else if (shared && shared == bestShared) ++ties;
    }
    if (bestShared && !ties) return best;
    const auto postwar = std::ranges::find_if(paints, [](const Paint& p) { return !Prewar(p.name); });
    return postwar == paints.end() ? std::nullopt : std::optional{static_cast<std::size_t>(postwar - paints.begin())};
}

// Repainting (Customize's Paint and Trailer Paint rows) costs a little adhesive and oil, scrapped from junk as repairs
// are: once a visit to the menu, on the first step away from the paint it opened with. Stepping back to that paint, any
// step after the bill is paid, [Vehicles] bPaintCost off and god mode cost nothing.
inline constexpr std::uint32_t kPaintAdhesive = 2, kPaintOil = 2;
inline bool PaintCharges(bool enabled, bool godMode, bool paid, bool backToOpened) { return enabled && !godMode && !paid && !backToOpened; }
}
