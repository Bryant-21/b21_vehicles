#include "pch.h"

#include "Repair.h"
#include "Ammo.h"
#include "AmmoRules.h"
#include "UiText.h"
#include "Fuel.h"
#include "GameIDs.h"
#include "Gunfire.h"
#include "BayMenu.h"
#include "Garage.h"
#include "Loot.h"
#include "LootRules.h"
#include "Mods.h"
#include "NiBasis.h"
#include "Owned.h"
#include "GarageRules.h"
#include "PartRules.h"
#include "Pump.h"
#include "RepairRules.h"
#include "Settings.h"
#include "TrailerRules.h"
#include "FerryRules.h"
#include "VatsBridge.h"
#include "Vehicles.h"

#include "fusionframework/Api.h"
#include "fusionframework/CrosshairPick.h"
#include "fusionframework/FormLookup.h"
#include "fusionframework/contracts/B21CND.h"
#include "fusionframework/contracts/B21Stash.h"
#include "fusionframework/ModelPreview.h"
#include "fusionframework/Hooks.h"
#include "fusionframework/InputHandlers.h"
#include "fusionframework/Precombined.h"
#include "fusionui/Tasks.h"

#include <chrono>
#include <cstring>
#include <format>
#include <limits>
#include <optional>
#include <random>
#include <unordered_set>

namespace vehicles::repair {
namespace {
RE::TESBoundObject* CndKit(std::uint32_t id)
{
    return fusionframework::forms::LookupForm<RE::TESBoundObject>(id, "B21_CND.esp");
}

// B21_CND's [RepairKits] bSeparateKits (B21CND_Api::separateRepairKits): its repair kits then mend weapons only.
bool SeparateKits()
{
    static const B21CND_Api* api{};
    if (!api) api = fusionframework::api::Find<B21CND_Api>(kB21CNDApi);
    return FUSIONFRAMEWORK_API_HAS(api, separateRepairKits) && api->separateRepairKits();
}

// The kits that mend a vehicle, in the order they are spent: B21_CND's vehicle kits (000804, improved 000805) always,
// then its repair kits (000800, 000801) unless separate kits keep those for weapons.
std::vector<RE::TESBoundObject*> Kits(bool improved)
{
    static auto* const plain = CndKit(0x000800);
    static auto* const better = CndKit(0x000801);
    static auto* const vehicle = CndKit(0x000804);
    static auto* const vehicleBetter = CndKit(0x000805);
    std::vector<RE::TESBoundObject*> out;
    if (auto* own = improved ? vehicleBetter : vehicle) out.push_back(own);
    if (auto* kit = improved ? better : plain; kit && !SeparateKits()) out.push_back(kit);
    return out;
}

// What the vehicle trader sells: the vehicle kits with separate kits on, else the repair kits.
RE::TESBoundObject* SoldKit(bool improved)
{
    return SeparateKits() ? CndKit(improved ? 0x000805 : 0x000804) : CndKit(improved ? 0x000801 : 0x000800);
}

// c_Steel, c_Rubber, c_Oil, c_Gears, c_Screws, c_Circuitry, in Part order.
const std::array<RE::BGSComponent*, kParts>& Parts()
{
    static const auto parts = [] {
        constexpr std::array<std::uint32_t, kParts> ids{0x01FABD, 0x01FAB9, 0x01FAB4, 0x01FAB0, 0x03D294, 0x01FA9B};
        std::array<RE::BGSComponent*, kParts> out{};
        for (std::size_t i = 0; i < kParts; ++i) out[i] = fusionframework::forms::LookupForm<RE::BGSComponent>(ids[i], "Fallout4.esm");
        return out;
    }();
    return parts;
}

// Who a page counts and takes from, in order (TakeSplit): the settlement's workbench, those its supply lines reach, the
// player, then the shared stash; outside a settlement only the last two. Scrap given back goes to the first.
struct Stores {
    std::vector<RE::TESObjectREFR*> holders;
    Stores(RE::TESObjectREFR& holder) : holders{&holder} {}
};

// The settlement workbench of a workshop item, by its WorkshopItemKeyword (054BA6) link, which Workshop::GetWorkshop reads;
// of anything else (a parked vehicle, a wreck), by the build area it stands in.
RE::TESObjectREFR* Workbench(RE::TESObjectREFR& ref)
{
    static auto* const keyword = fusionframework::forms::LookupForm<RE::BGSKeyword>(0x054BA6, "Fallout4.esm");
    if (auto* linked = keyword ? ref.GetLinkedRef(keyword) : nullptr) return linked;
    auto* nearest = RE::Workshop::FindNearestValidWorkshop(ref);
    return nearest && RE::Workshop::IsLocationWithinBuildableArea(*nearest, ref.data.location) ? nearest : nullptr;
}

RE::TESObjectREFR* StorageOf(RE::TESObjectREFR& bench)
{
    static auto* const storage = fusionframework::forms::LookupForm<RE::BGSKeyword>(0x02682F, "Fallout4.esm");
    const auto isContainer = [](const RE::TESObjectREFR* ref) {
        const auto* base = ref ? ref->GetObjectReference() : nullptr;
        return base && base->GetFormType() == RE::ENUM_FORM_ID::kCONT;
    };
    if (isContainer(&bench)) return &bench;
    // A workbench that is no container (a mod's) links its storage by WorkshopLinkContainer, as Workshop::GetWorkshopContainer reads it.
    auto* linked = storage ? bench.GetLinkedRef(storage) : nullptr;
    return isContainer(linked) ? linked : nullptr;
}

// `add` for the storage of each settlement `bench`'s supply lines reach.
template <class Add>
void ForSupplyLines(RE::TESObjectREFR& bench, Add&& add)
{
    static auto* const settlement = fusionframework::forms::LookupForm<RE::BGSKeyword>(0x0234F1, "Fallout4.esm");  // LocTypeWorkshop
    auto* location = settlement ? bench.GetCurrentLocation() : nullptr;
    while (location && !location->HasKeyword(settlement)) location = location->parentLoc;
    if (!location) return;
    RE::BSScrapArray<RE::NiPointer<RE::TESObjectREFR>> reached;
    static REL::Relocation<void (*)(RE::BSScrapArray<RE::NiPointer<RE::TESObjectREFR>>&, RE::BGSLocation*, bool)> collect{ids::WorkshopAddOtherContainers};
    collect(reached, location, true);
    for (const auto& storage : reached)
        if (storage) add(*storage);
}

// B21_Stash's shared stash (a soft dependency, fusionframework/contracts/B21Stash.h): it feeds vanilla benches through
// its WorkbenchMenuBase::BuildSharedContainer detour, after what the player carries, which a terminal never calls.
const B21Stash_Api* StashApi()
{
    static const B21Stash_Api* api{};
    if (!api) api = fusionframework::api::Find<B21Stash_Api>(kB21StashApi);
    return api;
}

Stores StoresAt(RE::TESObjectREFR& ref, RE::PlayerCharacter& player)
{
    Stores stores{player};
    const auto* stash = StashApi();
    auto* home = FUSIONFRAMEWORK_API_HAS(stash, stashHome) ? stash->stashHome() : nullptr;
    std::vector<RE::TESObjectREFR*> benches;
    const auto add = [&](RE::TESObjectREFR& storage) {
        // A workbench that mirrors the stash shows the home's inventory: counted once, as the home.
        if (home && (&storage == home || (FUSIONFRAMEWORK_API_HAS(stash, isStashMember) && stash->isStashMember(&storage)))) return;
        if (!std::ranges::contains(benches, &storage)) benches.push_back(&storage);
    };
    if (auto* bench = Workbench(ref)) {
        if (auto* storage = StorageOf(*bench)) add(*storage);
        ForSupplyLines(*bench, add);
    }
    stores.holders.insert(stores.holders.begin(), benches.begin(), benches.end());
    if (home) stores.holders.push_back(home);
    return stores;
}

// How many of each inventory object `holder` holds outside quest stacks.
template <class Each>
void ForHeldBy(RE::TESObjectREFR& holder, Each&& each)
{
    if (!holder.inventoryList) return;
    RE::BSAutoReadLock read{holder.inventoryList->rwLock};
    for (auto& item : holder.inventoryList->data) {
        std::uint32_t count = 0, index = 0;
        for (auto* stack = item.stackData.get(); stack; stack = stack->nextStack.get(), ++index)
            if (!item.IsQuestObject(index)) count += stack->count;
        if (count && item.object) each(*item.object, count);
    }
}

// The same over every store: an object two of them hold comes once from each.
template <class Each>
void ForHeld(const Stores& stores, Each&& each)
{
    for (auto* holder : stores.holders) ForHeldBy(*holder, each);
}

std::uint32_t HeldBy(RE::TESObjectREFR& holder, const RE::TESBoundObject* object)
{
    std::uint32_t held = 0;
    ForHeldBy(holder, [&](RE::TESBoundObject& found, std::uint32_t count) {
        if (&found == object) held += count;
    });
    return held;
}

std::uint32_t Held(const Stores& stores, const RE::TESBoundObject* object)
{
    std::uint32_t held = 0;
    for (auto* holder : stores.holders) held += HeldBy(*holder, object);
    return held;
}

// How much of `part` one `item` scraps into.
std::uint32_t Yield(const RE::TESObjectMISC& item, const RE::BGSComponent* part)
{
    std::uint32_t out = 0;
    if (item.componentData)
        for (const auto& entry : *item.componentData)
            if (entry.first == part) out += entry.second.i;
    return out;
}

Bill ScrapHeld(const Stores& stores)
{
    Bill have{};
    ForHeld(stores, [&](RE::TESBoundObject& object, std::uint32_t count) {
        if (const auto* item = object.As<RE::TESObjectMISC>())
            for (std::size_t i = 0; i < kParts; ++i) have[i] += count * Yield(*item, Parts()[i]);
    });
    return have;
}

// Takes up to `count` of `object` from `holder`, stack by stack, quest stacks left: how many it took.
std::uint32_t TakeFrom(RE::TESObjectREFR& holder, RE::TESBoundObject* object, std::uint32_t count)
{
    std::uint32_t taken = 0;
    while (taken < count) {
        std::optional<std::pair<std::uint32_t, std::uint32_t>> found;  // stack index, its count
        if (holder.inventoryList) {
            RE::BSAutoReadLock read{holder.inventoryList->rwLock};
            for (auto& item : holder.inventoryList->data) {
                if (item.object != object) continue;
                std::uint32_t index = 0;
                for (auto* stack = item.stackData.get(); stack && !found; stack = stack->nextStack.get(), ++index)
                    if (stack->count && !item.IsQuestObject(index)) found = {index, stack->count};
                break;
            }
        }
        if (!found) break;
        const auto before = HeldBy(holder, object);
        const auto n = std::min(found->second, count - taken);
        RE::TESObjectREFR::RemoveItemData removal{object, static_cast<std::int32_t>(n)};
        removal.stackData.push_back(found->first);
        holder.RemoveItem(removal);
        const auto after = HeldBy(holder, object);
        if (after >= before) break;
        taken += before - after;
    }
    return taken;
}

// Takes up to `count` of `object` from the stores in their order (TakeSplit): how many it took.
std::uint32_t Take(const Stores& stores, RE::TESBoundObject* object, std::uint32_t count)
{
    std::vector<std::uint32_t> held;
    for (auto* holder : stores.holders) held.push_back(HeldBy(*holder, object));
    const auto split = TakeSplit(held, count);
    std::uint32_t taken = 0;
    for (std::size_t i = 0; i < split.size(); ++i)
        if (split[i]) taken += TakeFrom(*stores.holders[i], object, split[i]);
    return taken;
}

void GiveScrap(const Stores& stores, const RE::BGSComponent* part, std::uint32_t count)
{
    if (part && part->scrapItem && count)
        stores.holders.front()->AddObjectToContainer(part->scrapItem, {}, static_cast<std::int32_t>(count), nullptr, RE::ITEM_REMOVE_REASON::kNone);
}

// Takes `need` of `part` as a workbench does: its own scrap first, then the junk with the least else in it; what an
// item gives beyond the need, and its other components, come back as scrap.
std::uint32_t TakeUpTo(const Stores& stores, RE::BGSComponent* part, std::uint32_t wanted)
{
    auto need = wanted;
    while (need > 0) {
        RE::TESObjectMISC* best = nullptr;
        std::uint32_t bestYield = 0, bestOthers = 0;
        // Read again each time: the last item taken gave scrap back.
        ForHeld(stores, [&](RE::TESBoundObject& object, std::uint32_t) {
            auto* item = object.As<RE::TESObjectMISC>();
            const auto yield = item ? Yield(*item, part) : 0;
            if (!yield) return;
            std::uint32_t others = 0;
            for (const auto& entry : *item->componentData) others += entry.second.i;
            others -= yield;
            const bool scrap = item == part->scrapItem, bestScrap = best && best == part->scrapItem;
            if (!best || (scrap && !bestScrap) || (scrap == bestScrap && others < bestOthers)) {
                best = item;
                bestYield = yield;
                bestOthers = others;
            }
        });
        if (!best) break;
        const auto taken = Take(stores, best, (need + bestYield - 1) / bestYield);
        if (!taken) break;
        const auto got = taken * bestYield, used = std::min(got, need);
        need -= used;
        GiveScrap(stores, part, got - used);
        for (const auto& entry : *best->componentData)
            if (entry.first != part) GiveScrap(stores, entry.first->As<RE::BGSComponent>(), taken * entry.second.i);
    }
    return wanted - need;
}

bool TakePart(const Stores& stores, RE::BGSComponent* part, std::uint32_t need)
{
    return TakeUpTo(stores, part, need) == need;
}

bool TakeScrap(const Stores& stores, const Bill& bill)
{
    for (std::size_t p = 0; p < kParts; ++p)
        if (!TakePart(stores, Parts()[p], bill[p])) return false;
    return true;
}

std::vector<Way> Ways(RE::TESObjectREFR& vehicle, RE::PlayerCharacter& player, float condition, bool wreck)
{
    const auto* config = VehicleConfig(vehicle);
    if (!config || IsCreature(*config)) return {};
    if (GodMode()) return {Way{.method = Method::kScrap, .plan = FreePlan(condition, wreck), .free = true}};
    constexpr auto kAll = std::numeric_limits<std::uint32_t>::max();
    std::vector<Way> out;
    for (const bool improved : {false, true}) {
        const auto count = config->repairKits[improved];
        const auto kits = Kits(improved);
        if (!count || kits.empty()) continue;
        Way way{improved ? Method::kImprovedKit : Method::kKit};
        way.vehicleKits = SeparateKits();
        for (auto* kit : kits) way.kitsHeld += Held(player, kit);
        const float share = 1.0F / static_cast<float>(count);
        const float full = improved ? kOverRepaired : 1.0F;
        way.plan = KitPlan(condition, wreck, share, way.kitsHeld, full);
        way.full = KitPlan(condition, wreck, share, kAll, full);
        out.push_back(way);
    }
    const auto bill = config->repairBill.value_or(DefaultBill(config->health));
    Way scrap{Method::kScrap};
    scrap.scrapHeld = ScrapHeld(StoresAt(vehicle, player));
    scrap.plan = ScrapPlan(condition, wreck, bill, scrap.scrapHeld);
    Bill all;
    all.fill(kAll);
    scrap.full = ScrapPlan(condition, wreck, bill, all);
    out.push_back(scrap);
    return out;
}

// A whole vehicle the player holds an improved kit for.
bool CanOverRepair(RE::TESObjectREFR& vehicle, float condition)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player || GodMode() || condition >= kOverRepaired - kWhole || !VehicleConfig(vehicle)->repairKits[1]) return false;
    return std::ranges::any_of(Kits(true), [&](const auto* kit) { return Held(*player, kit) > 0; });
}

// Below the fire stage (DamageStages) the vehicle burns down whatever it was given.
bool PutsOutFire(const Plan& plan, bool wreck) { return wreck || plan.after * 100.0F > static_cast<float>(kFirePercent); }

// --- Restore --------------------------------------------------------------------------------------------------

float restoreScale = 1.0F;
bool precombinedOn = true;
bool hidePrecombined = false;
RestoreWrecks restoreWrecks = RestoreWrecks::kAll;
}

std::uint32_t TakeFuelOil(RE::TESObjectREFR& vehicle, std::uint32_t wanted, bool scrapJunk)
{
    auto* oil = Parts()[kOil];
    if (!oil || !oil->scrapItem) return 0;
    const std::array<RE::TESObjectREFR*, 2> holders{RE::PlayerCharacter::GetSingleton(), &vehicle};
    auto need = wanted;
    for (auto* holder : holders)
        if (holder && need) need -= TakeFrom(*holder, oil->scrapItem, need);
    // Exhaust both loose supplies before breaking anything. Return the other scrap to its owner.
    if (scrapJunk)
        for (auto* holder : holders)
            if (holder && need) need -= TakeUpTo(*holder, oil, need);
    return wanted - need;
}

// Drawn and colliding as part of its cell's precombined meshes (IsCombinedObjectRef): Disable() hides nothing.
bool Precombined(const RE::TESObjectREFR& ref)
{
    static REL::Relocation<bool (*)(const RE::TESObjectCELL*, const RE::TESObjectREFR*)> combined{ids::IsCombinedObjectRef};
    const auto* cell = ref.GetParentCell();
    return cell && combined(cell, &ref);
}

RE::TESFurniture* Wreck(RE::TESObjectREFR& wreck)
{
    auto* vehicle = HulkVehicle(wreck);
    if (!vehicle || !wreck.GetParentCell() || wreck.IsDisabled() || wreck.IsDeleted()) return nullptr;
    if (!precombinedOn && Precombined(wreck)) return nullptr;
    // Only with the setting on: an older FusionFramework.dll has no precombined service.
    if (hidePrecombined && fusionframework::precombined::Hidden(wreck.GetFormID())) return nullptr;
    return vehicle;
}

RE::TESFurniture* Restorable(RE::TESObjectREFR& wreck)
{
    auto* vehicle = Wreck(wreck);
    if (!vehicle || restoreWrecks == RestoreWrecks::kNone) return nullptr;
    // A bike is leaned on (a catalog `lean_node`: the motorcycles, dirt bike, bicycles) or pedalled (the tricycle).
    const auto* config = VehicleConfig(*vehicle);
    if (restoreWrecks == RestoreWrecks::kBikes && config->leanNode.empty() && (!config->rider.pedals || config->boat)) return nullptr;
    return vehicle;
}

namespace {

Bill RestoreCost(const RE::TESFurniture& vehicle)
{
    const auto* config = VehicleConfig(vehicle);
    return RestoreBill(config->repairBill.value_or(DefaultBill(config->health)), restoreScale);
}
}

Bill ScrapRefundOf(const RE::TESFurniture& vehicle) { return ScrapRefund(RestoreCost(vehicle)); }

void GiveToPlayer(const Bill& bill)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player) return;
    const Stores stores{*player};
    for (std::size_t p = 0; p < kParts; ++p) GiveScrap(stores, Parts()[p], bill[p]);
}

namespace {

// The workbench's icon for an item on a page line or stat: caps, a fusion core (power armor's), other ammo; else none.
std::string ItemIcon(const RE::TESBoundObject& item)
{
    constexpr std::uint32_t kCaps = 0x00000F, kFusionCore = 0x075FE4;  // Fallout4.esm
    if (item.GetFormID() == kCaps) return "currency.caps";
    if (item.GetFormID() == kFusionCore) return "fuel.core";
    return item.Is(RE::ENUM_FORM_ID::kAMMO) ? "stat.ammo" : "";
}

// A catalog's items (an item whose plugin is not loaded is left out) and their page lines.
struct Ingredients {
    std::vector<RE::TESBoundObject*> items;
    std::vector<menu::Need> needs;
};

Ingredients ItemsOf(const std::vector<std::pair<FormKey, std::uint32_t>>& items, const Stores& stores)
{
    Ingredients out;
    for (const auto& [key, count] : items) {
        auto* item = fusionframework::forms::LookupForm<RE::TESBoundObject>(key.local, key.plugin);
        if (!item) continue;
        const auto name = RE::TESFullName::GetFullName(*item);
        out.items.push_back(item);
        out.needs.push_back({name.empty() ? i18n::Text("Item") : std::string(name), count, Held(stores, item), ItemIcon(*item)});
    }
    return out;
}

Ingredients RestoreItems(const RE::TESFurniture& vehicle, const Stores& stores) { return ItemsOf(VehicleConfig(vehicle)->restoreItems, stores); }

// The material replacements of `swap`, as MaterialKey.
std::vector<std::string> Replacements(const RE::BGSMaterialSwap* swap)
{
    std::vector<std::string> out;
    if (swap)
        for (const auto& [original, entry] : swap->swapMap)
            if (const char* path = entry.swapMaterial.c_str(); path && *path) out.push_back(garage::MaterialKey(path));
    return out;
}

// The palette row `swap` paints with: its entries' colour remap (a swap gives one row), or none.
float Remap(const RE::BGSMaterialSwap* swap)
{
    if (swap)
        for (const auto& [original, entry] : swap->swapMap)
            if (entry.colorRemappingIndex != garage::kNoRemap) return entry.colorRemappingIndex;
    return garage::kNoRemap;
}

// The materials `wreck`'s 3D is drawn with, as MaterialKey (none for a precombined one, which has no 3D of its own).
std::vector<std::string> DrawnMaterials(RE::TESObjectREFR& wreck)
{
    std::vector<std::string> out;
    if (auto* root = wreck.Get3D())
        RE::BSVisit::TraverseScenegraphGeometries(root, [&](RE::BSGeometry* geometry) {
            const auto* property = netimmerse_cast<RE::BSShaderProperty*>(geometry->properties[1].get());
            if (const char* name = property ? property->name.c_str() : nullptr; name && *name) out.push_back(garage::MaterialKey(name));
            return RE::BSVisitControl::kContinue;
        });
    return out;
}

// The paint of `vehicle` that looks like `wreck` (garage::HulkPaint): the hulk's own swap against each paint's, or,
// when that swap is no paint's look, the materials its model is drawn with (some come as
// one model per colour with no swap; some swaps change only the dirt).
std::optional<std::size_t> HulkPaintOf(RE::TESObjectREFR& wreck, const RE::TESFurniture& vehicle)
{
    const auto& paints = VehicleConfig(vehicle)->paints;
    if (paints.size() < 2) return std::nullopt;
    auto* base = wreck.GetObjectReference();
    const auto* model = base ? base->As<RE::BGSModelMaterialSwap>() : nullptr;
    std::vector<std::vector<std::string>> looks;
    std::vector<float> remaps;
    for (const auto& paint : paints) {
        const auto* swap = paint.swap ? fusionframework::forms::LookupForm<RE::BGSMaterialSwap>(paint.swap->local, paint.swap->plugin) : nullptr;
        looks.push_back(Replacements(swap));
        remaps.push_back(Remap(swap));
    }
    auto hulk = Replacements(model ? model->swapForm : nullptr);
    if (!garage::SharesAny(looks, hulk)) hulk = DrawnMaterials(wreck);
    return garage::HulkPaint(paints, looks, hulk, remaps, model ? model->colorRemappingIndex : garage::kNoRemap);
}

menu::Page RestorePage(RE::TESObjectREFR& wreck)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* vehicle = Restorable(wreck);
    if (!player || !vehicle) return {};
    const char* name = vehicle->GetFullName();
    const auto stores = StoresAt(wreck, *player);
    return {.status = RestoreStatus(name && *name ? i18n::Text(name) : i18n::Text("vehicle")),
        .options = {DescribeRestore(RestoreCost(*vehicle), ScrapHeld(stores), RestoreItems(*vehicle, stores).needs, GodMode())}};
}

namespace {
// B21_DestructibleWorld's local damage shows a chipped static by a temporary movable static of a base made at run time
// (no plugin), placed exactly on it, and hides the static without disabling it: the pick names that stand-in.
constexpr float kStandInSlack = 1.0F;

bool MadeAtRunTime(const RE::TESObjectREFR& ref)
{
    const auto* base = ref.GetObjectReference();
    return base && base->GetFormID() >> 24 == 0xFF;
}

template <class F>
void ForEachOnSpot(RE::TESObjectREFR& ref, F&& visit)
{
    auto* tes = RE::TES::GetSingleton();
    if (!tes) return;
    tes->ForEachReferenceInRange(ref.data.location, kStandInSlack, [&](RE::TESObjectREFR* other) {
        if (other && other != &ref) visit(*other);
        return RE::BSContainer::ForEachResult::kContinue;
    });
}

RE::TESObjectREFR* UnderStandIn(RE::TESObjectREFR* ref)
{
    if (!ref || !MadeAtRunTime(*ref) || HulkVehicle(*ref)) return ref;
    RE::TESObjectREFR* wreck = ref;
    ForEachOnSpot(*ref, [&](RE::TESObjectREFR& other) {
        if (!MadeAtRunTime(other) && Wreck(other)) wreck = &other;
    });
    return wreck;
}
}

// Takes the scrap, places the vehicle where the wreck stands, facing its way, and disables the wreck. The vehicle is
// created persistent: it stays in memory and in the save wherever it is driven (only a forced Cell.Reset deletes a
// created reference). A vanilla temporary reference keeps its disabled flag in the save, and timed cell resets never
// enable it again.
bool RestoreWreck(RE::TESObjectREFR& wreck, std::size_t option)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* vehicle = Restorable(wreck);
    auto* data = RE::TESDataHandler::GetSingleton();
    auto* cell = wreck.GetParentCell();
    if (!player || !vehicle || !data || option != 0) return false;
    const bool free = GodMode();
    const auto cost = RestoreCost(*vehicle);
    const auto stores = StoresAt(wreck, *player);
    const auto ingredients = RestoreItems(*vehicle, stores);
    if (!free && !CanRestore(cost, ScrapHeld(stores), ingredients.needs)) return false;
    // A precombined wreck is hidden by FusionFramework's precombined service when the setting asks (its triangles are
    // instances in the cell's merged meshes, its collision part of the cell's one combined physics mesh). Otherwise, or
    // when its collision is not found, the vehicle is set down on clear ground beside it (FindRoom); a boat always is,
    // on the nearest water. The vehicle's model is rarely in the hulk's frame (make_model.py turns each vanilla model
    // nose to +Y): in place or beside, it stands as the hulk's frame turns and moves it.
    const auto pose = PoseOverHulk(ToVec(wreck.data.location), wreck.data.angle.z, HulkFrameOf(wreck), wreck.refScale ? wreck.refScale / 100.0F : 1.0F);
    RE::NEW_REFR_DATA create;
    create.location = ToNi(pose.origin);
    create.direction = {0.0F, 0.0F, pose.heading};
    const bool precombined = Precombined(wreck);
    const bool hid = precombined && hidePrecombined && !VehicleConfig(*vehicle)->boat && fusionframework::precombined::Hide(wreck, "B21_Vehicles.esp");
    const bool beside = precombined && !hid;
    if (beside) {
        GroundSearch stats;
        const auto room = FindRoomBeside(*cell, *vehicle, pose.origin, pose.heading, ToVec(player->data.location), stats);
        if (!room) {
            spdlog::info("vehicles: restore: no clear, level ground within {:.0f} of precombined wreck {:08X} for {}: {} spots tried, {} without "
                         "ground, {} not level (steepest {:.2f}, roughest {:.0f}), {} level but blocked",
                kResetReach, wreck.GetFormID(), VehicleConfig(*vehicle)->editorId, stats.tried, stats.noGround, stats.notLevel, stats.steepest,
                stats.roughest, stats.notClear);
            const auto why = i18n::Text("There is no room beside the wreck for the vehicle.");
            RE::SendHUDMessage::ShowHUDMessage(why.c_str(), nullptr, true, true);
            garage::Refuse(why);
            return false;
        }
        create.location = ToNi(room->origin);
    } else if (VehicleConfig(*vehicle)->boat) {
        // In place, a wreck on a beach would be a boat nobody can launch.
        if (const auto afloat = NearestWater(*cell, *vehicle, pose.origin, pose.heading)) create.location = ToNi(*afloat);
    }
    create.object = vehicle;
    if (cell->IsInterior()) create.interior = cell;
    else create.world = cell->worldSpace;
    create.forcePersist = true;
    const auto placed = data->CreateReferenceAtLocation(create).get();
    if (!placed) {
        if (hid) fusionframework::precombined::Show(wreck.GetFormID());
        const auto why = i18n::Text("The wreck could not be restored.");
        RE::SendHUDMessage::ShowHUDMessage(why.c_str(), nullptr, true, true);
        garage::Refuse(why);
        return false;
    }
    // Counted a moment ago on this thread: running out part way is a bug, logged; the vehicle stays.
    if (!free && !TakeScrap(stores, cost)) spdlog::error("vehicles: restore: the player ran out of scrap part way");
    for (std::size_t i = 0; i < ingredients.items.size() && !free; ++i)
        if (const auto need = ingredients.needs[i].need; Take(stores, ingredients.items[i], need) != need)
            spdlog::error("vehicles: restore: the player ran out of {} part way", ingredients.needs[i].label);
    // A restored wreck keeps its colour.
    if (const auto paint = HulkPaintOf(wreck, *vehicle)) garage::SetPaint(*placed, *paint);
    // A precombined one stays drawn unless hidden above; disabled, it is not offered again.
    wreck.Disable();
    ForEachOnSpot(wreck, [](RE::TESObjectREFR& other) {
        if (MadeAtRunTime(other)) other.Disable();
    });
    loot::Restored(wreck);
    static std::minstd_rand rng{std::random_device{}()};
    if (VehicleConfig(*vehicle)->trunk > 0 && std::uniform_real_distribution<float>{0.0F, 1.0F}(rng) < loot::kRestoredAntifreezeChance)
        if (auto* bottle = fusionframework::forms::LookupForm<RE::TESBoundObject>(0x060E73, "Fallout4.esm")) {
            if (!placed->inventoryList) placed->CreateInventoryList(nullptr);
            placed->AddObjectToContainer(bottle, {}, 1, nullptr, RE::ITEM_REMOVE_REASON::kNone);
        }
    owned::Drive(*placed);
    // The hulk's origin is not the vehicle's rest height (a hulk tipped on its side stands it in the air).
    Park(*placed, wreck);
    spdlog::info("vehicles: restored wreck {:08X} ({:08X}) into {:08X} ({}){}", wreck.GetFormID(), wreck.GetObjectReference()->GetFormID(),
        placed->GetFormID(), VehicleConfig(*vehicle)->editorId, beside ? " beside it (precombined)" : hid ? " in its place (precombined, hidden)" : "");
    RE::SendHUDMessage::ShowHUDMessage(i18n::Text("Vehicle restored").c_str(), nullptr, true, true);
    return true;
}

// --- Pre-war paint ----------------------------------------------------------------------------------------------

// Full paint cans (Paint Can, Blue Paint, Yellow Paint), counted together.
const std::vector<RE::TESBoundObject*>& PaintCans()
{
    static const auto cans = [] {
        std::vector<RE::TESBoundObject*> out;
        for (const std::uint32_t id : {0x059B3Bu, 0x01D95Au, 0x01D95Bu})
            if (auto* can = fusionframework::forms::LookupForm<RE::TESBoundObject>(id, "Fallout4.esm")) out.push_back(can);
        return out;
    }();
    return cans;
}

// c_Acid, scrapped from junk as the repair parts are.
RE::BGSComponent* Acid()
{
    static auto* const acid = fusionframework::forms::LookupForm<RE::BGSComponent>(0x01FA8C, "Fallout4.esm");
    return acid;
}

RE::TESBoundObject* Coolant()
{
    static auto* const coolant = fusionframework::forms::LookupForm<RE::TESBoundObject>(0x0C437F, "Fallout4.esm");
    return coolant;
}

// How much of `part` the stores hold, their junk scrapped.
std::uint32_t ComponentHeld(const Stores& stores, const RE::BGSComponent* part)
{
    std::uint32_t held = 0;
    ForHeld(stores, [&](RE::TESBoundObject& object, std::uint32_t count) {
        if (const auto* item = object.As<RE::TESObjectMISC>()) held += count * Yield(*item, part);
    });
    return held;
}

// c_Adhesive, for Customize's paint bill (GarageRules.h kPaintAdhesive).
RE::BGSComponent* Adhesive()
{
    static auto* const adhesive = fusionframework::forms::LookupForm<RE::BGSComponent>(0x01FAA5, "Fallout4.esm");
    return adhesive;
}

// The pre-war paint a post-war (painted or own) vehicle restores to; none for a wreck or one with no pre-war paint.
std::optional<std::size_t> PrewarIndex(RE::TESObjectREFR& vehicle)
{
    const auto* config = VehicleConfig(vehicle);
    if (!config || garage::HasCoats(*config) || Wrecked(vehicle)) return std::nullopt;
    return garage::PrewarPaint(config->paints, garage::PaintIndex(vehicle));
}

PrewarBill PrewarCostOf(const RE::TESObjectREFR& vehicle)
{
    const auto* config = VehicleConfig(vehicle);
    return PrewarCost(config->repairBill.value_or(DefaultBill(config->health)));
}

std::vector<menu::Need> PrewarNeeds(const PrewarBill& cost, const Stores& stores)
{
    std::uint32_t cans = 0;
    for (auto* can : PaintCans()) cans += Held(stores, can);
    const auto coolant = Held(stores, Coolant());
    // Coolant scraps to acid: the bottles the bill takes as coolant are not there to scrap.
    const auto* bottle = Coolant() ? Coolant()->As<RE::TESObjectMISC>() : nullptr;
    const auto acid = ComponentHeld(stores, Acid()), reserved = bottle ? std::min(coolant, cost.coolant) * Yield(*bottle, Acid()) : 0;
    return {{i18n::Text("Paint"), cost.paint, cans}, {i18n::Text("Acid"), cost.acid, acid - std::min(acid, reserved)}, {i18n::Text("Coolant"), cost.coolant, coolant}};
}

menu::Page PrewarPage(RE::TESObjectREFR& vehicle)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    const auto index = PrewarIndex(vehicle);
    if (!player || !index) return {};
    return {.status = PrewarStatus(i18n::Text(VehicleConfig(vehicle)->paints[*index].name)),
        .options = {DescribeRestore({}, {}, PrewarNeeds(PrewarCostOf(vehicle), StoresAt(vehicle, *player)), GodMode(), i18n::Text("Materials"))}};
}

// Takes the paint cans, acid and coolant and repaints the vehicle pre-war (kept as Customize keeps a paint).
bool RestorePrewar(RE::TESObjectREFR& vehicle, std::size_t option)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    const auto index = PrewarIndex(vehicle);
    if (!player || !index || option != 0) return false;
    const bool free = GodMode();
    const auto cost = PrewarCostOf(vehicle);
    const auto stores = StoresAt(vehicle, *player);
    if (!free && !CanRestore({}, {}, PrewarNeeds(cost, stores))) return false;
    if (!free) {
        // Counted a moment ago on this thread: running out part way is a bug, logged; the paint is still restored.
        std::uint32_t paint = cost.paint;
        for (auto* can : PaintCans()) paint -= Take(stores, can, paint);
        // Coolant first, or scrapping for acid could take the bottles.
        const bool coolant = Take(stores, Coolant(), cost.coolant) == cost.coolant, acid = TakePart(stores, Acid(), cost.acid);
        if (paint || !acid || !coolant)
            spdlog::error("vehicles: pre-war restore: the player ran out part way");
    }
    garage::SetPaint(vehicle, *index);
    spdlog::info("vehicles: {:08X} restored to pre-war {}", vehicle.GetFormID(), VehicleConfig(vehicle)->paints[*index].name);
    RE::SendHUDMessage::ShowHUDMessage(i18n::Text("Vehicle restored").c_str(), nullptr, true, true);
    return true;
}

// --- Building a vehicle at a terminal (the airship's shipyard, a workshop bay) ----------------------------------

// Its name on the terminal, with the perk it asks for and the player lacks (BuildPerkNeed).
std::string BuildName(const RE::TESFurniture& vehicle)
{
    const auto* config = VehicleConfig(vehicle);
    const char* own = vehicle.GetFullName();
    auto name = i18n::Text(config->dockBuildName.empty() && own ? own : config->dockBuildName);
    if (const auto perk = BuildPerkNeed(vehicle); perk && perk->missing) name += i18n::Format(" (needs {})", perk->label);
    return name;
}

bool RefusedForPerk(const RE::TESFurniture& vehicle)
{
    const auto perk = BuildPerkNeed(vehicle);
    const bool missing = perk && perk->missing;
    if (missing) RE::SendHUDMessage::ShowHUDMessage(i18n::Format("Building this needs {}.", perk->label).c_str(), nullptr, true, true);
    return missing;
}

// The stats box's ammo rows after VehicleStats, as the workbench's item card lists a gun's: each ammo the vehicle's
// guns load (once), the ammo icon and its name, and how many the player (and the stores) hold.
std::vector<Stat> WithAmmo(std::vector<Stat> stats, const Config& config, const Stores& stores)
{
    std::vector<const RE::TESBoundObject*> seen;
    for (const auto& weapon : config.weapons) {
        const auto& key = ammo::AmmoKey(ammo::Shells(), weapon);
        if (!key) continue;
        const auto* ammo = fusionframework::forms::LookupForm<RE::TESBoundObject>(key->local, key->plugin);
        if (!ammo || std::ranges::find(seen, ammo) != seen.end()) continue;
        seen.push_back(ammo);
        const auto held = Held(stores, ammo);
        const auto name = RE::TESFullName::GetFullName(*ammo);
        stats.push_back({.label = name.empty() ? i18n::Text("Ammo") : std::string(name), .value = std::to_string(held), .amount = static_cast<float>(held),
                         .labelIcon = "stat.ammo"});
    }
    mods::Trim(stats);
    return stats;
}

// The terminal whose menu is open, and what its rows stand for: the vehicles it builds, those parked near, those it
// stores or could, those it recalls and those it boards (main thread).
RE::ObjectRefHandle openBay;
std::vector<RE::TESFurniture*> openBuilds;
std::vector<RE::ObjectRefHandle> openParked, openStorage, openRecalls, openBoard;
menu::Page openRecallsPage;
// What kind of terminal it is: a workshop bay's, a mooring tower's, the shipyard's (or a carrier), a garage's, or none: the
// vehicle's own menu opened Modify on it ([Vehicles] bModifyAnywhere), and `openBay` is the vehicle.
enum class Terminal : std::uint8_t { kGarage, kBay, kTower, kShipyard, kVehicle };
Terminal openKind = Terminal::kGarage;

// The vehicles the open menu modifies: those parked at its terminal, or the vehicle itself while nothing refuses it.
std::vector<RE::TESObjectREFR*> ModifiableNow(RE::TESObjectREFR& terminal)
{
    if (openKind != Terminal::kVehicle) return Modifiable(terminal);
    return ModifyHereRefusal(terminal).empty() ? std::vector{&terminal} : std::vector<RE::TESObjectREFR*>{};
}

// --- The airship's shipyard terminal ----------------------------------------------------------------------------

bool RowboatWinch(const RE::TESObjectREFR& terminal)
{
    const auto* config = VehicleConfig(terminal);
    return config && dock::HasDavits(*config);
}

menu::Page BuildPage(RE::TESObjectREFR& terminal)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player) return {};
    const auto bays = DockBays(ShipyardShip(terminal));
    const auto stores = StoresAt(terminal, *player);
    const auto scrap = ScrapHeld(stores);
    menu::Page out{.status = BaysStatus(bays.free, bays.all)};
    for (const auto* vehicle : openBuilds) {
        const auto* config = VehicleConfig(*vehicle);
        out.options.push_back(DescribeBuild(BuildName(*vehicle), RestoreCost(*vehicle), scrap, ItemsOf(config->dockBuild, stores).needs, GodMode(),
            bays.free > 0));
        out.options.back().stats = WithAmmo(VehicleStats(*config), *config, stores);
    }
    return out;
}

bool BuildVertibird(RE::TESObjectREFR& terminal, std::size_t option)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    const auto builds = DockBuilds(ShipyardShip(terminal));
    if (!player || option >= builds.size()) return false;
    auto& vehicle = *builds[option];
    const bool free = GodMode();
    const auto cost = RestoreCost(vehicle);
    const auto stores = StoresAt(terminal, *player);
    const auto ingredients = ItemsOf(VehicleConfig(vehicle)->dockBuild, stores);
    if (!free && !CanRestore(cost, ScrapHeld(stores), ingredients.needs)) return false;
    if (!free && RefusedForPerk(vehicle)) return false;
    const auto* built = BuildDocked(ShipyardShip(terminal), vehicle);
    if (!built) {
        RE::SendHUDMessage::ShowHUDMessage(i18n::Text("No free docking bay").c_str(), nullptr, true, true);
        return false;
    }
    // Counted a moment ago on this thread: running out part way is a bug, logged; the vehicle stays.
    if (!free && !TakeScrap(stores, cost)) spdlog::error("vehicles: shipyard: the player ran out of scrap part way");
    for (std::size_t i = 0; i < ingredients.items.size() && !free; ++i)
        if (const auto need = ingredients.needs[i].need; Take(stores, ingredients.items[i], need) != need)
            spdlog::error("vehicles: shipyard: the player ran out of {} part way", ingredients.needs[i].label);
    fuel::FillNew(*built);
    return true;
}

menu::Page RecallPage(RE::TESObjectREFR& terminal)
{
    auto* ship = ShipyardShip(terminal);
    const auto bays = DockBays(ship);
    menu::Page out{.status = BaysStatus(bays.free, bays.all)};
    openRecalls.clear();
    for (auto* aircraft : AircraftAway(ship)) {
        openRecalls.push_back(aircraft->GetHandle());
        out.options.push_back(dock::DescribeRecall(garage::DisplayName(*aircraft), WhereFrom(ship, *aircraft), DockRefusal(ship, *aircraft)));
    }
    if (const auto lost = owned::OutOfReach()) out.options.push_back(dock::DescribeOutOfReach(lost));
    if (out.options.empty()) {
        if (RowboatWinch(terminal)) out.options.push_back({.label = i18n::Text("No rowboat to recall"), .enabled = false});
        else out.options.push_back({.label = i18n::Text("No aircraft to recall"), .cost = i18n::Text("Your aircraft away from the docks are listed here."), .enabled = false});
    }
    return out;
}

bool RecallAircraft(RE::TESObjectREFR& terminal, std::size_t option)
{
    auto* ship = ShipyardShip(terminal);
    const auto away = AircraftAway(ship);
    if (option >= away.size()) return false;
    auto& aircraft = *away[option];
    if (!HangInDock(ship, aircraft)) return false;
    RE::SendHUDMessage::ShowHUDMessage(i18n::Format("{} is docked at {}.", garage::DisplayName(aircraft), garage::DisplayName(*ship)).c_str(), nullptr, true, true);
    return true;
}

menu::Page BoardPage(RE::TESObjectREFR& terminal)
{
    menu::Page out;
    openBoard.clear();
    // The build/recall refresh runs before the aircraft's model finishes loading.
    for (auto* aircraft : AircraftDocked(ShipyardShip(terminal), true)) {
        openBoard.push_back(aircraft->GetHandle());
        out.options.push_back({.label = garage::DisplayName(*aircraft), .cost = i18n::Text("Board")});
    }
    if (out.options.empty()) {
        if (RowboatWinch(terminal)) out.options.push_back({.label = i18n::Text("Winch empty"), .cost = i18n::Text("Build or recall a rowboat."), .enabled = false});
        else out.options.push_back({.label = i18n::Text("No aircraft docked"), .cost = i18n::Text("Build or recall one to fly from the docks."), .enabled = false});
    }
    return out;
}

// --- A workshop bay's terminal (helipad, carport, pier) ---------------------------------------------------------

menu::Page BayPage(RE::TESObjectREFR& bay)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player) return {};
    const auto stores = StoresAt(bay, *player);
    const auto scrap = ScrapHeld(stores);
    menu::Page out;
    for (const auto* vehicle : BayBuilds(bay)) {
        const auto* config = VehicleConfig(*vehicle);
        const auto perk = BuildPerkNeed(*vehicle);
        const bool room = BayFree(bay, *vehicle);
        out.options.push_back(DescribeBuild(BuildName(*vehicle), RestoreCost(*vehicle), scrap, ItemsOf(config->dockBuild, stores).needs, GodMode(),
            room, perk ? perk->label : std::string{}, perk && perk->missing));
        out.options.back().stats = WithAmmo(VehicleStats(*config), *config, stores);
        if (!room) out.options.back().cost = BayFullNotice(bay, *vehicle);
    }
    return out;
}

// What is fitted to `vehicle`, a line each.
std::string FittedNames(const RE::TESObjectREFR& vehicle)
{
    std::string out;
    for (const auto* mod : mods::Fitted(mods::All(), mods::Of(vehicle), *VehicleConfig(*vehicle.GetObjectReference()))) out += (out.empty() ? "" : "\n") + i18n::Text(mod->name);
    return out;
}

// Why a terminal cannot bring `vehicle`, a refusal or no clear ground.
std::string WhyNot(const RE::TESObjectREFR& vehicle, dock::Refusal why)
{
    if (why == dock::Refusal::kWrongPlace) return PlacesFor(vehicle);
    if (why == dock::Refusal::kNone || why == dock::Refusal::kNoBay) return NoRoomNearby(*vehicle.GetObjectReference()->As<RE::TESFurniture>());
    return dock::RefusalText(why);
}

menu::Page RecallsPage(RE::TESObjectREFR& bay)
{
    menu::Page out;
    openRecalls.clear();
    std::vector<std::pair<RE::TESObjectREFR*, dock::Refusal>> all;
    for (auto* vehicle : Recallable()) all.emplace_back(vehicle, RecallRefusal(bay, *vehicle));
    std::ranges::stable_partition(all, [](const auto& row) { return row.second == dock::Refusal::kNone; });
    for (const auto& [vehicle, why] : all) {
        openRecalls.push_back(vehicle->GetHandle());
        out.options.push_back(dock::DescribeRecall(garage::DisplayName(*vehicle), Stored(*vehicle) ? StoredWhere(*vehicle) : WhereFrom(&bay, *vehicle), why));
        auto& row = out.options.back();
        if (why != dock::Refusal::kNone) row.cost = WhyNot(*vehicle, why);
        if (const auto fitted = FittedNames(*vehicle); !fitted.empty()) row.note += (row.note.empty() ? "" : "\n") + fitted;
        row.stats = mods::ModStats(*VehicleConfig(*vehicle));
    }
    if (const auto lost = owned::OutOfReach()) out.options.push_back(dock::DescribeOutOfReach(lost));
    return out;
}

// Brings the recall page's `option` to the terminal; what to say on its row, as the open menu hides the notice.
std::string RecallChosen(RE::TESObjectREFR& bay, RE::TESObjectREFR* vehicle)
{
    if (!vehicle) return {};
    const auto name = garage::DisplayName(*vehicle);
    if (RecallToBay(bay, *vehicle)) return i18n::Format("{} is here.", name);
    const auto why = RecallRefusal(bay, *vehicle);
    // Only now is it known that there is no clear ground for it.
    const auto text = WhyNot(*vehicle, why);
    spdlog::info("vehicles: the terminal of {:08X} did not recall {:08X}: {}", bay.GetFormID(), vehicle->GetFormID(), text);
    return text;
}

// Builds the terminal's `option`; none, or why not. A refusal is logged and noticed, and the caller shows it on the
// row, as the open menu hides the notice.
std::optional<std::string> BuildAtBayChosen(RE::TESObjectREFR& bay, std::size_t option)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    const auto builds = BayBuilds(bay);
    const auto refuse = [&](std::string why) {
        spdlog::info("vehicles: the build terminal of {:08X} refused option {}: {}", bay.GetFormID(), option, why);
        RE::SendHUDMessage::ShowHUDMessage(why.c_str(), nullptr, true, true);
        return std::optional(std::move(why));
    };
    if (!player || option >= builds.size()) return refuse(i18n::Text("The terminal could not build that."));
    auto& vehicle = *builds[option];
    const auto stores = StoresAt(bay, *player);
    const bool free = GodMode();
    const auto cost = RestoreCost(vehicle);
    const auto ingredients = ItemsOf(VehicleConfig(vehicle)->dockBuild, stores);
    if (!free && !CanRestore(cost, ScrapHeld(stores), ingredients.needs)) return refuse(i18n::Text("Not enough materials to build it."));
    if (const auto perk = BuildPerkNeed(vehicle); !free && perk && perk->missing) return refuse(i18n::Format("Building this needs {}.", perk->label));
    const auto* built = BuildAtBay(bay, vehicle);
    if (!built) return refuse(BayFullNotice(bay, vehicle));
    // Counted a moment ago on this thread: running out part way is a bug, logged; the vehicle stays.
    if (!free && !TakeScrap(stores, cost)) spdlog::error("vehicles: bay terminal: the player ran out of scrap part way");
    for (std::size_t i = 0; i < ingredients.items.size() && !free; ++i)
        if (const auto need = ingredients.needs[i].need; Take(stores, ingredients.items[i], need) != need)
            spdlog::error("vehicles: bay terminal: the player ran out of {} part way", ingredients.needs[i].label);
    fuel::FillNew(*built);
    const auto from = player->data.location, to = built->data.location;
    RE::SendHUDMessage::ShowHUDMessage(BuiltNotice(BuildName(vehicle), to.x - from.x, to.y - from.y, settings::ImperialUnits()).c_str(), nullptr, true, true);
    const auto* config = VehicleConfig(vehicle);
    const auto sound = BuiltSoundOf(config && config->boat, (to - from).Length());
    gunfire::PlaySoundAt(fusionframework::forms::LookupForm<RE::BGSSoundDescriptorForm>(sound.sndr, "Fallout4.esm"), sound.atVehicle ? to : from);
    return std::nullopt;
}

// --- A garage's Modify tab ------------------------------------------------------------------------------------

// A slot of a vehicle on the Modify tab: its paint, its trailer's, or one of the mods'.
struct GarageSlot {
    enum class Kind : std::uint8_t { kPaint, kTrailerPaint, kMod } kind;
    const mods::Slot* slot = nullptr;
};

std::vector<GarageSlot> SlotsFor(const RE::TESObjectREFR& vehicle)
{
    const auto& own = *VehicleConfig(*vehicle.GetObjectReference());
    const auto* config = VehicleConfig(vehicle);
    std::vector<GarageSlot> out;
    if (config->paints.size() > 1) out.push_back({GarageSlot::Kind::kPaint});
    for (const auto* slot : mods::SlotsOf(mods::All(), own)) out.push_back({GarageSlot::Kind::kMod, slot});
    if (config->trailer && config->trailer->vehicle.paints.size() > 1) out.push_back({GarageSlot::Kind::kTrailerPaint});
    return out;
}

// What `slot` holds of `ids`: none is its stock.
const mods::Mod* FittedIn(const std::vector<std::string>& ids, const mods::Slot& slot, const Config& own)
{
    const auto all = mods::Fitted(mods::All(), ids, own);
    const auto found = std::ranges::find(all, slot.id, &mods::Mod::slot);
    return found == all.end() ? nullptr : *found;
}

// Option `index` of a mod slot: none is the first row, its stock.
const mods::Mod* ModAt(const mods::Slot& slot, const Config& own, std::size_t index)
{
    const auto choices = mods::Choices(mods::All(), slot.id, own);
    return index && index <= choices.size() ? choices[index - 1] : nullptr;
}

std::vector<menu::Need> PaintNeeds(const Stores& stores, bool coat)
{
    if (coat || !settings::PaintCost() || GodMode()) return {};
    return {{i18n::Text("Adhesive"), garage::kPaintAdhesive, ComponentHeld(stores, Adhesive())}, {i18n::Text("Oil"), garage::kPaintOil, ComponentHeld(stores, Parts()[kOil])}};
}

bool Short(const std::vector<menu::Need>& needs)
{
    return std::ranges::any_of(needs, [](const menu::Need& n) { return n.have < n.need; });
}

menu::Page PaintPage(const std::vector<Paint>& paints, std::size_t worn, const Stores& stores, bool coat = false)
{
    menu::Page out;
    for (std::size_t i = 0; i < paints.size(); ++i) {
        menu::Option row{.label = i18n::Text(paints[i].name), .cost = i18n::Text(i == worn ? "Fitted" : coat ? "Select" : "Paint it")};
        row.catalogIndex = static_cast<int>(i);
        if (i == worn) row.detail = i18n::Text("Fitted");
        else row.needs = PaintNeeds(stores, coat);
        row.enabled = !Short(row.needs);
        if (!row.enabled) row.cost = i18n::Text("Not enough materials to repaint.");
        out.options.push_back(std::move(row));
    }
    // Paints in a slot all cost the same. Keep the underlying index for preview and fitting.
    if (!coat) std::ranges::stable_sort(out.options, {}, &menu::Option::label);
    return out;
}

// A mod's loose parts, as many as `own` takes; nothing for a mod without one.
Ingredients LooseParts(const mods::Mod& mod, const Config& own, const Stores& stores)
{
    return mod.item ? ItemsOf({{*mod.item, mods::PartsFor(mod, own)}}, stores) : Ingredients{};
}

// What fitting `mod` takes: its loose parts if the stores hold them, which need no perk, as the game's own loose mods;
// else its materials.
struct Fitting {
    Bill scrap{};
    Ingredients items;
    std::optional<PerkNeed> perk;
};

Fitting FittingOf(const mods::Mod& mod, const Config& own, const Stores& stores)
{
    if (auto loose = LooseParts(mod, own, stores); !loose.items.empty() && !Short(loose.needs)) return {.items = std::move(loose)};
    return {mods::CostOf(mod, own), ItemsOf(mod.items, stores), PerksNeed(mod.perks)};
}

// "Heavy Vehicle Armor (3)".
std::string PartsText(const Ingredients& loose)
{
    const auto& need = loose.needs.front();
    return need.need > 1 ? std::format("{} ({})", need.label, need.need) : need.label;
}

menu::Page ModPage(const RE::TESObjectREFR& vehicle, const mods::Slot& slot, const Stores& stores)
{
    const auto& own = *VehicleConfig(*vehicle.GetObjectReference());
    const auto ids = mods::Of(vehicle);
    const auto* fitted = FittedIn(ids, slot, own);
    const auto installed = mods::Fitted(mods::All(), ids, own);
    const auto now = mods::ModStats(*VehicleConfig(vehicle));
    const auto scrap = ScrapHeld(stores);
    menu::Page out;
    for (std::size_t i = 0; i <= mods::Choices(mods::All(), slot.id, own).size(); ++i) {
        const auto* mod = ModAt(slot, own, i);
        menu::Option row{.label = i18n::Text(mod ? mod->name : slot.stock), .cost = i18n::Text("Fit")};
        if (const auto* blocker = mod ? mods::BlockedBy(*mod, installed) : nullptr) {
            row.cost = i18n::Format("Remove {} first.", i18n::Text(blocker->name));
            row.enabled = false;
            out.options.push_back(std::move(row));
            continue;
        }
        std::string note = mod ? i18n::Text(mod->note) : std::string{};
        const auto add = [&note](const std::string& line) { note += (note.empty() ? "" : " ") + line; };
        if (mod && mod != fitted) {
            const auto fitting = FittingOf(*mod, own, stores);
            const auto& perk = fitting.perk;
            row = DescribeBuild(row.label, fitting.scrap, scrap, fitting.items.needs, GodMode(), true, perk ? perk->label : std::string{}, perk && perk->missing);
            if (row.enabled) row.cost = i18n::Text(GodMode() ? "Fit (free)" : "Fit");
        }
        if (mod == fitted) row.detail = row.cost = i18n::Text("Fitted");
        else if (fitted && !GodMode()) {
            const auto loose = LooseParts(*fitted, own, stores);
            if (const auto back = loose.items.empty() ? BillText(mods::CostOf(*fitted, own)) : PartsText(loose); !back.empty()) add(i18n::Format("Gives back {}.", back));
        }
        if (mod && mod->trunk > 0) add(i18n::Format("Raises the storage limit by {:.0f}.", mod->trunk));
        row.note = std::move(note);
        row.stats = Compared(mods::ModStats(mods::With(mods::With(mods::All(), ids, slot.id, mod ? mod->id : ""), own)), now);
        out.options.push_back(std::move(row));
    }
    return out;
}

baymenu::Vehicle ModifyPage(RE::TESObjectREFR& vehicle, const Stores& stores)
{
    const auto* config = VehicleConfig(vehicle);
    baymenu::Vehicle out{.name = garage::DisplayName(vehicle), .stats = mods::ModStats(*config)};
    for (const auto& slot : SlotsFor(vehicle)) {
        baymenu::Slot row;
        switch (slot.kind) {
        case GarageSlot::Kind::kPaint: {
            const bool coat = garage::HasCoats(*config);
            row = {i18n::Text(coat ? "Coat" : "Paint"), {}, PaintPage(config->paints, garage::PaintIndex(vehicle), stores, coat)};
            break;
        }
        case GarageSlot::Kind::kTrailerPaint: row = {i18n::Text("Trailer Paint"), {}, PaintPage(config->trailer->vehicle.paints, garage::TrailerPaintIndex(vehicle), stores)}; break;
        case GarageSlot::Kind::kMod: row = {i18n::Text(slot.slot->name), {}, ModPage(vehicle, *slot.slot, stores)}; break;
        }
        const auto fitted = std::ranges::find_if(row.page.options, [](const menu::Option& option) { return !option.detail.empty(); });
        if (fitted != row.page.options.end()) row.fitted = fitted->label;
        out.slots.push_back(std::move(row));
    }
    return out;
}

menu::Page ParkedPage(RE::TESObjectREFR& terminal)
{
    menu::Page out;
    openParked.clear();
    for (auto* vehicle : ModifiableNow(terminal)) {
        openParked.push_back(vehicle->GetHandle());
        auto fitted = FittedNames(*vehicle);
        out.options.push_back({.label = garage::DisplayName(*vehicle), .cost = i18n::Text(fitted.empty() ? "No mods fitted" : "Fitted"), .note = std::move(fitted), .stats = mods::ModStats(*VehicleConfig(*vehicle))});
    }
    if (out.options.empty()) out.options.push_back({.label = i18n::Text("No vehicle parked here"), .cost = i18n::Text("Park one of your vehicles here to modify it."), .enabled = false});
    return out;
}

menu::Page StoragePage(RE::TESObjectREFR& terminal)
{
    menu::Page out;
    openStorage.clear();
    for (auto* vehicle : Storable(terminal)) {
        openStorage.push_back(vehicle->GetHandle());
        menu::Option row{.label = garage::DisplayName(*vehicle), .cost = i18n::Text("Parked here"), .stats = mods::ModStats(*VehicleConfig(*vehicle))};
        if (Stored(*vehicle)) row.cost = row.detail = i18n::Text("Stored");
        else if (const auto why = StoreRefusal(*vehicle); why != dock::Refusal::kNone) row.cost = dock::RefusalText(why), row.enabled = false;
        if (Stored(*vehicle) && RecallRefusal(terminal, *vehicle) == dock::Refusal::kWrongPlace) row.cost = PlacesFor(*vehicle), row.enabled = false;
        const auto fitted = FittedNames(*vehicle);
        row.note = fitted + (fitted.empty() ? "" : "\n") + i18n::Text("A stored vehicle keeps its trunk, mods and paint. Any garage it fits can bring it back.");
        out.options.push_back(std::move(row));
    }
    if (out.options.empty()) out.options.push_back({.label = i18n::Text("No vehicle near"), .cost = i18n::Text("Park one of your vehicles near this terminal to store it."), .enabled = false});
    return out;
}

// Option `index` of `slot` on `vehicle`, paid from the terminal's stores; none, or why not. What it takes the place of
// gives its loose parts back, or its materials where it has none.
std::optional<std::string> FitChosen(RE::TESObjectREFR& terminal, RE::TESObjectREFR& vehicle, const GarageSlot& slot, std::size_t index)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    const auto parked = ModifiableNow(terminal);
    if (!player || !std::ranges::contains(parked, &vehicle)) return i18n::Text("The vehicle is no longer here.");
    const auto stores = StoresAt(terminal, *player);
    if (slot.kind != GarageSlot::Kind::kMod) {
        const bool trailer = slot.kind == GarageSlot::Kind::kTrailerPaint;
        if (index == (trailer ? garage::TrailerPaintIndex(vehicle) : garage::PaintIndex(vehicle))) return std::nullopt;
        const auto needs = PaintNeeds(stores, !trailer && garage::HasCoats(*VehicleConfig(vehicle)));
        if (Short(needs)) return i18n::Text("Not enough materials to repaint.");
        // Counted a moment ago on this thread: running out part way is a bug, logged; the paint stays.
        if (!needs.empty() && (!TakePart(stores, Adhesive(), garage::kPaintAdhesive) || !TakePart(stores, Parts()[kOil], garage::kPaintOil)))
            spdlog::error("vehicles: repaint: the stores ran out part way");
        trailer ? garage::SetTrailerPaint(vehicle, index) : garage::SetPaint(vehicle, index);
        return std::nullopt;
    }
    const auto& own = *VehicleConfig(*vehicle.GetObjectReference());
    const auto ids = mods::Of(vehicle);
    const auto* fitted = FittedIn(ids, *slot.slot, own);
    const auto* mod = ModAt(*slot.slot, own, index);
    if (mod == fitted) return std::nullopt;
    if (IsCreature(own) && fitted && fitted->trunk > 0 && !mod && vehicle.inventoryList) {
        RE::BSAutoReadLock read{vehicle.inventoryList->rwLock};
        for (const auto& item : vehicle.inventoryList->data)
            for (auto* stack = item.stackData.get(); stack; stack = stack->nextStack.get())
                if (stack->count) return i18n::Text("Empty the saddlebags first.");
    }
    const auto hitch = [](const mods::Mod* m) { return m && m->set.is_object() && m->set.contains("trailer"); };
    if ((hitch(mod) || hitch(fitted)) && TrailerBusy(vehicle)) return i18n::Text("Unload the trailer first.");
    if (const auto* blocker = mod ? mods::BlockedBy(*mod, mods::Fitted(mods::All(), ids, own)) : nullptr)
        return i18n::Format("Remove {} first.", i18n::Text(blocker->name));
    if (!GodMode()) {
        if (mod) {
            const auto [cost, items, perk] = FittingOf(*mod, own, stores);
            if (!CanRestore(cost, ScrapHeld(stores), items.needs)) return i18n::Text("Not enough materials to fit it.");
            if (perk && perk->missing) return i18n::Format("Fitting this needs {}.", perk->label);
            // Counted a moment ago on this thread: running out part way is a bug, logged; the mod stays.
            if (!TakeScrap(stores, cost)) spdlog::error("vehicles: {}: the stores ran out of scrap part way", mod->id);
            for (std::size_t i = 0; i < items.items.size(); ++i)
                if (const auto need = items.needs[i].need; Take(stores, items.items[i], need) != need)
                    spdlog::error("vehicles: {}: the stores ran out of {} part way", mod->id, items.needs[i].label);
        }
        if (fitted) {
            auto items = LooseParts(*fitted, own, stores);
            if (items.items.empty()) {
                const auto back = mods::CostOf(*fitted, own);
                for (std::size_t p = 0; p < kParts; ++p) GiveScrap(stores, Parts()[p], back[p]);
                items = ItemsOf(fitted->items, stores);
            }
            for (std::size_t i = 0; i < items.items.size(); ++i)
                stores.holders.front()->AddObjectToContainer(items.items[i], {}, static_cast<std::int32_t>(items.needs[i].need), nullptr, RE::ITEM_REMOVE_REASON::kNone);
        }
    }
    mods::Set(vehicle, mods::With(mods::All(), ids, slot.slot->id, mod ? mod->id : ""));
    // A new trailer comes in the first of its paints, which need not be its model's own.
    if (hitch(mod)) garage::SetTrailerPaint(vehicle, 0);
    spdlog::info("vehicles: {:08X}: {} fitted in {}", vehicle.GetFormID(), mod ? mod->id : "its stock", slot.slot->id);
    gunfire::PlaySoundAt(fusionframework::forms::LookupForm<RE::BGSSoundDescriptorForm>(BuiltSoundOf(false, 0.0F).sndr, "Fallout4.esm"), player->data.location);
    return std::nullopt;
}

// A row of the menu as the preview shows it: the model, the mods on it (`own`'s; none for a trailer) and its paint.
struct Look {
    RE::TESBoundObject* model = nullptr;
    const Config* own = nullptr;
    std::vector<std::string> mods;
    const Paint* paint = nullptr;
    std::string ramp;
    bool operator==(const Look&) const = default;
};

Look TrailerLook(const Config& config, std::size_t paint)
{
    const auto& t = *config.trailer;
    return {fusionframework::forms::LookupForm<RE::TESBoundObject>(t.form.local, t.form.plugin), nullptr, {}, paint < t.vehicle.paints.size() ? &t.vehicle.paints[paint] : nullptr,
        HasTrailerRamp(config) ? t.carry->ramp->pivot.node : ""};
}

// A vehicle with the menu's option on it. An option that changes what it tows shows the trailer.
Look LookOf(const RE::TESObjectREFR& vehicle, int slotRow, int option)
{
    auto* base = vehicle.GetObjectReference();
    const auto& own = *VehicleConfig(*base);
    const auto* config = VehicleConfig(vehicle);
    auto ids = mods::Of(vehicle);
    auto paint = garage::PaintIndex(vehicle);
    const auto slots = SlotsFor(vehicle);
    if (slotRow >= 0 && static_cast<std::size_t>(slotRow) < slots.size()) {
        const auto& slot = slots[static_cast<std::size_t>(slotRow)];
        const auto index = static_cast<std::size_t>(std::max(0, option));
        if (slot.kind == GarageSlot::Kind::kTrailerPaint) return TrailerLook(*config, option < 0 ? garage::TrailerPaintIndex(vehicle) : index);
        if (slot.kind == GarageSlot::Kind::kPaint && option >= 0) paint = index;
        if (slot.kind == GarageSlot::Kind::kMod) {
            const auto* mod = option < 0 ? FittedIn(ids, *slot.slot, own) : ModAt(*slot.slot, own, index);
            if (option >= 0 && (!mod || !mods::BlockedBy(*mod, mods::Fitted(mods::All(), ids, own))))
                ids = mods::With(mods::All(), ids, slot.slot->id, mod ? mod->id : "");
            const auto choices = mods::Choices(mods::All(), slot.slot->id, own);
            const auto& with = mods::With(ids, own);
            if (with.trailer && std::ranges::any_of(choices, [](const mods::Mod* m) { return m->set.is_object() && m->set.contains("trailer"); }))
                return TrailerLook(with, garage::TrailerPaintIndex(vehicle));
        }
    }
    return {base, &own, std::move(ids), paint < own.paints.size() ? &own.paints[paint] : nullptr};
}

// --- A mooring tower's terminal: buying an airship -----------------------------------------------------------

menu::Page AirshipPage(RE::TESObjectREFR& tower)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player) return {};
    menu::Page out;
    if (openBuilds.empty()) {
        out.options.push_back({.label = i18n::Text("No airship for sale"), .cost = i18n::Text("You own all available airships."), .enabled = false});
        return out;
    }
    const auto stores = StoresAt(tower, *player);
    const auto scrap = ScrapHeld(stores);
    const bool busy = TowerBusy(tower);
    for (const auto* airship : openBuilds) {
        const auto perk = BuildPerkNeed(*airship);
        auto row = DescribeBuild(BuildName(*airship), RestoreCost(*airship), scrap, ItemsOf(VehicleConfig(*airship)->dockBuild, stores).needs,
            GodMode(), true, perk ? perk->label : std::string{}, perk && perk->missing);
        if (busy) {
            row.enabled = false;
            row.note = i18n::Text("The mooring berth is occupied.");
        }
        out.options.push_back(std::move(row));
    }
    return out;
}

bool BuyAirshipChosen(RE::TESObjectREFR& tower, std::size_t option)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player || option >= openBuilds.size()) return false;
    auto* airship = openBuilds[option];
    const auto stores = StoresAt(tower, *player);
    const bool free = GodMode();
    const auto cost = RestoreCost(*airship);
    const auto ingredients = ItemsOf(VehicleConfig(*airship)->dockBuild, stores);
    if (!free && !CanRestore(cost, ScrapHeld(stores), ingredients.needs)) return false;
    if (!free && RefusedForPerk(*airship)) return false;
    const auto* bought = BuyAirshipAt(tower, *airship);
    if (!bought) return false;
    // Counted a moment ago on this thread: running out part way is a bug, logged; the airship stays.
    if (!free && !TakeScrap(stores, cost)) spdlog::error("vehicles: mooring terminal: the player ran out of scrap part way");
    for (std::size_t i = 0; i < ingredients.items.size() && !free; ++i)
        if (const auto need = ingredients.needs[i].need; Take(stores, ingredients.items[i], need) != need)
            spdlog::error("vehicles: mooring terminal: the player ran out of {} part way", ingredients.needs[i].label);
    fuel::FillNew(*bought);
    return true;
}

menu::Page TowerRecallPage(RE::TESObjectREFR& tower)
{
    menu::Page out;
    openRecalls.clear();
    for (auto* ship : OwnedAirships()) {
        openRecalls.push_back(ship->GetHandle());
        const bool here = MooredAt(*ship, tower), busy = TowerBusy(tower, ship);
        out.options.push_back({.label = garage::DisplayName(*ship),
            .cost = here ? i18n::Text("Moored here") : busy ? i18n::Text("Berth occupied") : i18n::Text("Recall"), .note = WhereFrom(&tower, *ship),
            .enabled = !here && !busy, .stats = mods::ModStats(*VehicleConfig(*ship))});
    }
    if (openRecalls.empty())
        out.options.push_back({.label = i18n::Text("No airship to recall"), .cost = i18n::Text("Buy one on the Buy tab."), .enabled = false});
    return out;
}

// What the open menu's `pick` shows; no model: nothing.
Look LookOf(const baymenu::Pick& pick)
{
    const auto row = static_cast<std::size_t>(pick.row);
    const auto terminal = openBay.get();
    if (pick.row < 0 || !terminal) return {};
    if (pick.tab == baymenu::Tab::kBuy) {
        if (row >= openBuilds.size()) return {};
        // Shown in the paint it is built in (a carport's rusty).
        const auto& own = *VehicleConfig(*openBuilds[row]);
        const auto paint = BuiltPaint(*openBuilds[row]).value_or(0);
        return {openBuilds[row], &own, {}, paint < own.paints.size() ? &own.paints[paint] : nullptr};
    }
    using enum baymenu::Tab;
    const auto& handles = pick.tab == kModify ? openParked : pick.tab == kStore ? openStorage : pick.tab == kBoard ? openBoard : openRecalls;
    const auto vehicle = row < handles.size() ? handles[row].get() : nullptr;
    return vehicle && VehicleConfig(*vehicle) ? LookOf(*vehicle, pick.slot, pick.OptionIndex()) : Look{};
}

// `recalls`: that tab's page while nothing has moved since it was made, as a boat's row searches for water.
baymenu::Pages PagesOf(RE::TESObjectREFR& terminal, const menu::Page* recalls = nullptr)
{
    baymenu::Pages out{.parked = ParkedPage(terminal)};
    if (openKind == Terminal::kTower) {
        openBuilds = AirshipsForSale();
        out.buy = AirshipPage(terminal);
        out.recalls = TowerRecallPage(terminal);
        return out;
    }
    if (openKind == Terminal::kShipyard) {
        openBuilds = DockBuilds(ShipyardShip(terminal));
        out.buy = BuildPage(terminal);
        out.recalls = RecallPage(terminal);
        out.board = BoardPage(terminal);
        return out;
    }
    if (openKind != Terminal::kBay) return out;
    openBuilds = BayBuilds(terminal);
    out.buy = BayPage(terminal);
    out.storage = StoragePage(terminal);
    out.recalls = recalls ? *recalls : RecallsPage(terminal);
    if (out.recalls.options.empty()) out.recalls.options.push_back({.label = i18n::Text("No vehicle to recall"), .cost = i18n::Text("The vehicles you own are listed here."), .enabled = false});
    openRecallsPage = out.recalls;
    return out;
}

// What was picked in the menu, done; the pages after it, with why it was refused on its row.
void Picked(const baymenu::Pick& pick)
{
    const auto terminal = openBay.get();
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!terminal || !player) return baymenu::SetPages({});
    const auto row = static_cast<std::size_t>(std::max(0, pick.row));
    if (openKind == Terminal::kShipyard && pick.tab == baymenu::Tab::kBoard) {
        const auto aircraft = row < openBoard.size() ? openBoard[row].get() : nullptr;
        baymenu::Close();
        if (aircraft) BoardDocked(*aircraft);
        return;
    }
    if ((openKind == Terminal::kTower || openKind == Terminal::kShipyard) && pick.tab != baymenu::Tab::kModify) {
        const bool tower = openKind == Terminal::kTower, recall = pick.tab == baymenu::Tab::kRecall;
        std::string note;
        if (tower && recall) {
            if (row < openRecalls.size())
                if (const auto ship = openRecalls[row].get()) note = SummonAirship(*terminal, *ship);
        } else if (recall) RecallAircraft(*terminal, row);
        else if (tower) BuyAirshipChosen(*terminal, row);
        else BuildVertibird(*terminal, row);
        auto pages = PagesOf(*terminal);
        if (auto& options = (recall ? pages.recalls : pages.buy).options; !note.empty() && row < options.size()) options[row].note = note;
        return baymenu::SetPages(std::move(pages));
    }
    if (pick.tab != baymenu::Tab::kModify) {
        const bool storage = pick.tab == baymenu::Tab::kStore, recall = pick.tab == baymenu::Tab::kRecall;
        const auto& handles = storage ? openStorage : openRecalls;
        const auto vehicle = row < handles.size() ? handles[row].get() : nullptr;
        std::optional<std::string> note;
        if (recall || (storage && vehicle && Stored(*vehicle))) note = RecallChosen(*terminal, vehicle.get());
        else if (storage && vehicle) PutAway(*vehicle);
        else if (!storage) note = BuildAtBayChosen(*terminal, row);
        auto pages = PagesOf(*terminal);
        auto& options = (storage ? pages.storage : recall ? pages.recalls : pages.buy).options;
        if (note && !note->empty() && row < options.size()) options[row].note = *note;
        return baymenu::SetPages(std::move(pages));
    }
    const auto vehicle = row < openParked.size() ? openParked[row].get() : nullptr;
    std::optional<std::string> note;
    if (vehicle && pick.slot >= 0 && pick.option >= 0) {
        const auto slots = SlotsFor(*vehicle);
        if (static_cast<std::size_t>(pick.slot) < slots.size()) note = FitChosen(*terminal, *vehicle, slots[static_cast<std::size_t>(pick.slot)], static_cast<std::size_t>(pick.OptionIndex()));
        if (note) spdlog::info("vehicles: the terminal of {:08X} refused a mod of {:08X}: {}", terminal->GetFormID(), vehicle->GetFormID(), *note);
    }
    auto pages = PagesOf(*terminal, &openRecallsPage);
    // The rows keep their vehicles while the menu is on one: a new name can sort it elsewhere.
    if (vehicle && std::ranges::contains(openParked, vehicle->GetHandle())) {
        if (const auto at = static_cast<std::size_t>(std::ranges::find(openParked, vehicle->GetHandle()) - openParked.begin()); at != row && row < openParked.size()) {
            std::swap(openParked[at], openParked[row]);
            std::swap(pages.parked.options[at], pages.parked.options[row]);
        }
        pages.vehicle = ModifyPage(*vehicle, StoresAt(*terminal, *player));
        if (note && static_cast<std::size_t>(pick.slot) < pages.vehicle->slots.size())
            if (auto& options = pages.vehicle->slots[static_cast<std::size_t>(pick.slot)].page.options; static_cast<std::size_t>(pick.option) < options.size()) options[static_cast<std::size_t>(pick.option)].note = *note;
    }
    baymenu::SetPages(std::move(pages));
}

using IsActivatableFn = bool (*)(void*, const RE::TESObjectREFR*);
IsActivatableFn originalIsActivatable = nullptr;

// ViewCaster::IsActivatable (GameIDs.h): a STAT is never the activate pick, so a static wreck that can be restored, or
// a coolant pump, is let through; the R prompt then offers Restore or Collect (an MSTT car is picked already). Main
// thread, as the pick.
bool IsActivatable(void* caster, const RE::TESObjectREFR* ref)
{
    if (originalIsActivatable(caster, ref)) return true;
    if (const auto* config = ref && Wrecked(*ref) ? VehicleConfig(*ref) : nullptr; config && IsCreature(*config)) return true;
    auto* picked = const_cast<RE::TESObjectREFR*>(ref);
    return picked && (Restorable(*picked) || loot::Lootable(*picked) ||
                      // A building with pumps in it is offered by their bounds alone (AimedPrecombinedWreck).
                      (pump::Collectable(*picked) && pump::Parts(*picked).empty()));
}

// --- Aiming at a precombined wreck ----------------------------------------------------------------------------

constexpr float kAimScanRadius = 3000.0F;
// The pick's thread (main): the attached cells' aimable wrecks and pumps, and the cells they were gathered from.
std::vector<RE::ObjectRefHandle> precombinedWrecks;
std::vector<RE::TESObjectCELL*> scannedCells;
bool scanStale = true;

// What the R prompt offers something for (a wreck to restore or loot, a coolant pump), aimed at by its bounds when the
// pick names nothing: a precombined one has no 3D of its own, and some converted wrecks' bodies the pick never names
// (SeventySix.esm's motorcycle 0A351D45, a precombined ref the cells' maps did not hold in game).
bool Aimable(RE::TESObjectREFR& ref) { return Restorable(ref) || loot::Lootable(ref) || pump::Collectable(ref); }

// ExtraCombinedRefs (kCellCombinedRefs), the map IsCombinedObjectRef reads: each combined ref's form id to its
// precombine key, a BSTHashMap right after the BSExtraData header (OG 1.10.163 and AE 1.11.240 read it there).
using CombinedRefIds = RE::BSTHashMap<std::uint32_t, std::uint32_t>;
const CombinedRefIds* CombinedRefsOf(const RE::TESObjectCELL& cell)
{
    static_assert(sizeof(RE::BSExtraData) == 0x18);
    const auto* extra = cell.extraList ? cell.extraList->GetByType(RE::EXTRA_DATA_TYPE::kCellCombinedRefs) : nullptr;
    return extra ? reinterpret_cast<const CombinedRefIds*>(reinterpret_cast<const std::byte*>(extra) + sizeof(RE::BSExtraData)) : nullptr;
}

// The attached cells: the interior, or the loaded grid's.
void AttachedCells(const RE::TES& tes, std::vector<RE::TESObjectCELL*>& out)
{
    out.clear();
    if (tes.interiorCell) {
        if (tes.interiorCell->IsAttached()) out.push_back(tes.interiorCell);
        return;
    }
    if (const auto* grid = tes.gridCells)
        for (std::uint32_t x = 0; x < grid->dimension; ++x)
            for (std::uint32_t y = 0; y < grid->dimension; ++y)
                if (auto* cell = grid->GetCell(x, y); cell && cell->IsAttached()) out.push_back(cell);
}

// The restorable wrecks and coolant pumps of the attached cells, gathered again when those cells change (or a gathered
// one is gone: a load in the same cells). From the cells' combined ref maps and their reference lists: a temporary
// combined ref is in no cell's reference list (Vault 111's Megaloader is one that a walk misses).
void ScanPrecombinedWrecks()
{
    static std::vector<RE::TESObjectCELL*> cells;
    auto* tes = RE::TES::GetSingleton();
    if (!tes) return;
    AttachedCells(*tes, cells);
    if (!scanStale && cells == scannedCells) return;
    scanStale = false;
    std::swap(cells, scannedCells);
    precombinedWrecks.clear();
    std::size_t combined = 0, listed = 0;
    const auto gather = [](RE::TESObjectREFR* ref) {
        // Only one that resolves: a gathered one that does not marks the scan stale, every frame.
        if (ref && Aimable(*ref))
            if (const auto handle = ref->GetHandle(); handle.get() && !std::ranges::contains(precombinedWrecks, handle)) precombinedWrecks.push_back(handle);
    };
    for (auto* cell : scannedCells) {
        if (const auto* ids = CombinedRefsOf(*cell))
            for (const auto& entry : *ids) {
                ++combined;
                gather(RE::TESForm::GetFormByID<RE::TESObjectREFR>(entry.first));
            }
        cell->ForEachReference([&](RE::TESObjectREFR* ref) {
            ++listed;
            gather(ref);
            return RE::BSContainer::ForEachResult::kContinue;
        });
    }
    spdlog::info("vehicles: {} wrecks and pumps in the {} loaded cells ({} combined refs, {} listed) can be aimed at", precombinedWrecks.size(),
        scannedCells.size(), combined, listed);
}

// The wreck the camera looks at (RayEnters its bounds within kWreckAimReach of the player), nearest first.
RE::TESObjectREFR* AimedPrecombinedWreck()
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* camera = RE::PlayerCamera::GetSingleton();
    if (!player || !camera || !camera->cameraRoot) return nullptr;
    ScanPrecombinedWrecks();
    const auto& view = camera->cameraRoot->world;
    const Vec3 eye = ToVec(view.translate), look = FromNi(view.rotate).c1, waist = ToVec(player->data.location) + kUp * kWaistHeight;
    RE::TESObjectREFR* aimed = nullptr;
    float nearest = std::numeric_limits<float>::infinity();
    for (const auto& handle : precombinedWrecks) {
        const auto ref = handle.get();
        if (!ref) scanStale = true;
        const auto* base = ref ? ref->GetObjectReference() : nullptr;
        if (!base || ref->data.location.GetSquaredDistance(player->data.location) > kAimScanRadius * kAimScanRadius || !Aimable(*ref)) continue;
        const float scale = ref->refScale ? ref->refScale / 100.0F : 1.0F;
        const auto corner = [scale](const RE::NiNPShortPoint3& p) { return Vec3{float(p.x), float(p.y), float(p.z)} * scale; };
        const Box box{corner(base->boundData.boundMin), corner(base->boundData.boundMax)};
        const Basis rotation = RefRotation(ToVec(ref->data.angle));
        const Vec3 at = ToVec(ref->data.location);
        const auto aim = [&](const Box& bounds) {
            const auto enters = AimEnters(bounds, rotation.ApplyInverse(eye - at), rotation.ApplyInverse(look), rotation.ApplyInverse(waist - at));
            if (!enters || *enters >= nearest) return false;
            nearest = *enters;
            aimed = ref.get();
            return true;
        };
        const auto parts = pump::Parts(*ref);
        if (parts.empty()) aim(box);
        for (std::size_t i = 0; i < parts.size(); ++i)
            if (aim({parts[i].min * scale, parts[i].max * scale})) pump::Aim(*ref, i);
    }
    // Logged once per new target.
    static std::uint32_t lastAimed = 0;
    if (const auto id = aimed ? aimed->GetFormID() : 0; id != lastAimed) {
        lastAimed = id;
        if (aimed) spdlog::info("vehicles: aiming by bounds at {:08X} ({:08X})", id, aimed->GetObjectReference()->GetFormID());
    }
    return aimed;
}

// What the crosshair is on (fusionframework/CrosshairPick.h): a restorable wreck is handed over as its loot
// container (loot::Pick), for the quick-loot list. 
RE::TESObjectREFR* PickReference(RE::TESObjectREFR* found, fusionframework::crosshair::Cast) { return loot::Pick(UnderStandIn(found)); }

// ViewCasterData (GameIDs.h PickRefStore).
struct ViewCasterData {
    RE::ObjectRefHandle activatePick, magnetism, telekinesis, dialogue;
    RE::NiAVObject* object;
    RE::NiAVObject* shapeCastObject;
    std::uint32_t collisionGroup;
};
static_assert(sizeof(ViewCasterData) == 40);

// FO4 can show an activation prompt but reject the pick before TESFurniture::Activate, including large aircraft.
RE::ObjectRefHandle wreckPick, dockedPick;

bool ActivatePickedVehicle(void*, RE::ButtonEvent& button)
{
    if ((!wreckPick && !dockedPick) || std::string_view(button.QUserEvent().c_str()) != "Activate") return false;
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player || player->actorDoingPlayerCommand.get() || player->DoGetSitSleepState() != RE::SIT_SLEEP_STATE::kNormal) return false;
    if (const auto aircraft = dockedPick.get(); aircraft && CanBoardDocked(*aircraft)) {
        if (button.QJustPressed()) BoardDocked(*aircraft);
        return true;
    }
    const auto ref = wreckPick.get();
    if (!ref || !ref->Get3D() || !Wrecked(*ref)) return false;
    if (button.QJustPressed()) {
        if (const auto* config = VehicleConfig(*ref); config && IsCreature(*config)) HealMount(*ref);
        else garage::OpenTrunk(*ref);
    }
    return true;
}

// What UpdatePickRef stores, with an empty activate pick given the precombined wreck the camera looks at (as its loot
// container), which then gets the rollover and the R prompt like any other wreck. Here and not at FindReferenceFor3D:
// the engine asks that only for a body its short cast (fActivatePickLength) hits, so a precombined wreck that gave
// the cast nothing with 3D behind it would get no prompt (Vault 111's Megaloader).
ViewCasterData WithPrecombinedWreck(const ViewCasterData& data)
{
    wreckPick = {};
    dockedPick = {};
    auto out = data;
    // On foot only, as the R prompt (Garage.cpp Offers): driving past one is no aim at it.
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player) return out;
    const auto pick = out.activatePick.get();
    const auto* picked = pick ? VehicleConfig(*pick) : nullptr;
    if (player->DoGetSitSleepState() != RE::SIT_SLEEP_STATE::kNormal) {
        // Nor is any vehicle to be got into or looted from the seat of one, and a driver activates nothing at all: the
        // companions riding along sit in front of the camera.
        if (picked || PlayerDrives()) out.activatePick = {};
        return out;
    }
    if (picked && (picked->trunk > 0.0F || IsCreature(*picked)) && Wrecked(*pick)) wreckPick = out.activatePick;
    if (picked && picked->dock && CanBoardDocked(*pick)) dockedPick = out.activatePick;
    if (!pick || (picked && (picked->airship || dock::HasDavits(*picked))))
        if (auto* camera = RE::PlayerCamera::GetSingleton(); camera && camera->cameraRoot) {
            const auto& view = camera->cameraRoot->world;
            if (auto* docked = AimedDocked(ToVec(view.translate), FromNi(view.rotate).c1)) {
                out.activatePick = docked->GetHandle();
                if (CanBoardDocked(*docked)) dockedPick = out.activatePick;
                return out;
            }
        }
    // A garage is one reference, all of it an activator: only its terminal and its doors are to be used.
    if (pick && AtGarageWall(*pick)) out.activatePick = {};
    if (pick) return out;
    if (auto* wreck = AimedPrecombinedWreck()) out.activatePick = loot::Pick(wreck)->GetHandle();
    else if (auto* camera = RE::PlayerCamera::GetSingleton(); camera && camera->cameraRoot) {
        const auto& view = camera->cameraRoot->world;
        if (auto* vehicle = AimedVehicle(ToVec(view.translate), FromNi(view.rotate).c1)) out.activatePick = vehicle->GetHandle();
    }
    return out;
}

using UpdateDataFn = void* (*)(void*, const ViewCasterData*);
UpdateDataFn originalUpdateData = nullptr;
void* UpdateData(void* update, const ViewCasterData* data)
{
    const auto picked = WithPrecombinedWreck(*data);
    return originalUpdateData(update, &picked);
}

using SetDataFn = void (*)(void*, const ViewCasterData*, const RE::NiPoint3*);
SetDataFn originalSetData = nullptr;
void SetData(void* caster, const ViewCasterData* data, const RE::NiPoint3* contact)
{
    const auto picked = WithPrecombinedWreck(*data);
    originalSetData(caster, &picked, contact);
}

bool Calls(std::uintptr_t site, std::uintptr_t target)
{
    std::int32_t displacement{};
    std::memcpy(&displacement, reinterpret_cast<const void*>(site + 1), sizeof(displacement));
    return *reinterpret_cast<const std::uint8_t*>(site) == 0xE8 && site + 5 + displacement == target;
}

REL::Trampoline pickTrampoline{"B21_Vehicles precombined wrecks"};

bool InstallPrecombinedAim()
{
    const auto update = REL::Relocation<std::uintptr_t>{ids::UpdatePickRef}.address();
    const bool og = REX::FModule::IsRuntimeOG();
    const auto store = update + (og ? ids::kPickRefStoreOG : ids::kPickRefStoreAE);
    if (!Calls(store, REL::Relocation<std::uintptr_t>{ids::PickRefStore}.address())) return false;
    pickTrampoline.create(16);
    if (og) originalUpdateData = reinterpret_cast<UpdateDataFn>(pickTrampoline.write_call<5>(store, &UpdateData));
    else originalSetData = reinterpret_cast<SetDataFn>(pickTrampoline.write_call<5>(store, &SetData));
    return true;
}
}

float Condition(const RE::TESObjectREFR& vehicle) { return vehicles::Condition(vehicle).value_or(1.0F); }

namespace {
// Furniture cannot be in the game's trade window: the trader sells each vehicle as an item (MISC) that is swapped for it.
constexpr std::pair<std::uint32_t, std::uint32_t> kTraderVehicles[]{{0xFF0, 0x801}, {0xFF1, 0x840}, {0xFF2, 0x821}, {0xFF3, 0x822}};
}

bool DeliverFromTrader(RE::TESObjectREFR& truck)
{
    using fusionframework::forms::LookupForm;
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player) return true;
    for (const auto& [itemId, vehicleId] : kTraderVehicles) {
        auto* item = LookupForm<RE::TESBoundObject>(itemId, "B21_Vehicles.esp");
        auto* vehicle = LookupForm<RE::TESFurniture>(vehicleId, "B21_Vehicles.esp");
        if (!item || !vehicle || !HeldBy(*player, item)) continue;
        auto* built = BuildAtBay(truck, *vehicle);
        if (!built) {
            garage::Refuse(i18n::Text("No room near the truck for your vehicle. Clear some space and it will be delivered."));
            return false;
        }
        TakeFrom(*player, item, 1);
        fuel::FillNew(*built);
        spdlog::info("vehicles: trader delivered {:08X}", vehicle->GetFormID());
    }
    return true;
}

void OpenBayTerminal(RE::TESObjectREFR& bay)
{
    openBay = bay.GetHandle();
    openKind = IsBay(bay) ? Terminal::kBay : IsMooringTerminal(bay) ? Terminal::kTower : ShipyardShip(bay) ? Terminal::kShipyard : Terminal::kGarage;
    const char* name = bay.GetDisplayFullName();
    using enum baymenu::Tab;
    std::vector tabs{kModify};
    std::string title = name && *name ? i18n::Text(name) : i18n::Text("Build a vehicle");
    if (openKind == Terminal::kBay) tabs = {kBuy, kModify, kStore, kRecall};
    // The airship's own come back flying, and its aircraft only to its docks: neither is put away in storage.
    if (openKind == Terminal::kTower) tabs = {kBuy, kModify, kRecall};
    if (openKind == Terminal::kShipyard) {
        tabs = {kBuy, kModify, kRecall, kBoard};
        title = i18n::Text(RowboatWinch(bay) ? "Rowboat winch" : "Aircraft docks");
    }
    baymenu::Open({.bay = std::move(title), .tabs = std::move(tabs), .pages = PagesOf(bay), .look = settings::HudLook()});
}

void OpenModifyHere(RE::TESObjectREFR& vehicle)
{
    if (const auto why = ModifyHereRefusal(vehicle); !why.empty()) {
        spdlog::info("vehicles: Modify refused on {:08X}: {}", vehicle.GetFormID(), why);
        return RE::SendHUDMessage::ShowHUDMessage(why.c_str(), nullptr, true, true);
    }
    openBay = vehicle.GetHandle();
    openKind = Terminal::kVehicle;
    baymenu::Open({.bay = garage::DisplayName(vehicle), .tabs = {baymenu::Tab::kModify}, .pages = PagesOf(vehicle), .look = settings::HudLook()});
}

void UpdateBayModel()
{
    // Its constructor is in FusionFramework.dll. A global would load it before require::Check.
    static fusionframework::ModelPreview bayModel;
    constexpr char kRenderer[] = "B21VehiclesBayModel";
    // A selection that changes the look of a model already shown waits this long to be left alone first.
    constexpr float kSettleSeconds = 0.12F;
    using Clock = std::chrono::steady_clock;
    static bool up = false;
    // Each model's look as it was dressed, the last one asked of the preview and, for a changed look, since when it is asked.
    static std::vector<Look> dressed;
    static RE::TESBoundObject* loaded = nullptr;
    static Look asked;
    static Clock::time_point askedAt;
    const auto close = [] {
        bayModel.Close();
        dressed.clear();
        loaded = nullptr;
        up = false;
    };
    const auto shown = baymenu::Model();
    const auto look = LookOf(shown.pick);
    if (!look.model) {
        // The renderer goes with the menu: an idle one still holds the last model.
        if (up) close();
        return;
    }
    // The renderer keeps every model it showed, so one in another look (a paint, a mod) is only loaded anew by a new
    // renderer: neither a part nor a swap goes on a drawn model (below).
    const auto worn = std::ranges::find(dressed, look.model, &Look::model);
    if (worn != dressed.end() && *worn != look) {
        const auto now = Clock::now();
        if (std::exchange(asked, look) != look) askedAt = now;
        if (std::chrono::duration<float>(now - askedAt).count() >= kSettleSeconds) return close();
    }
    up = true;
    // The item preview applies only the base's own swap, so the parts and the paint go on the loaded model before it is
    // ever drawn, as the engine paints its own: a swap on a drawn model (its passes cleared) with Display run twice a
    // frame hangs the menu renderer. PollModel displays it hidden, and the loaded model stays culled until Show poses
    // it, so this frame displays nothing more.
    bool displayed = false;
    if (worn == dressed.end() && loaded == look.model) {
        displayed = true;
        if (auto* model = bayModel.PollModel(look.model, nullptr, kRenderer)) {
            if (model->GetAppCulled()) {
                if (look.own) mods::DressModel(*model, *look.own, look.mods);
                if (look.paint) garage::PaintModel(*model, *look.paint);
                if (!look.ramp.empty()) {
                    if (auto* ramp = model->GetObjectByName(RE::BSFixedString(look.ramp))) {
                        ramp->local.rotate = ToNi(RotateX(-ferry::kTruckRampUp * kDegToRad));
                        UpdateNode(ramp);
                    }
                }
            }
            dressed.push_back(look);
        }
    }
    bayModel.Show(look.model, nullptr, shown.x, shown.y, kRenderer, RE::UI_DEPTH_PRIORITY::kStandard3DModel, shown.size);
    loaded = look.model;
    if (!displayed) bayModel.Display();
}

void HealMount(RE::TESObjectREFR& vehicle)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    const auto* config = VehicleConfig(vehicle);
    const auto cost = StimpakCost(config && IsCreature(*config), vehicles::Condition(vehicle));
    if (!player || !cost || vehicle.IsDisabled() || vehicle.IsDeleted() || !vehicle.Get3D()) return;
    static auto* const stimpak = fusionframework::forms::LookupForm<RE::TESBoundObject>(0x023736, "Fallout4.esm");
    if (!stimpak || TakeFrom(*player, stimpak, cost) != cost)
        return RE::SendHUDMessage::ShowHUDMessage(i18n::Text("You need a Stimpak to heal this animal.").c_str(), nullptr, true, true);
    Restore(vehicle, 1.0F);
    RE::SendHUDMessage::ShowHUDMessage(i18n::Format("{} healed", garage::DisplayName(vehicle)).c_str(), nullptr, true, true);
}

void RepairTrack(RE::TESObjectREFR& vehicle)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player) return;
    Bill bill{};
    bill[kSteel] = parts::kTrackSteel;
    const auto say = [](const std::string& text) { RE::SendHUDMessage::ShowHUDMessage(text.c_str(), nullptr, true, true); };
    const auto stores = StoresAt(vehicle, *player);
    if (!GodMode() && (ScrapHeld(stores)[kSteel] < bill[kSteel] || !TakeScrap(stores, bill))) return say(i18n::Text("You need 5 steel to repair the track."));
    vats::FixTracks(vehicle);
    say(i18n::Text("Repairing the track"));
}

void Register()
{
    // The settlement stand's chest and the traveling trader's.
    for (const auto id : {0x000EEDU, 0x000FEFU})
        if (auto* const chest = fusionframework::forms::LookupForm<RE::TESObjectCONT>(id, "B21_Vehicles.esp"); chest && SoldKit(false) && SoldKit(true))
            if (!chest->AddObject(SoldKit(false), 3, nullptr) || !chest->AddObject(SoldKit(true), 2, nullptr)) spdlog::warn("repair: the vehicle trader has no repair kits");
    garage::AddMenuEntry({.label = i18n::Text("Heal with Stimpak"),
        .shown = [](RE::TESObjectREFR& vehicle) {
            const auto* config = VehicleConfig(vehicle);
            return StimpakCost(config && IsCreature(*config), vehicles::Condition(vehicle)) > 0;
        },
        .chosen = &HealMount});
    garage::AddMenuEntry({.label = i18n::Text("Repair"),
                          .shown =
                              [](RE::TESObjectREFR& vehicle) {
                                  const auto condition = vehicles::Condition(vehicle);
                                  return condition && !IsCreature(*VehicleConfig(vehicle)) && (Wrecked(vehicle) || !Whole(*condition) || CanOverRepair(vehicle, *condition));
                              },
                          .page = &Page,
                          .take = [](RE::TESObjectREFR& vehicle, std::size_t option) {
                              if (Apply(vehicle, option)) return true;
                              RE::SendHUDMessage::ShowHUDMessage(i18n::Text("The vehicle could not be repaired.").c_str(), nullptr, true, true);
                              return false;
                          }});
    garage::AddMenuEntry({.label = i18n::Text("Repair track (5 steel)"),
        .shown = [](RE::TESObjectREFR& vehicle) { return !Wrecked(vehicle) && vats::TrackWaits(vehicle); },
        .chosen = &RepairTrack});
    garage::AddMenuEntry({.label = i18n::Text("Restore"),
        .shown = [](RE::TESObjectREFR& wreck) { return Restorable(wreck) != nullptr; },
        .page = &RestorePage,
        .take = &RestoreWreck});
    garage::AddMenuEntry({.label = i18n::Text("Restore"),
        .shown = [](RE::TESObjectREFR& vehicle) { return PrewarIndex(vehicle).has_value(); },
        .page = &PrewarPage,
        .take = &RestorePrewar});
    // The shipyard's and the mooring tower's own terminals open the garage menu (Vehicles.cpp Activator); a carrier's is its vehicle menu.
    garage::AddMenuEntry({.label = i18n::Text("Board"), .shown = &CanBoardDocked,
        .chosen = [](RE::TESObjectREFR& ref) { BoardDocked(ref); }});
    garage::AddMenuEntry({.label = i18n::Text("Aircraft docks"), .shown = [](RE::TESObjectREFR& ref) { return ShipyardShip(ref) == &ref && !RowboatWinch(ref); },
        .chosen = &OpenBayTerminal});
    garage::AddMenuEntry({.label = i18n::Text("Rowboat winch"), .shown = [](RE::TESObjectREFR& ref) { return ShipyardShip(ref) == &ref && RowboatWinch(ref); },
        .chosen = &OpenBayTerminal});
    garage::AddMenuEntry({.label = i18n::Text("Modify"),
        .shown = [](RE::TESObjectREFR& vehicle) {
            return settings::ModifyAnywhere() && VehicleConfig(vehicle) && owned::Owns(vehicle) && !Wrecked(vehicle) && !SlotsFor(vehicle).empty();
        },
        .chosen = &OpenModifyHere});
    baymenu::Register([](baymenu::Pick pick) { fusionui::QueueGameTask([pick] { Picked(pick); }); });
    if (!fusionframework::hooks::Install(fusionframework::hooks::Hook{ids::IsActivatable, reinterpret_cast<void*>(&IsActivatable),
                                             reinterpret_cast<void**>(&originalIsActivatable)},
            "vehicles: static wrecks"))
        spdlog::error("vehicles: static wrecks cannot be restored (only the car wrecks that can be blown up)");
    if (!fusionframework::crosshair::AddFilter(100, PickReference)) spdlog::error("vehicles: no crosshair pick; wrecks have no quick loot");
    if (!InstallPrecombinedAim()) spdlog::error("vehicles: the crosshair pick differs from this runtime; precombined wrecks get no prompt");
    else if (!fusionframework::input::AddButtonHandler(fusionframework::input::Button::kActivate, 100, ActivatePickedVehicle))
        spdlog::warn("vehicles: search wreck trunks from the vehicle menu");
}

void SetRestoreScale(float scale) { restoreScale = std::isfinite(scale) ? std::clamp(scale, kMinRestoreScale, kMaxRestoreScale) : 1.0F; }

void SetPrecombined(bool on) { precombinedOn = on; }
void SetHidePrecombined(bool on) { hidePrecombined = on; }

void SetRestoreWrecks(std::string_view which)
{
    restoreWrecks = which == "none" ? RestoreWrecks::kNone : which == "bikes" ? RestoreWrecks::kBikes : RestoreWrecks::kAll;
}

menu::Page Page(RE::TESObjectREFR& vehicle)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    const auto condition = vehicles::Condition(vehicle);
    if (!player || !condition) return {};
    const bool wreck = Wrecked(vehicle);
    menu::Page out{.status = Status(*condition, wreck)};
    for (const auto& way : Ways(vehicle, *player, *condition, wreck))
        out.options.push_back(Describe(way, *condition, wreck, PutsOutFire(way.plan, wreck)));
    return out;
}

bool Apply(RE::TESObjectREFR& vehicle, std::size_t option)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    const auto condition = vehicles::Condition(vehicle);
    if (!player || !condition) return false;
    const bool wreck = Wrecked(vehicle);
    const auto ways = Ways(vehicle, *player, *condition, wreck);
    if (option >= ways.size()) return false;
    const auto& way = ways[option];
    if (!way.plan.possible || !PutsOutFire(way.plan, wreck)) return false;
    if (way.method == Method::kScrap) {
        // Ways counted the scrap a moment ago on this thread: running out part way is a bug, logged, and the vehicle
        // is still repaired for what was taken.
        if (!TakeScrap(StoresAt(vehicle, *player), way.plan.scrap)) spdlog::error("vehicles: repair: the player ran out of scrap part way");
    } else {
        // Counted a moment ago: a short take is a bug. What was taken goes back and nothing is repaired.
        std::vector<std::pair<RE::TESBoundObject*, std::uint32_t>> taken;
        std::uint32_t total = 0;
        for (auto* kit : Kits(way.method == Method::kImprovedKit)) {
            if (total == way.plan.kits) break;
            if (const auto got = Take(*player, kit, way.plan.kits - total)) taken.emplace_back(kit, got), total += got;
        }
        if (total != way.plan.kits) {
            spdlog::error("vehicles: repair: took {} of {} kits; they go back", total, way.plan.kits);
            for (const auto& [kit, count] : taken)
                player->AddObjectToContainer(kit, {}, static_cast<std::int32_t>(count), nullptr, RE::ITEM_REMOVE_REASON::kNone);
            return false;
        }
    }
    Restore(vehicle, way.plan.after);
    RE::SendHUDMessage::ShowHUDMessage((wreck ? i18n::Text("Vehicle rebuilt") : i18n::Format("Vehicle repaired ({:.0f}%)", way.plan.after * 100.0F)).c_str(),
        nullptr, true, true);
    return true;
}
}
