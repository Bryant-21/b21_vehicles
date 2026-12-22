#pragma once

#include "UiText.h"
#include "VehicleMenu.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <format>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

// Repair, wrecks and owned vehicles, the engine-free half (Repair.cpp, Owned.cpp and Vehicles.cpp's health section are
// the engine's). Shares are of the catalog health: 1 is a vehicle as new, 0 a wreck.
namespace vehicles::repair {

// The scrap a vehicle's repairs take, FO4's own components (a workbench's): what bringing it from nothing to full
// health costs (catalog `repair`). Junk counts for the components it scraps into.
enum Part : std::size_t { kSteel, kRubber, kOil, kGears, kScrews, kCircuitry, kParts };
using Bill = std::array<std::uint32_t, kParts>;
inline constexpr std::array<std::string_view, kParts> kPartNames{"steel", "rubber", "oil", "gears", "screws", "circuitry"};

// A 1000-health car's bill; a catalog without `repair` gets it scaled by its health, so a bigger vehicle costs more.
inline constexpr Bill kCarBill{20, 8, 4, 4, 8, 2};
inline constexpr float kCarHealth = 1000.0F;

inline Bill DefaultBill(std::uint32_t health)
{
    Bill out{};
    const float scale = static_cast<float>(health) / kCarHealth;
    for (std::size_t i = 0; i < kParts; ++i)
        out[i] = kCarBill[i] ? std::max(1u, static_cast<std::uint32_t>(std::lround(static_cast<float>(kCarBill[i]) * scale))) : 0;
    return out;
}

// Rebuilding a wreck (its own model back, full health) costs this many full repairs, all at once: one, as repairing
// it from nothing would.
inline constexpr float kRebuildFactor = 1.0F;
// The B21_CND repair kits a full repair or a wreck's rebuild takes, and the improved kits, unless the vehicle's
// catalog sets `repair_kits`; each kit puts back that share of full health.
inline constexpr std::uint32_t kKitsForFull = 2, kImprovedKitsForFull = 1;
inline constexpr float kKitShare = 1.0F / kKitsForFull, kImprovedKitShare = 1.0F / kImprovedKitsForFull;
// Under this missing share a vehicle counts as whole: nothing to repair.
inline constexpr float kWhole = 0.005F;
// What the improved kits of a full repair bring a vehicle to, as B21_CND's do for gear.
inline constexpr float kOverRepaired = 1.5F;

// What one way of repairing does now: the health share after it and what it takes. `possible` false: nothing to
// repair, or the player lacks what it needs (the costs are then what a full repair or the rebuild would take).
struct Plan {
    bool possible = false;
    float after = 0;
    std::uint32_t kits = 0;
    Bill scrap{};
};

inline bool Whole(float share) { return share >= 1.0F - kWhole; }

inline std::uint32_t StimpakCost(bool creature, std::optional<float> condition)
{
    return creature && condition && !Whole(*condition) ? 1u : 0u;
}

// With kits each putting back `share` of `full` (1, or kOverRepaired): as many as the missing share needs (the last may
// be part spent), up to `have`; a wreck needs all its rebuild's at once.
inline Plan KitPlan(float condition, bool wreck, float share, std::uint32_t have, float full = 1.0F)
{
    Plan out;
    if (share <= 0.0F) return out;
    if (wreck) {
        out.kits = static_cast<std::uint32_t>(std::ceil(kRebuildFactor / share - 1e-4F));
        out.after = full;
        out.possible = have >= out.kits;
        return out;
    }
    condition = std::max(condition, 0.0F);
    const float missing = std::max(full - condition, 0.0F), kit = share * full;
    const auto needed = static_cast<std::uint32_t>(std::ceil(missing / kit - 1e-4F));
    out.kits = std::min(needed, have);
    out.possible = missing > kWhole && out.kits > 0;
    if (!out.possible) out.kits = needed;
    out.after = out.possible ? std::min(full, condition + static_cast<float>(out.kits) * kit) : condition;
    return out;
}

// With scrap: repairs in proportion to what is spent, as far as the scarcest part of the bill goes; a wreck needs
// kRebuildFactor bills at once.
inline Plan ScrapPlan(float condition, bool wreck, const Bill& bill, const Bill& have)
{
    Plan out;
    if (wreck) {
        out.possible = true;
        for (std::size_t i = 0; i < kParts; ++i) {
            out.scrap[i] = static_cast<std::uint32_t>(std::ceil(static_cast<float>(bill[i]) * kRebuildFactor - 1e-4F));
            out.possible = out.possible && have[i] >= out.scrap[i];
        }
        out.after = 1.0F;
        return out;
    }
    condition = std::clamp(condition, 0.0F, 1.0F);
    const float missing = 1.0F - condition;
    float afford = missing;
    for (std::size_t i = 0; i < kParts; ++i)
        if (bill[i]) afford = std::min(afford, static_cast<float>(have[i]) / static_cast<float>(bill[i]));
    out.possible = !Whole(condition) && afford >= kWhole;
    const float share = out.possible ? afford : missing;
    for (std::size_t i = 0; i < kParts; ++i) out.scrap[i] = static_cast<std::uint32_t>(std::ceil(static_cast<float>(bill[i]) * share - 1e-4F));
    out.after = out.possible ? condition + share : condition;
    return out;
}

// God mode (tgm): any damage, or a wreck, is repaired to full for nothing.
inline Plan FreePlan(float condition, bool wreck) { return {.possible = wreck || !Whole(condition), .after = 1.0F}; }

// --- The Repair page -------------------------------------------------------------------------------------------

enum class Method : std::uint8_t { kKit, kImprovedKit, kScrap };

// One way of repairing: what it does now (`plan`), what a full repair or the rebuild takes (`full`: the page's needs)
// and what the player holds.
struct Way {
    Method method = Method::kScrap;
    Plan plan, full;
    std::uint32_t kitsHeld = 0;
    Bill scrapHeld{};
    // The kits are B21_CND's vehicle kits alone (its separate kits on): the page names them so.
    bool vehicleKits = false;
    // God mode's: a scrap way whose bill is empty.
    bool free = false;
};

// Above the page's rows: the condition, or that a wreck is rebuilt whole.
inline std::string Status(float condition, bool wreck)
{
    return wreck ? i18n::Text("Wrecked: full rebuild") : i18n::Format("Condition {:.0f}%", std::max(condition, 0.0F) * 100.0F);
}

// A row's scrap lines: each part `need` asks for, against what the player holds.
inline std::vector<menu::Need> ScrapNeeds(const Bill& need, const Bill& have)
{
    std::vector<menu::Need> out;
    for (std::size_t i = 0; i < kParts; ++i) {
        if (!need[i]) continue;
        std::string name{kPartNames[i]};
        name[0] = static_cast<char>(name[0] - 'a' + 'A');
        out.push_back({i18n::Text(name), need[i], have[i]});
    }
    return out;
}

// The page's row for `way`: what it does, or what it lacks, right of its name; the full repair's needs against what the
// player holds; off, with a note, when it would leave the vehicle burning (`putsOutFire` false).
inline menu::Option Describe(const Way& way, float condition, bool wreck, bool putsOutFire)
{
    const bool kit = way.method != Method::kScrap, improved = way.method == Method::kImprovedKit;
    const auto& plan = way.plan;
    menu::Option out{.label = !kit ? i18n::Text("Scrap")
        : way.vehicleKits ? (improved ? i18n::Text("Improved vehicle kits") : i18n::Text("Vehicle kits"))
        : improved ? i18n::Text("Improved kits") : i18n::Text("Repair kits")};
    out.enabled = plan.possible && putsOutFire;
    // An improved kit still has something to do for a whole vehicle.
    if (!wreck && Whole(condition) && !way.full.possible) {
        out.cost = i18n::Text("Nothing to repair");
        return out;
    }
    if (way.free) {
        out.label = i18n::Text("God mode");
        out.cost = wreck ? i18n::Text("Rebuild (free)") : i18n::Text("Repair to 100% (free)");
        return out;
    }
    if (kit) out.needs.push_back({way.vehicleKits ? (improved ? i18n::Text("Improved vehicle repair kits") : i18n::Text("Vehicle repair kits"))
                                  : improved ? i18n::Text("Improved repair kits") : i18n::Text("Repair kits"), way.full.kits, way.kitsHeld});
    else out.needs = ScrapNeeds(way.full.scrap, way.scrapHeld);
    if (!plan.possible) out.cost = !kit ? i18n::Text("Need more scrap")
        : way.full.kits == 1 ? i18n::Format("Need {} kit (have {})", way.full.kits, way.kitsHeld)
        : i18n::Format("Need {} kits (have {})", way.full.kits, way.kitsHeld);
    else if (wreck) out.cost = i18n::Text("Rebuild");
    else if (Whole(plan.after)) out.cost = i18n::Format("Repair to {:.0f}%", plan.after * 100.0F);
    else out.cost = i18n::Format("Repairs {:.0f}%", (plan.after - condition) * 100.0F);
    if (plan.possible && !putsOutFire) out.note = i18n::Text("Too little to put the fire out");
    return out;
}

// --- Restoring a world wreck -----------------------------------------------------------------------------------

// A burned-out vanilla hulk (a catalog's `hulks`) restored into that vehicle costs this many of its full repairs, times
// [Vehicles] fRestoreCost, and its catalog's `restore_items`; a wreck of its own is rebuilt for kRebuildFactor. The
// tank, the costliest, takes 160 steel. 2.5 until the user found it steep (2026-12-14).
inline constexpr float kRestoreFactor = 2.0F;
// fRestoreCost's range.
inline constexpr float kMinRestoreScale = 0.1F, kMaxRestoreScale = 10.0F;

inline Bill RestoreBill(const Bill& bill, float scale)
{
    const float factor = std::clamp(scale, kMinRestoreScale, kMaxRestoreScale) * kRestoreFactor;
    Bill out{};
    for (std::size_t i = 0; i < kParts; ++i)
        out[i] = bill[i] ? std::max(1u, static_cast<std::uint32_t>(std::ceil(static_cast<float>(bill[i]) * factor - 1e-4F))) : 0;
    return out;
}

// Scrap vehicle (the vehicle menu): half of each part of its build bill (`build`: RestoreBill at the
// current fRestoreCost, what a restore or a terminal charges), rounded down. Never the build's items (caps, cores).
inline Bill ScrapRefund(const Bill& build)
{
    Bill out{};
    for (std::size_t i = 0; i < kParts; ++i) out[i] = build[i] / 2;
    return out;
}

// "12 Steel, 4 Rubber": the parts of `bill` that are not 0 (ScrapNeeds' names), as the scrap confirm and notice list them.
inline std::string BillText(const Bill& bill)
{
    std::string out;
    for (std::size_t i = 0; i < kParts; ++i) {
        if (!bill[i]) continue;
        std::string name{kPartNames[i]};
        name[0] = static_cast<char>(name[0] - 'a' + 'A');
        out += std::format("{}{} {}", out.empty() ? "" : ", ", bill[i], i18n::Text(name));
    }
    return out;
}

// All of `cost` and every item's count at once; nothing less restores.
inline bool CanRestore(const Bill& cost, const Bill& have, const std::vector<menu::Need>& items)
{
    for (std::size_t i = 0; i < kParts; ++i)
        if (have[i] < cost[i]) return false;
    return std::ranges::all_of(items, [](const menu::Need& item) { return item.have >= item.need; });
}

inline std::string RestoreStatus(std::string_view vehicle) { return i18n::Format("Burned-out wreck: restore it to a working {}", vehicle); }

// The Restore page's one row: the scrap, then each item (`items`: label, count, held), have / need; god mode's free.
inline menu::Option DescribeRestore(const Bill& cost, const Bill& have, const std::vector<menu::Need>& items, bool free,
    std::string label = i18n::Text("Scrap"))
{
    if (free) return {.label = i18n::Text("God mode"), .cost = i18n::Text("Restore (free)")};
    menu::Option out{.label = std::move(label), .cost = i18n::Text("Restore"), .needs = ScrapNeeds(cost, have), .enabled = CanRestore(cost, have, items)};
    out.needs.insert(out.needs.end(), items.begin(), items.end());
    if (!CanRestore(cost, have, {})) out.cost = i18n::Text("Need more scrap");
    else if (const auto missing = std::ranges::find_if(items, [](const menu::Need& item) { return item.have < item.need; }); missing != items.end())
        out.cost = i18n::Format("Missing {}", missing->label);
    return out;
}

// --- The airship's shipyard terminal -----------------------------------------------------------------------------

inline std::string BaysStatus(std::size_t free, std::size_t all) { return i18n::Format("Free docking bays: {} of {}", free, all); }

// A vertibird's row: the caps and cores (`items`), then the scrap. Nothing is built without a free docking bay.
// `perk`: the perk it asks for (none when empty), which the player lacks when `perkMissing`.
inline menu::Option DescribeBuild(std::string name, const Bill& cost, const Bill& have, const std::vector<menu::Need>& items, bool free, bool bay,
    std::string perk = {}, bool perkMissing = false)
{
    menu::Option out{.label = std::move(name), .cost = free ? i18n::Text("Build (free)") : i18n::Text("Build"), .perk = std::move(perk),
        .perkMissing = perkMissing, .enabled = bay};
    if (!free) {
        auto row = DescribeRestore(cost, have, items, false);
        out.needs = items;
        const auto scrap = ScrapNeeds(cost, have);
        out.needs.insert(out.needs.end(), scrap.begin(), scrap.end());
        out.enabled = bay && row.enabled && !perkMissing;
        if (!row.enabled) out.cost = perkMissing ? i18n::Format("{} and a perk", row.cost) : std::move(row.cost);
        else if (perkMissing) out.cost = i18n::Text("Missing perk");
    }
    if (!bay) out.cost = i18n::Text("No free docking bay");
    return out;
}

// --- Restoring a vehicle's pre-war paint -------------------------------------------------------------------------

// The vehicle menu's Restore repaints a post-war vehicle pre-war for paint cans, acid and coolant: a 1000-health car's
// amounts, scaled as the vehicle's repair bill is to kCarBill (so by health, as DefaultBill, unless its catalog sets `repair`).
struct PrewarBill {
    std::uint32_t paint = 0, acid = 0, coolant = 0;
};
inline constexpr PrewarBill kCarPrewar{2, 4, 2};

inline PrewarBill PrewarCost(const Bill& repair)
{
    float total = 0, car = 0;
    for (std::size_t i = 0; i < kParts; ++i) total += static_cast<float>(repair[i]), car += static_cast<float>(kCarBill[i]);
    const float scale = total / car;
    const auto scaled = [&](std::uint32_t n) { return std::max(1u, static_cast<std::uint32_t>(std::lround(static_cast<float>(n) * scale))); };
    return {scaled(kCarPrewar.paint), scaled(kCarPrewar.acid), scaled(kCarPrewar.coolant)};
}

inline std::string PrewarStatus(std::string_view paint) { return i18n::Format("Post-war paint: restore it to pre-war {}", paint); }

// --- Owned vehicles --------------------------------------------------------------------------------------------

// An owned vehicle is on the compass within this distance (game units, about 500 m), unless the player is driving it.
inline constexpr float kCompassRange = 35000.0F;

inline bool OnCompass(bool owned, bool driven, float distance) { return owned && !driven && distance <= kCompassRange; }

// The player's vehicles (reference form IDs): a vehicle becomes theirs the first time they drive it and stays theirs,
// wrecked or not.
struct Owners {
    std::set<std::uint32_t> ids;
    // True the first time.
    bool Drive(std::uint32_t id) { return ids.insert(id).second; }
    bool Owns(std::uint32_t id) const { return ids.contains(id); }
};

// Who a workshop item's terminal takes from: its settlement's workbench, then the player, as vanilla's workshop builds
// do (Workshop::CollectLinkedWorkshopContainers puts the workbench first and the player last). How many of `need` each
// holder gives, in that order, from what each holds; the rest, past all of them, is not taken.
inline std::vector<std::uint32_t> TakeSplit(const std::vector<std::uint32_t>& held, std::uint32_t need)
{
    std::vector<std::uint32_t> out;
    for (const auto have : held) {
        out.push_back(std::min(have, need));
        need -= out.back();
    }
    return out;
}

// An owned vehicle's marker on FusionMap, as last sent: its worldspace, place and name.
struct MapMark {
    std::uint32_t world = 0;
    float x = 0, y = 0, z = 0;
    std::string label, icon;
};
// The map logs every marker message, so a vehicle's goes again only once it has moved this far (game units, ~3.6 m).
inline constexpr float kMapMoveUnits = 256.0F;

// The icon atlas may finish loading after a parked vehicle's first update.
inline bool MapStale(const MapMark* sent, const MapMark& now, bool fastTravel = false)
{
    if (!sent) return true;
    const float dx = now.x - sent->x, dy = now.y - sent->y, dz = now.z - sent->z;
    const float threshold = fastTravel ? 0.0F : kMapMoveUnits;
    return now.world != sent->world || now.label != sent->label || now.icon != sent->icon || dx * dx + dy * dy + dz * dz > threshold * threshold;
}
// The sound a terminal's build plays, as a vanilla workbench's craft: for a land vehicle or aircraft the steel
// component's crafting sound (c_Steel's CUSD, UIModsComponentsMetalHeavy 020A53), for a boat the water component's
// (UIModsComponentsWater 16EB60), both Fallout4.esm. At the new vehicle when it is within kBuiltEarshot of the player,
// else at the player.
inline constexpr float kBuiltEarshot = 2000.0F;
struct BuiltSound {
    std::uint32_t sndr = 0;
    bool atVehicle = false;
};
inline BuiltSound BuiltSoundOf(bool boat, float distance) { return {boat ? 0x16EB60U : 0x020A53U, distance <= kBuiltEarshot}; }


// The compass word for a way (dx east, dy north).
inline std::string_view CompassWay(float dx, float dy)
{
    static constexpr std::array<std::string_view, 8> kWays{"north", "north-east", "east", "south-east", "south", "south-west", "west", "north-west"};
    const float bearing = std::atan2(dx, dy) * 180.0F / 3.14159265F;  // clockwise from north
    return kWays[static_cast<std::size_t>(std::lround((bearing < 0 ? bearing + 360.0F : bearing) / 45.0F)) % kWays.size()];
}

// How far and which way (dx east, dy north, game units: 70 a metre): "49 m north-west".
inline std::string FarAndWay(float dx, float dy, bool imperial)
{
    const float metres = std::hypot(dx, dy) / 70.0F;
    const auto way = CompassWay(dx, dy);
    return imperial ? i18n::Format("{:.0f} ft {}", metres * 3.28084F, i18n::Text(way)) : i18n::Format("{:.0f} m {}", metres, i18n::Text(way));
}

// Why a submarine will not move, or could not be moved: `deep` is the way to the nearest water deep enough for it (east,
// north), none if there is none in reach. `driven`: the unstuck key takes it there.
inline std::string ShallowNotice(std::string_view name, std::optional<std::array<float, 2>> deep, bool driven, bool imperial)
{
    if (!deep) return i18n::Format("The water here is too shallow for {}, and there is none deep enough nearby.", name);
    const auto where = FarAndWay((*deep)[0], (*deep)[1], imperial);
    return driven ? i18n::Format("The water here is too shallow for {}. Deep water is {}: hold U (D-pad down) to move there.", name, where)
                  : i18n::Format("The water here is too shallow for {}. Deep water is {}.", name, where);
}

// What a terminal says when it has built a vehicle, since a boat can be placed out of sight: its name, how far and
// which way from the player (dx east, dy north, game units: 70 a metre).
inline std::string BuiltNotice(std::string_view name, float dx, float dy, bool imperial)
{
    const float metres = std::hypot(dx, dy) / 70.0F;
    if (metres < 5.0F) return i18n::Format("{} built.", name);
    const auto way = CompassWay(dx, dy);
    return imperial ? i18n::Format("{} built {:.0f} ft {}.", name, metres * 3.28084F, i18n::Text(way))
                    : i18n::Format("{} built {:.0f} m {}.", name, metres, i18n::Text(way));
}

}
