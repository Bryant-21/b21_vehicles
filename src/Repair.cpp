#include "pch.h"

#include "Repair.h"
#include "UiText.h"
#include "Fuel.h"
#include "GameIDs.h"
#include "Gunfire.h"
#include "BayMenu.h"
#include "Garage.h"
#include "Loot.h"
#include "NiBasis.h"
#include "GarageRules.h"
#include "Pump.h"
#include "RepairRules.h"
#include "Settings.h"
#include "TrailerRules.h"
#include "Vehicles.h"

#include "fusionframework/Api.h"
#include "fusionframework/FormLookup.h"
#include "fusionframework/contracts/B21Stash.h"
#include "fusionframework/ModelPreview.h"
#include "fusionframework/Hooks.h"

#include <cstring>
#include <format>
#include <limits>
#include <optional>
#include <unordered_set>

namespace vehicles::repair {
namespace {
RE::TESBoundObject* Kit(bool improved)
{
    static auto* const plain = fusionframework::forms::LookupForm<RE::TESBoundObject>(0x000800, "B21_CND.esp");
    static auto* const better = fusionframework::forms::LookupForm<RE::TESBoundObject>(0x000801, "B21_CND.esp");
    return improved ? better : plain;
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

// Who a page counts and takes from, in order: a workshop item's settlement workbench, then the player, then B21_Stash's
// shared stash (TakeSplit); the player alone anywhere else. Scrap given back goes to the first.
struct Stores {
    std::vector<RE::TESObjectREFR*> holders;
    Stores(RE::PlayerCharacter& player) : holders{&player} {}
};

// A workshop item's settlement workbench: its WorkshopItemKeyword (054BA6) link, which Workshop::GetWorkshop reads.
// shortcut: only that settlement's own workbench; vanilla also counts the ones its supply lines reach
// (Workshop::AddOtherContainers, no AE id), so add those when someone misses them.
RE::TESObjectREFR* Workbench(RE::TESObjectREFR& item)
{
    static auto* const keyword = fusionframework::forms::LookupForm<RE::BGSKeyword>(0x054BA6, "Fallout4.esm");
    auto* bench = keyword ? item.GetLinkedRef(keyword) : nullptr;
    const auto* base = bench ? bench->GetObjectReference() : nullptr;
    // A workbench that is no container (a mod's) keeps its storage elsewhere: the player alone then.
    return base && base->GetFormType() == RE::ENUM_FORM_ID::kCONT ? bench : nullptr;
}

// B21_Stash's shared stash (a soft dependency, fusionframework/contracts/B21Stash.h): it feeds vanilla benches through
// its WorkbenchMenuBase::BuildSharedContainer detour, after what the player carries, which a terminal never calls.
const B21Stash_Api* StashApi()
{
    static const B21Stash_Api* api{};
    if (!api) api = fusionframework::api::Find<B21Stash_Api>(kB21StashApi);
    return api;
}

Stores AtWorkshopItem(RE::TESObjectREFR& item, RE::PlayerCharacter& player)
{
    Stores stores{player};
    const auto* stash = StashApi();
    auto* home = FUSIONFRAMEWORK_API_HAS(stash, stashHome) ? stash->stashHome() : nullptr;
    // A workbench that mirrors the stash shows the home's inventory: counted once, as the home.
    auto* bench = Workbench(item);
    if (bench && home && FUSIONFRAMEWORK_API_HAS(stash, isStashMember) && stash->isStashMember(bench)) bench = nullptr;
    if (bench) stores.holders.insert(stores.holders.begin(), bench);
    if (home && home != bench) stores.holders.push_back(home);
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
// item gives beyond the need, and its other components, come back as scrap. False if the stores ran out part way.
bool TakePart(const Stores& stores, RE::BGSComponent* part, std::uint32_t need)
{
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
        if (!best) return false;
        const auto taken = Take(stores, best, (need + bestYield - 1) / bestYield);
        if (!taken) return false;
        const auto got = taken * bestYield, used = std::min(got, need);
        need -= used;
        GiveScrap(stores, part, got - used);
        for (const auto& entry : *best->componentData)
            if (entry.first != part) GiveScrap(stores, entry.first->As<RE::BGSComponent>(), taken * entry.second.i);
    }
    return true;
}

bool TakeScrap(const Stores& stores, const Bill& bill)
{
    for (std::size_t p = 0; p < kParts; ++p)
        if (!TakePart(stores, Parts()[p], bill[p])) return false;
    return true;
}

std::vector<Way> Ways(RE::TESObjectREFR& vehicle, RE::PlayerCharacter& player, float condition, bool wreck)
{
    if (GodMode()) return {Way{.method = Method::kScrap, .plan = FreePlan(condition, wreck), .free = true}};
    constexpr auto kAll = std::numeric_limits<std::uint32_t>::max();
    std::vector<Way> out;
    for (const bool improved : {false, true}) {
        if (!Kit(improved)) continue;
        Way way{improved ? Method::kImprovedKit : Method::kKit};
        way.kitsHeld = Held(player, Kit(improved));
        const float share = improved ? kImprovedKitShare : kKitShare;
        way.plan = KitPlan(condition, wreck, share, way.kitsHeld);
        way.full = KitPlan(condition, wreck, share, kAll);
        out.push_back(way);
    }
    const auto* config = VehicleConfig(vehicle);
    const auto bill = config->repairBill.value_or(DefaultBill(config->health));
    Way scrap{Method::kScrap};
    scrap.scrapHeld = ScrapHeld(player);
    scrap.plan = ScrapPlan(condition, wreck, bill, scrap.scrapHeld);
    Bill all;
    all.fill(kAll);
    scrap.full = ScrapPlan(condition, wreck, bill, all);
    out.push_back(scrap);
    return out;
}

// Below the fire stage (DamageStages) the vehicle burns down whatever it was given.
bool PutsOutFire(const Plan& plan, bool wreck) { return wreck || plan.after * 100.0F > static_cast<float>(kFirePercent); }

// --- Restore --------------------------------------------------------------------------------------------------

float restoreScale = 1.0F;
bool precombinedOn = true;
RestoreWrecks restoreWrecks = RestoreWrecks::kAll;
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
    return vehicle;
}

RE::TESFurniture* Restorable(RE::TESObjectREFR& wreck)
{
    auto* vehicle = Wreck(wreck);
    if (!vehicle || restoreWrecks == RestoreWrecks::kNone) return nullptr;
    // A bike is leaned on (a catalog `lean_node`: the motorcycles, dirt bike, bicycles) or pedalled (the tricycle).
    const auto* config = VehicleConfig(*vehicle);
    if (restoreWrecks == RestoreWrecks::kBikes && config->leanNode.empty() && !config->rider.pedals) return nullptr;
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

Ingredients RestoreItems(const RE::TESFurniture& vehicle, RE::PlayerCharacter& player) { return ItemsOf(VehicleConfig(vehicle)->restoreItems, player); }

// The material replacements of `swap`, as MaterialKey.
std::vector<std::string> Replacements(const RE::BGSMaterialSwap* swap)
{
    std::vector<std::string> out;
    if (swap)
        for (const auto& [original, entry] : swap->swapMap)
            if (const char* path = entry.swapMaterial.c_str(); path && *path) out.push_back(garage::MaterialKey(path));
    return out;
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
    for (const auto& paint : paints)
        looks.push_back(Replacements(paint.swap ? fusionframework::forms::LookupForm<RE::BGSMaterialSwap>(paint.swap->local, paint.swap->plugin) : nullptr));
    auto hulk = Replacements(model ? model->swapForm : nullptr);
    if (!garage::SharesAny(looks, hulk)) hulk = DrawnMaterials(wreck);
    return garage::HulkPaint(paints, looks, hulk);
}

menu::Page RestorePage(RE::TESObjectREFR& wreck)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* vehicle = Restorable(wreck);
    if (!player || !vehicle) return {};
    const char* name = vehicle->GetFullName();
    return {.status = RestoreStatus(name && *name ? i18n::Text(name) : i18n::Text("vehicle")),
        .options = {DescribeRestore(RestoreCost(*vehicle), ScrapHeld(*player), RestoreItems(*vehicle, *player).needs, GodMode())}};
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
    const auto ingredients = RestoreItems(*vehicle, *player);
    if (!free && !CanRestore(cost, ScrapHeld(*player), ingredients.needs)) return false;
    // A precombined wreck cannot be hidden (its triangles are instances in the cell's merged meshes, its collision part
    // of the cell's one combined physics mesh), so the vehicle is set down on clear ground beside it (FindRoom).
    RE::NEW_REFR_DATA create;
    create.location = wreck.data.location;
    create.direction = {0.0F, 0.0F, wreck.data.angle.z};
    const bool beside = Precombined(wreck);
    if (beside) {
        GroundSearch stats;
        const auto room = FindRoomBeside(*cell, *vehicle, ToVec(wreck.data.location), wreck.data.angle.z, ToVec(player->data.location), stats);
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
    }
    create.object = vehicle;
    if (cell->IsInterior()) create.interior = cell;
    else create.world = cell->worldSpace;
    create.forcePersist = true;
    const auto placed = data->CreateReferenceAtLocation(create).get();
    if (!placed) {
        const auto why = i18n::Text("The wreck could not be restored.");
        RE::SendHUDMessage::ShowHUDMessage(why.c_str(), nullptr, true, true);
        garage::Refuse(why);
        return false;
    }
    // Counted a moment ago on this thread: running out part way is a bug, logged; the vehicle stays.
    if (!free && !TakeScrap(*player, cost)) spdlog::error("vehicles: restore: the player ran out of scrap part way");
    for (std::size_t i = 0; i < ingredients.items.size() && !free; ++i)
        if (const auto need = ingredients.needs[i].need; Take(*player, ingredients.items[i], need) != need)
            spdlog::error("vehicles: restore: the player ran out of {} part way", ingredients.needs[i].label);
    // A restored wreck keeps its colour.
    if (const auto paint = HulkPaintOf(wreck, *vehicle)) garage::SetPaint(*placed, *paint);
    // A precombined one stays drawn; disabled, it is not offered again.
    wreck.Disable();
    loot::Restored(wreck);
    // The hulk's origin is not the vehicle's rest height (a hulk tipped on its side stands it in the air).
    Park(*placed, wreck);
    spdlog::info("vehicles: restored wreck {:08X} ({:08X}) into {:08X} ({}){}", wreck.GetFormID(), wreck.GetObjectReference()->GetFormID(),
        placed->GetFormID(), VehicleConfig(*vehicle)->editorId, beside ? " beside it (precombined)" : "");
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

std::uint32_t AcidHeld(RE::PlayerCharacter& player) { return ComponentHeld(player, Acid()); }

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
    if (!config || Wrecked(vehicle)) return std::nullopt;
    return garage::PrewarPaint(config->paints, garage::PaintIndex(vehicle));
}

PrewarBill PrewarCostOf(const RE::TESObjectREFR& vehicle)
{
    const auto* config = VehicleConfig(vehicle);
    return PrewarCost(config->repairBill.value_or(DefaultBill(config->health)));
}

std::vector<menu::Need> PrewarNeeds(const PrewarBill& cost, RE::PlayerCharacter& player)
{
    std::uint32_t cans = 0;
    for (auto* can : PaintCans()) cans += Held(player, can);
    const auto coolant = Held(player, Coolant());
    // Coolant scraps to acid: the bottles the bill takes as coolant are not there to scrap.
    const auto* bottle = Coolant() ? Coolant()->As<RE::TESObjectMISC>() : nullptr;
    const auto acid = AcidHeld(player), reserved = bottle ? std::min(coolant, cost.coolant) * Yield(*bottle, Acid()) : 0;
    return {{i18n::Text("Paint"), cost.paint, cans}, {i18n::Text("Acid"), cost.acid, acid - std::min(acid, reserved)}, {i18n::Text("Coolant"), cost.coolant, coolant}};
}

menu::Page PrewarPage(RE::TESObjectREFR& vehicle)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    const auto index = PrewarIndex(vehicle);
    if (!player || !index) return {};
    return {.status = PrewarStatus(VehicleConfig(vehicle)->paints[*index].name),
        .options = {DescribeRestore({}, {}, PrewarNeeds(PrewarCostOf(vehicle), *player), GodMode(), i18n::Text("Materials"))}};
}

// Takes the paint cans, acid and coolant and repaints the vehicle pre-war (kept as Customize keeps a paint).
bool RestorePrewar(RE::TESObjectREFR& vehicle, std::size_t option)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    const auto index = PrewarIndex(vehicle);
    if (!player || !index || option != 0) return false;
    const bool free = GodMode();
    const auto cost = PrewarCostOf(vehicle);
    if (!free && !CanRestore({}, {}, PrewarNeeds(cost, *player))) return false;
    if (!free) {
        // Counted a moment ago on this thread: running out part way is a bug, logged; the paint is still restored.
        std::uint32_t paint = cost.paint;
        for (auto* can : PaintCans()) paint -= Take(*player, can, paint);
        // Coolant first, or scrapping for acid could take the bottles.
        const bool coolant = Take(*player, Coolant(), cost.coolant) == cost.coolant, acid = TakePart(*player, Acid(), cost.acid);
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
        if (!weapon.ammo) continue;
        const auto* ammo = fusionframework::forms::LookupForm<RE::TESBoundObject>(weapon.ammo->local, weapon.ammo->plugin);
        if (!ammo || std::ranges::find(seen, ammo) != seen.end()) continue;
        seen.push_back(ammo);
        const auto held = Held(stores, ammo);
        const auto name = RE::TESFullName::GetFullName(*ammo);
        stats.push_back({.label = name.empty() ? i18n::Text("Ammo") : std::string(name), .value = std::to_string(held), .amount = static_cast<float>(held),
                         .labelIcon = "stat.ammo"});
    }
    return stats;
}

// --- The airship's shipyard terminal ----------------------------------------------------------------------------

menu::Page BuildPage(RE::TESObjectREFR&)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player) return {};
    const auto bays = DockBays();
    const auto scrap = ScrapHeld(*player);
    menu::Page out{.status = BaysStatus(bays.free, bays.all)};
    for (const auto* vehicle : DockBuilds()) {
        const auto* config = VehicleConfig(*vehicle);
        out.options.push_back(DescribeBuild(BuildName(*vehicle), RestoreCost(*vehicle), scrap, ItemsOf(config->dockBuild, *player).needs, GodMode(),
            bays.free > 0));
        out.options.back().stats = WithAmmo(VehicleStats(*config), *config, *player);
    }
    return out;
}

bool BuildVertibird(RE::TESObjectREFR&, std::size_t option)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    const auto builds = DockBuilds();
    if (!player || option >= builds.size()) return false;
    auto& vehicle = *builds[option];
    const bool free = GodMode();
    const auto cost = RestoreCost(vehicle);
    const auto ingredients = ItemsOf(VehicleConfig(vehicle)->dockBuild, *player);
    if (!free && !CanRestore(cost, ScrapHeld(*player), ingredients.needs)) return false;
    if (!free && RefusedForPerk(vehicle)) return false;
    const auto* built = BuildDocked(vehicle);
    if (!built) {
        RE::SendHUDMessage::ShowHUDMessage(i18n::Text("No free docking bay").c_str(), nullptr, true, true);
        return false;
    }
    // Counted a moment ago on this thread: running out part way is a bug, logged; the vehicle stays.
    if (!free && !TakeScrap(*player, cost)) spdlog::error("vehicles: shipyard: the player ran out of scrap part way");
    for (std::size_t i = 0; i < ingredients.items.size() && !free; ++i)
        if (const auto need = ingredients.needs[i].need; Take(*player, ingredients.items[i], need) != need)
            spdlog::error("vehicles: shipyard: the player ran out of {} part way", ingredients.needs[i].label);
    fuel::FillNew(*built);
    return true;
}

// --- A workshop bay's terminal (helipad, carport, pier) ---------------------------------------------------------

menu::Page BayPage(RE::TESObjectREFR& bay)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player) return {};
    const auto stores = AtWorkshopItem(bay, *player);
    const auto scrap = ScrapHeld(stores);
    menu::Page out;
    for (const auto* vehicle : BayBuilds(bay)) {
        const auto* config = VehicleConfig(*vehicle);
        const auto perk = BuildPerkNeed(*vehicle);
        const bool room = BayFree(bay, *vehicle);
        out.options.push_back(DescribeBuild(BuildName(*vehicle), RestoreCost(*vehicle), scrap, ItemsOf(config->dockBuild, stores).needs, GodMode(),
            room, perk ? perk->label : std::string{}, perk && perk->missing));
        out.options.back().stats = WithAmmo(VehicleStats(*config), *config, stores);
        if (!room) out.options.back().cost = BayFullNotice(bay);
    }
    return out;
}

// The bay whose terminal menu is open, and its vehicles as the menu lists them (main thread).
RE::ObjectRefHandle openBay;
std::vector<RE::TESFurniture*> openBuilds;
fusionframework::ModelPreview bayModel;
bool bayModelShown = false;
constexpr char kBayRenderer[] = "B21VehiclesBayModel";
// The vehicle the preview was last asked to show, and those whose model is painted (or was drawn before it could be):
// the renderer keeps the models it showed until it closes.
const RE::TESFurniture* bayLoaded = nullptr;
std::unordered_set<const RE::TESFurniture*> bayPainted;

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
    const auto stores = AtWorkshopItem(bay, *player);
    const bool free = GodMode();
    const auto cost = RestoreCost(vehicle);
    const auto ingredients = ItemsOf(VehicleConfig(vehicle)->dockBuild, stores);
    if (!free && !CanRestore(cost, ScrapHeld(stores), ingredients.needs)) return refuse(i18n::Text("Not enough materials to build it."));
    if (const auto perk = BuildPerkNeed(vehicle); !free && perk && perk->missing) return refuse(i18n::Format("Building this needs {}.", perk->label));
    const auto* built = BuildAtBay(bay, vehicle);
    if (!built) return refuse(BayFullNotice(bay));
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

// --- A mooring ramp's terminal: buying an airship ------------------------------------------------------------

menu::Page AirshipPage(RE::TESObjectREFR& ramp)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    const auto* airship = AirshipForSale();
    if (!player || !airship) return {};
    const auto stores = AtWorkshopItem(ramp, *player);
    menu::Page out;
    out.options.push_back(DescribeBuild(airship->GetFullName() ? airship->GetFullName() : "", RestoreCost(*airship), ScrapHeld(stores),
        ItemsOf(VehicleConfig(*airship)->dockBuild, stores).needs, GodMode(), true));
    return out;
}

bool BuyAirshipChosen(RE::TESObjectREFR& ramp, std::size_t option)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* airship = AirshipForSale();
    if (!player || !airship || option != 0) return false;
    const auto stores = AtWorkshopItem(ramp, *player);
    const bool free = GodMode();
    const auto cost = RestoreCost(*airship);
    const auto ingredients = ItemsOf(VehicleConfig(*airship)->dockBuild, stores);
    if (!free && !CanRestore(cost, ScrapHeld(stores), ingredients.needs)) return false;
    const auto* bought = BuyAirshipAt(ramp);
    if (!bought) return false;
    // Counted a moment ago on this thread: running out part way is a bug, logged; the airship stays.
    if (!free && !TakeScrap(stores, cost)) spdlog::error("vehicles: mooring terminal: the player ran out of scrap part way");
    for (std::size_t i = 0; i < ingredients.items.size() && !free; ++i)
        if (const auto need = ingredients.needs[i].need; Take(stores, ingredients.items[i], need) != need)
            spdlog::error("vehicles: mooring terminal: the player ran out of {} part way", ingredients.needs[i].label);
    fuel::FillNew(*bought);
    return true;
}

using IsActivatableFn = bool (*)(void*, const RE::TESObjectREFR*);
IsActivatableFn originalIsActivatable = nullptr;

// ViewCaster::IsActivatable (GameIDs.h): a STAT is never the activate pick, so a static wreck that can be restored, or
// a coolant pump, is let through; the R prompt then offers Restore or Collect (an MSTT car is picked already). Main
// thread, as the pick.
bool IsActivatable(void* caster, const RE::TESObjectREFR* ref)
{
    if (originalIsActivatable(caster, ref)) return true;
    auto* picked = const_cast<RE::TESObjectREFR*>(ref);
    return picked && (Restorable(*picked) || loot::Lootable(*picked) || pump::Collectable(*picked));
}

// --- Aiming at a precombined wreck ----------------------------------------------------------------------------

constexpr float kAimScanRadius = 3000.0F;
// The pick's thread (main): the attached cells' aimable wrecks and pumps, and the cells they were gathered from.
std::vector<RE::ObjectRefHandle> precombinedWrecks;
std::vector<RE::TESObjectCELL*> scannedCells;
bool scanStale = true;

// What the R prompt offers something for (a wreck to restore or loot, a coolant pump) and the pick cannot name.
bool Aimable(RE::TESObjectREFR& ref) { return (Restorable(ref) || loot::Lootable(ref) || pump::Collectable(ref)) && Precombined(ref); }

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

// The restorable precombined wrecks and coolant pumps of the attached cells, gathered again when those cells change
// (or a gathered one is gone: a load in the same cells). From the cells' combined ref maps: a temporary combined ref is
// in no cell's reference list, so a walk of those meets only the persistent ones (Vault 111's Megaloader is one that a
// walk misses).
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
    for (auto* cell : scannedCells)
        if (const auto* ids = CombinedRefsOf(*cell))
            for (const auto& entry : *ids)
                if (auto* ref = RE::TESForm::GetFormByID<RE::TESObjectREFR>(entry.first); ref && Aimable(*ref))
                    // Only one that resolves: a gathered one that does not marks the scan stale, every frame.
                    if (const auto handle = ref->GetHandle(); handle.get()) precombinedWrecks.push_back(handle);
    spdlog::info("vehicles: {} precombined wrecks and pumps in the {} loaded cells can be aimed at", precombinedWrecks.size(), scannedCells.size());
}

// The precombined wreck the camera looks at (RayEnters its bounds within kWreckAimReach of the player), nearest first.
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
        const auto enters = AimEnters(box, rotation.ApplyInverse(eye - at), rotation.ApplyInverse(look), rotation.ApplyInverse(waist - at));
        if (enters && *enters < nearest) {
            nearest = *enters;
            aimed = ref.get();
        }
    }
    // Logged once per new target.
    static std::uint32_t lastAimed = 0;
    if (const auto id = aimed ? aimed->GetFormID() : 0; id != lastAimed) {
        lastAimed = id;
        if (aimed) spdlog::info("vehicles: aiming at precombined {:08X} ({:08X})", id, aimed->GetObjectReference()->GetFormID());
    }
    return aimed;
}

using FindReferenceFn = RE::TESObjectREFR* (*)(RE::NiAVObject*);
FindReferenceFn originalFindReference = nullptr;

// ViewCaster::UpdatePickRef's FindReferenceFor3D calls (GameIDs.h): a restorable wreck is handed over as its loot
// container (loot::Pick), for the quick-loot list. The caller takes its own reference count on what it is given.
RE::TESObjectREFR* PickReference(RE::NiAVObject* object) { return loot::Pick(originalFindReference(object)); }

// ViewCasterData (GameIDs.h PickRefStore).
struct ViewCasterData {
    RE::ObjectRefHandle activatePick, magnetism, telekinesis, dialogue;
    RE::NiAVObject* object;
    RE::NiAVObject* shapeCastObject;
    std::uint32_t collisionGroup;
};
static_assert(sizeof(ViewCasterData) == 40);

// What UpdatePickRef stores, with an empty activate pick given the precombined wreck the camera looks at (as its loot
// container), which then gets the rollover and the R prompt like any other wreck. Here and not at FindReferenceFor3D:
// the engine asks that only for a body its short cast (fActivatePickLength) hits, so a precombined wreck that gave
// the cast nothing with 3D behind it would get no prompt (Vault 111's Megaloader).
ViewCasterData WithPrecombinedWreck(const ViewCasterData& data)
{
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
    if (!pick || (picked && picked->airship))
        if (auto* camera = RE::PlayerCamera::GetSingleton(); camera && camera->cameraRoot) {
            const auto& view = camera->cameraRoot->world;
            if (auto* docked = AimedDocked(ToVec(view.translate), FromNi(view.rotate).c1)) {
                out.activatePick = docked->GetHandle();
                return out;
            }
        }
    if (out.activatePick) return out;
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
    const auto find = REL::Relocation<std::uintptr_t>{ids::FindReferenceFor3D}.address();
    const bool og = REX::FModule::IsRuntimeOG();
    const auto& offsets = og ? ids::kPickRefCallsOG : ids::kPickRefCallsAE;
    const auto store = update + (og ? ids::kPickRefStoreOG : ids::kPickRefStoreAE);
    for (const auto offset : offsets)
        if (!Calls(update + offset, find)) return false;
    if (!Calls(store, REL::Relocation<std::uintptr_t>{ids::PickRefStore}.address())) return false;
    pickTrampoline.create(64);
    for (const auto offset : offsets)
        originalFindReference = reinterpret_cast<FindReferenceFn>(pickTrampoline.write_call<5>(update + offset, &PickReference));
    if (og) originalUpdateData = reinterpret_cast<UpdateDataFn>(pickTrampoline.write_call<5>(store, &UpdateData));
    else originalSetData = reinterpret_cast<SetDataFn>(pickTrampoline.write_call<5>(store, &SetData));
    return true;
}
}

float Condition(const RE::TESObjectREFR& vehicle) { return vehicles::Condition(vehicle).value_or(1.0F); }

void OpenBayTerminal(RE::TESObjectREFR& bay)
{
    openBay = bay.GetHandle();
    openBuilds = BayBuilds(bay);
    const char* name = bay.GetDisplayFullName();
    baymenu::Open({.bay = name && *name ? i18n::Text(name) : i18n::Text("Build a vehicle"), .page = BayPage(bay), .look = settings::HudLook()});
}

void UpdateBayModel()
{
    const auto shown = baymenu::Model();
    const bool show = shown.option >= 0 && static_cast<std::size_t>(shown.option) < openBuilds.size() && openBay.get();
    if (!show) {
        // The renderer goes with the menu: an idle one still holds the last model.
        if (std::exchange(bayModelShown, false)) bayModel.Close(), bayPainted.clear(), bayLoaded = nullptr;
        return;
    }
    bayModelShown = true;
    auto* vehicle = openBuilds[static_cast<std::size_t>(shown.option)];
    // Shown in the paint it is built in (a carport's rusty). The item preview applies only the base's own swap, so the
    // paint goes on the loaded model before it is ever drawn, as the engine paints its own: a swap on a drawn model (its
    // passes cleared) with Display run twice a frame hangs the menu renderer. PollModel displays it hidden,
    // and the loaded model stays culled until Show poses it, so this frame displays nothing more.
    bool displayed = false;
    if (const auto paint = BuiltPaint(*openBay.get(), *vehicle); paint && bayLoaded == vehicle && !bayPainted.contains(vehicle)) {
        displayed = true;
        if (auto* model = bayModel.PollModel(vehicle, nullptr, kBayRenderer)) {
            if (model->GetAppCulled()) garage::PaintModel(*model, *vehicle, *paint);
            bayPainted.insert(vehicle);
        }
    }
    bayModel.Show(vehicle, nullptr, shown.x, shown.y, kBayRenderer, RE::UI_DEPTH_PRIORITY::kStandard3DModel, shown.size);
    bayLoaded = vehicle;
    if (!displayed) bayModel.Display();
}

void Register()
{
    garage::AddMenuEntry({.label = i18n::Text("Repair"),
                          .shown =
                              [](RE::TESObjectREFR& vehicle) {
                                  const auto condition = vehicles::Condition(vehicle);
                                  return condition && (Wrecked(vehicle) || !Whole(*condition));
                              },
                          .page = &Page,
                          .take = [](RE::TESObjectREFR& vehicle, std::size_t option) {
                              if (Apply(vehicle, option)) return true;
                              RE::SendHUDMessage::ShowHUDMessage(i18n::Text("The vehicle could not be repaired.").c_str(), nullptr, true, true);
                              return false;
                          }});
    garage::AddMenuEntry({.label = i18n::Text("Restore"),
        .shown = [](RE::TESObjectREFR& wreck) { return Restorable(wreck) != nullptr; },
        .page = &RestorePage,
        .take = &RestoreWreck});
    garage::AddMenuEntry({.label = i18n::Text("Restore"),
        .shown = [](RE::TESObjectREFR& vehicle) { return PrewarIndex(vehicle).has_value(); },
        .page = &PrewarPage,
        .take = &RestorePrewar});
    garage::AddMenuEntry({.label = i18n::Text("Build an aircraft"), .shown = [](RE::TESObjectREFR& ref) { return IsShipyard(ref); }, .page = &BuildPage, .take = &BuildVertibird});
    baymenu::Register([](int option) {
        F4SE::GetTaskInterface()->AddTask([option] {
            const auto bay = openBay.get();
            if (!bay) return baymenu::SetPage({});
            const auto refused = BuildAtBayChosen(*bay, static_cast<std::size_t>(option));
            auto page = BayPage(*bay);
            if (refused && static_cast<std::size_t>(option) < page.options.size()) page.options[static_cast<std::size_t>(option)].note = *refused;
            baymenu::SetPage(std::move(page));
        });
    });
    garage::AddMenuEntry({.label = i18n::Text("Summon airship"), .shown = [](RE::TESObjectREFR& ref) { return IsMooringTerminal(ref) && HasAirship(); },
        .chosen = &SummonAirship});
    garage::AddMenuEntry({.label = i18n::Text("Buy an airship"), .shown = [](RE::TESObjectREFR& ref) { return IsMooringTerminal(ref) && AirshipForSale(); },
        .page = &AirshipPage, .take = &BuyAirshipChosen});
    if (!fusionframework::hooks::Install(fusionframework::hooks::Hook{ids::IsActivatable, reinterpret_cast<void*>(&IsActivatable),
                                             reinterpret_cast<void**>(&originalIsActivatable)},
            "vehicles: static wrecks"))
        spdlog::error("vehicles: static wrecks cannot be restored (only the car wrecks that can be blown up)");
    if (!InstallPrecombinedAim()) spdlog::error("vehicles: the crosshair pick differs from this runtime; precombined wrecks get no prompt");
}

void SetRestoreScale(float scale) { restoreScale = std::isfinite(scale) ? std::clamp(scale, kMinRestoreScale, kMaxRestoreScale) : 1.0F; }

void SetPrecombined(bool on) { precombinedOn = on; }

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
        if (!TakeScrap(*player, way.plan.scrap)) spdlog::error("vehicles: repair: the player ran out of scrap part way");
    } else {
        auto* kit = Kit(way.method == Method::kImprovedKit);
        // Counted a moment ago: a short take is a bug. What was taken goes back and nothing is repaired.
        if (const auto taken = Take(*player, kit, way.plan.kits); taken != way.plan.kits) {
            spdlog::error("vehicles: repair: took {} of {} kits; they go back", taken, way.plan.kits);
            if (taken) player->AddObjectToContainer(kit, {}, static_cast<std::int32_t>(taken), nullptr, RE::ITEM_REMOVE_REASON::kNone);
            return false;
        }
    }
    Restore(vehicle, way.plan.after);
    RE::SendHUDMessage::ShowHUDMessage((wreck ? i18n::Text("Vehicle rebuilt") : i18n::Format("Vehicle repaired ({:.0f}%)", way.plan.after * 100.0F)).c_str(),
        nullptr, true, true);
    return true;
}

std::vector<menu::Need> PaintNeeds()
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player) return {};
    return {{i18n::Text("Adhesive"), garage::kPaintAdhesive, ComponentHeld(*player, Adhesive())},
        {i18n::Text("Oil"), garage::kPaintOil, ComponentHeld(*player, Parts()[kOil])}};
}

bool PayPaint()
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    const auto needs = PaintNeeds();
    if (!player || needs.empty() || std::ranges::any_of(needs, [](const menu::Need& n) { return n.have < n.need; })) return false;
    // Counted a moment ago on this thread: running out part way is a bug, logged; the paint stays.
    if (!TakePart(*player, Adhesive(), garage::kPaintAdhesive) || !TakePart(*player, Parts()[kOil], garage::kPaintOil))
        spdlog::error("vehicles: repaint: the player ran out part way");
    return true;
}
}
