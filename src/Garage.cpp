#include "pch.h"

#include "Garage.h"
#include "UiText.h"

#include "GameIDs.h"
#include "GarageRules.h"
#include "Gunfire.h"
#include "Loot.h"
#include "Mods.h"
#include "Owned.h"
#include "Repair.h"
#include "Settings.h"
#include "VehicleMenu.h"
#include "Vehicles.h"

#include "fusionframework/ActivateChoices.h"
#include "fusionframework/FormLookup.h"
#include "fusionframework/Hooks.h"
#include "fusionui/Tasks.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <limits>
#include <mutex>
#include <unordered_map>
#include <unordered_set>

namespace vehicles::garage {
namespace {
constexpr std::uint32_t kRecord = 'GRGE';
constexpr const char* kPlugin = "B21_Vehicles.esp";

// A vehicle's Customize choices as form ids, 0 for its own (material swaps and a horn SNDR), and Rename's name, empty
// for its own.
struct Picks {
    std::uint32_t paint = 0, trailerPaint = 0, horn = 0;
    std::string name;
    DriveLayout drive = DriveLayout::kOwn;
};
std::mutex lock;
// By the vehicle reference's form id.
std::unordered_map<std::uint32_t, Picks> picks;

// Main thread: the 3D a vehicle or its trailer was last painted on, held so that a reload cannot reuse the address
// unseen, and one property the paint swapped with the material it got. Painting only when the 3D was replaced would
// leave a rebinding of a loaded 3D's materials unpainted, so a witness whose material changed is painted again, up to
// kMaxRepaints times for the same 3D. The swap is queued, so the witness's first change is the swap landing
// (`landed`), and only a change after that is a rebinding; otherwise every paint job would repaint kMaxRepaints times.
struct Dressed {
    RE::NiPointer<RE::NiAVObject> root;
    RE::NiPointer<RE::BSShaderProperty> witness;
    RE::BSShaderMaterial* material = nullptr;
    bool landed = false;
    int repaints = 0;
};
constexpr int kMaxRepaints = 8;
struct Painted {
    Dressed body, trailer;
};
std::unordered_map<std::uint32_t, Painted> painted;
// Set by the co-save's revert (under `lock`): `painted` belongs to the game that was.
bool reverted = false;
// Main thread: vehicles disabled for a reload (Repaint), enabled by Update once their 3D is gone and settled once the
// new one is in.
struct Reload {
    RE::ObjectRefHandle handle;
    bool enabled = false;
};
std::vector<Reload> reloading;

std::vector<MenuEntry> others;

void Notify(const char* text) { RE::SendHUDMessage::ShowHUDMessage(text, nullptr, true, true); }

std::uint32_t SwapId(const Paint& paint)
{
    auto* swap = paint.swap ? fusionframework::forms::LookupForm<RE::BGSMaterialSwap>(paint.swap->local, paint.swap->plugin) : nullptr;
    return swap ? swap->GetFormID() : 0;
}

// 0: the vehicle's own; i: kHorns[i - 1].
std::uint32_t HornId(std::size_t index)
{
    auto* horn = index ? fusionframework::forms::LookupForm<RE::BGSSoundDescriptorForm>(kHorns[index - 1].local, kPlugin) : nullptr;
    return horn ? horn->GetFormID() : 0;
}

RE::BGSSoundDescriptorForm* OwnHorn(const Config& config)
{
    const auto found = config.sounds.find("horn");
    const auto& key = found != config.sounds.end() ? found->second.start : std::nullopt;
    return key ? fusionframework::forms::LookupForm<RE::BGSSoundDescriptorForm>(key->local, key->plugin) : nullptr;
}

// The 3Ds whose queued swap has not landed.
std::mutex landingLock;
std::unordered_set<const RE::NiAVObject*> landing;

// The textures of the paints a 3D has worn, kept for as long as anything else holds it: some draw of the last paint
// outlived the clearing below and, seconds later, bound its freed texture (a crash). The 3D goes before its textures.
struct Worn {
    std::unordered_map<RE::NiTexture*, RE::NiPointer<RE::NiTexture>> textures;
    RE::NiPointer<RE::NiAVObject> root;
};
std::unordered_map<const RE::NiAVObject*, Worn> worn;

void KeepTextures(RE::NiAVObject& root)
{
    auto& kept = worn[&root];
    kept.root.reset(&root);
    RE::BSVisit::TraverseScenegraphGeometries(&root, [&](RE::BSGeometry* geometry) {
        auto* property = netimmerse_cast<RE::BSLightingShaderProperty*>(geometry->properties[1].get());
        if (!property || !property->material) return RE::BSVisitControl::kContinue;
        std::array<RE::NiTexture*, 16> textures{};
        const auto count = static_cast<RE::BSLightingShaderMaterialBase*>(property->material)->GetTextures(textures.data(), static_cast<std::uint32_t>(textures.size()));
        for (std::uint32_t i = 0; i < count; ++i) kept.textures.try_emplace(textures[i], textures[i]);
        return RE::BSVisitControl::kContinue;
    });
}

// A swap frees the last paint's textures, but a shape already drawn keeps a command buffer pointing at them unless its
// shader flags changed: it was drawn unpainted, then with a freed texture (a crash). Cleared as the swap lands, since
// it is queued for where nothing is being rendered: earlier, the next frame rebuilds the buffer from the old paint.
using ApplySwapFn = void (*)(RE::NiAVObject*, const RE::BGSMaterialSwap*, float, float, void*);
ApplySwapFn originalApplySwap = nullptr;

void SwapLands(RE::NiAVObject* root, const RE::BGSMaterialSwap* swap, float base, float remap, void* requestOnly)
{
    const bool ours = [&] {
        const std::scoped_lock guard(landingLock);
        if (!landing.erase(root)) return false;
        KeepTextures(*root);
        return true;
    }();
    originalApplySwap(root, swap, base, remap, requestOnly);
    if (!ours) return;
    RE::BSShaderUtil::ClearRenderPasses(root);
    spdlog::info("vehicles: paint {:08X} applied", swap ? swap->GetFormID() : 0);
}

// TaskQueueInterface::QueueApplyMaterialSwap: the engine's own path for a model's MODS (BGSModelMaterialSwap::Apply
// on the 3D), with no colour remap (FLT_MAX), as Inventory3DManager calls it.
void ApplySwap(RE::NiAVObject& root, std::uint32_t swapId)
{
    auto* swap = RE::TESForm::GetFormByID<RE::BGSMaterialSwap>(swapId);
    auto* tasks = RE::TaskQueueInterface::GetSingleton();
    if (!swap || !tasks) return;
    using Fn = void (*)(RE::TaskQueueInterface*, RE::NiAVObject*, RE::BGSMaterialSwap*, float, bool, bool);
    static REL::Relocation<Fn> queue{ids::QueueApplyMaterialSwap};
    {
        const std::scoped_lock guard(landingLock);
        landing.insert(&root);
    }
    queue(tasks, &root, swap, std::numeric_limits<float>::max(), true, true);
}

void PaintHelmet(RE::NiAVObject& root, std::uint32_t swapId)
{
    using PaintModelFn = const char* (*)(std::uint32_t, const char*);
    static const auto resolve = [] {
        const auto core = REX::W32::GetModuleHandleW(L"FusionFramework.dll");
        return core ? reinterpret_cast<PaintModelFn>(REX::W32::GetProcAddress(core, "FusionFramework_PaintModel")) : nullptr;
    }();
    const auto* path = swapId && resolve ? resolve(swapId, "B21_Vehicles\\LibertyPrime01.nif#HEAD") : nullptr;
    auto* current = root.GetObjectByName(kPrimeHelmet);
    if (!path && !current) return;
    auto* inside = root.GetObjectByName("Internals:2");
    auto* outside = root.GetObjectByName("Externals:3");
    auto* bone = root.GetObjectByName("HEAD");
    if (!inside || !outside || !bone || !bone->IsNode()) return;
    if (current) {
        if (!path) {
            inside->SetAppCulled(current->GetAppCulled());
            outside->SetAppCulled(current->GetAppCulled());
            bone->IsNode()->DetachChild(current);
        }
        return;
    }
    auto model = LoadModel(path);
    if (!model || model->children.empty()) return;
    auto helmet = mods::PlainPart(*model);
    helmet->name = kPrimeHelmet;
    helmet->SetAppCulled(inside->GetAppCulled());
    // The garage loads a hidden model. AttachChild would cache every shape as hidden (see mods::DressModel).
    constexpr std::uint64_t kAppCulled = 1;
    const auto hidden = root.flags.flags & kAppCulled;
    root.flags.flags &= ~kAppCulled;
    bone->IsNode()->AttachChild(helmet.get(), true);
    inside->SetAppCulled(true);
    outside->SetAppCulled(true);
    UpdateNode(&root);
    root.flags.flags |= hidden;
}

// Paints `root` with `swapId` and keeps the first property it swapped as the witness.
void PaintRoot(Dressed& held, RE::NiAVObject& root, std::uint32_t swapId)
{
    PaintHelmet(root, swapId);
    ApplySwap(root, swapId);
    held.root.reset(&root);
    held.witness.reset();
    held.material = nullptr;
    held.landed = false;
    const auto* swap = RE::TESForm::GetFormByID<RE::BGSMaterialSwap>(swapId);
    if (!swap) return;
    RE::BSVisit::TraverseScenegraphGeometries(&root, [&](RE::BSGeometry* geometry) {
        auto* property = netimmerse_cast<RE::BSShaderProperty*>(geometry->properties[1].get());
        const char* name = property ? property->name.c_str() : nullptr;
        if (!name || !*name) return RE::BSVisitControl::kContinue;
        const auto key = MaterialKey(name);
        for (const auto& [original, entry] : swap->swapMap) {
            const auto replacement = MaterialKey(entry.swapMaterial.c_str() ? entry.swapMaterial.c_str() : "");
            if (MaterialKey(original.c_str() ? original.c_str() : "") == key && !replacement.empty() && replacement != key) {
                held.witness.reset(property);
                held.material = property->material;
                return RE::BSVisitControl::kStop;
            }
        }
        return RE::BSVisitControl::kContinue;
    });
}

// Paints `ref`'s 3D with `swapId` once a load of it, and again if its materials were rebound since.
void Dress(RE::TESObjectREFR* ref, Dressed& held, std::uint32_t swapId)
{
    auto* root = ref ? ref->Get3D() : nullptr;
    if (held.root.get() == root) {
        if (!root || !swapId || !held.witness || held.witness->material == held.material || held.repaints >= kMaxRepaints) return;
        if (!held.landed) {
            held.material = held.witness->material;
            held.landed = true;
            return;
        }
        if (++held.repaints == kMaxRepaints) spdlog::warn("vehicles: {:08X} keeps losing its paint; left as it is", ref->GetFormID());
        else spdlog::info("vehicles: {:08X} lost its paint on the same 3D; painted again", ref->GetFormID());
        const int repaints = held.repaints;
        PaintRoot(held, *root, swapId);
        held.repaints = repaints;
        return;
    }
    held = {};
    held.root.reset(root);
    if (root && swapId) PaintRoot(held, *root, swapId);
}

// Whether swap `to` replaces every material swap `from` replaced; what it leaves stays `from`'s.
bool Covers(std::uint32_t to, std::uint32_t from)
{
    const auto* next = RE::TESForm::GetFormByID<RE::BGSMaterialSwap>(to);
    const auto* last = RE::TESForm::GetFormByID<RE::BGSMaterialSwap>(from);
    return !next || !last || std::ranges::all_of(last->swapMap, [&](const auto& entry) { return next->swapMap.contains(entry.first); });
}

// A paint changed in the menu. Swaps key on the materials' original names (the engine renames nothing without
// bRenamePropertiesOnMaterialSwap) and skip a name that maps to itself, so the model's own look, or what the last
// paint swapped and the new one doesn't, comes back only with a reload of its 3D (then Update dresses it).
void Repaint(RE::TESObjectREFR* ref, Dressed& held, std::uint32_t from, std::uint32_t to)
{
    auto* root = ref ? ref->Get3D() : nullptr;
    if (!root || from == to) return;
    if (to && (!from || Covers(to, from))) {
        PaintRoot(held, *root, to);
        return;
    }
    held = {};
    // The reload raises no TESObjectLoadedEvent (a scriptless FURN), so Update settles the new 3D as LoadSink would.
    // Disable only queues the 3D's removal (QueueSet3DNull) and Enable loads nothing while a 3D is attached, so both in
    // one frame leave it enabled with no 3D: Update enables it once the removal has run.
    ref->Disable();
    reloading.push_back({ref->GetHandle()});
}

// --- The menu ---------------------------------------------------------------------------------------------

// One entry of the open menu: its view and what it does.
struct Item {
    menu::Entry entry;
    std::function<void(RE::TESObjectREFR&)> chosen;
    std::function<MenuPage(RE::TESObjectREFR&)> page;
    std::function<bool(RE::TESObjectREFR&, std::size_t)> take;
};

// A vehicle's own entries, then the other features' that show for `ref`; with no config (a world wreck) theirs only.
std::vector<Item> Entries(RE::TESObjectREFR& ref, const Config* config)
{
    std::vector<Item> items;
    for (const auto entry : config ? MenuEntries(*config, Wrecked(ref), HasCoats(*config) && owned::Owns(ref)) : std::vector<Entry>{}) {
        switch (entry) {
        case Entry::kCustomize: items.push_back({{i18n::Text("Customize"), menu::Kind::kCustomize}}); break;
        case Entry::kRename: items.push_back({{i18n::Text("Rename"), menu::Kind::kRename}}); break;
        case Entry::kTrunk: items.push_back({{IsCreature(*config) ? i18n::Text("Saddlebags") : i18n::Text("Trunk"), menu::Kind::kPick}, &OpenTrunk}); break;
        }
    }
    for (const auto& other : others)
        if (other.shown(ref)) items.push_back({{other.label, other.page ? menu::Kind::kOptions : menu::Kind::kPick}, other.chosen, other.page, other.take});
    return items;
}

enum class Row : std::uint8_t { kHorn, kDrive, kCoat };

// The open menu's vehicle, entries and Customize rows (main thread).
struct Open {
    RE::ObjectRefHandle ref;
    std::vector<Item> items;
    std::vector<Row> rows;
} open;

// The open menu's entry `entry`, if its vehicle is still there.
std::pair<RE::NiPointer<RE::TESObjectREFR>, const Item*> Opened(int entry)
{
    auto ref = open.ref.get();
    const auto index = static_cast<std::size_t>(entry);
    return ref && entry >= 0 && index < open.items.size() ? std::pair{ref, &open.items[index]} : std::pair{decltype(ref){}, nullptr};
}

void Pick(int entry)
{
    if (const auto [ref, item] = Opened(entry); item && item->chosen) item->chosen(*ref);
}

// Why the option being taken was refused (Refuse), for its row.
std::optional<std::string> refusal;

// An option taken on another feature's page: the page again, as taking it changed it.
void Take(int entry, int option)
{
    const auto [ref, item] = Opened(entry);
    if (!item || !item->take || !item->page || option < 0) return;
    refusal.reset();
    item->take(*ref, static_cast<std::size_t>(option));
    // A page with nothing left on it ends the menu (Restore: the wreck became a vehicle).
    auto page = item->page(*ref);
    if (refusal && static_cast<std::size_t>(option) < page.options.size()) page.options[static_cast<std::size_t>(option)].note = *std::exchange(refusal, std::nullopt);
    if (page.options.empty()) menu::Close();
    else menu::SetPage(entry, std::move(page));
}

void Rename(std::string name)
{
    const auto ref = open.ref.get();
    if (!ref) return;
    const std::scoped_lock guard(lock);
    picks[ref->GetFormID()].name = CleanName(name);
}

// A Customize row stepped to `value`: kept, and a horn played at once.
void Change(int row, int value)
{
    const auto ref = open.ref.get();
    const auto* config = ref ? VehicleConfig(*ref) : nullptr;
    if (!config || row < 0 || static_cast<std::size_t>(row) >= open.rows.size() || value < 0) return;
    const auto index = static_cast<std::size_t>(value);
    const auto kind = open.rows[static_cast<std::size_t>(row)];
    if (kind == Row::kCoat) {
        if (HasCoats(*config) && owned::Owns(*ref) && !Wrecked(*ref)) SetPaint(*ref, index);
        return;
    }
    if (kind == Row::kDrive) {
        if (index >= kDriveRow.size()) return;
        // Taken by the drive's next frame (DriveShare).
        const std::scoped_lock guard(lock);
        picks[ref->GetFormID()].drive = static_cast<DriveLayout>(index);
        return;
    }
    if (index > kHorns.size()) return;
    const auto to = HornId(index);
    {
        const std::scoped_lock guard(lock);
        picks[ref->GetFormID()].horn = to;
    }
    gunfire::StartSound(to ? RE::TESForm::GetFormByID<RE::BGSSoundDescriptorForm>(to) : OwnHorn(*config), ref->Get3D());
}

// --- The R prompt -----------------------------------------------------------------------------------------
//
// FusionFramework's activate choices turn the rollover into "E) default, R) choice"; the vehicle menu is one provider,
// after quick trade's Trade (0).

std::string vehicleLabel, salvageLabel;

// A vehicle's prompt reads R) Vehicle; anything else's names its one entry that shows (R) Collect), or with several
// (a world wreck's Restore and Loot) reads R) Salvage.
std::string_view Label(RE::TESObjectREFR& ref)
{
    if (VehicleConfig(ref) || std::ranges::any_of(others, [&](const MenuEntry& other) { return other.vehicle && other.shown(ref); }))
        return vehicleLabel;
    std::string_view found;
    for (const auto& other : others)
        if (other.shown(ref)) {
            if (!found.empty()) return salvageLabel;
            found = other.label;
        }
    return found;
}

// On foot, not about to give a companion an order with E, at a vehicle (or a world wreck) with something in its menu.
bool Offers(RE::TESObjectREFR& ref)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player || player->DoGetSitSleepState() != RE::SIT_SLEEP_STATE::kNormal || player->actorDoingPlayerCommand.get()) return false;
    return HasMenu(ref);
}

std::string_view OfferChoice(RE::TESObjectREFR& picked, std::uint32_t listedChoices, RE::ObjectRefHandle& target)
{
    // Aimed at a wreck, the pick is its loot container; the R menu is still the wreck's.
    auto* ref = loot::WreckFor(&picked);
    // A perk's choice keeps its place except on our own loot container: a lock mod's "Lock" on every container hid Salvage.
    // The build terminals' menus are on E.
    if (!ref || (listedChoices != 0 && ref == &picked) || IsShipyard(*ref) || IsBay(*ref) || IsMooringTerminal(*ref) || DrivenByNpc(*ref) || !Offers(*ref)) return {};
    const auto label = Label(*ref);
    if (label.empty()) return {};
    // Logged once per new reference.
    static std::uint32_t lastOffered = 0;
    if (ref->GetFormID() != lastOffered) {
        lastOffered = ref->GetFormID();
        spdlog::info("vehicles: R prompt on {:08X} ({:08X})", lastOffered, ref->GetObjectReference() ? ref->GetObjectReference()->GetFormID() : 0);
    }
    target = ref->GetHandle();
    return label;
}

void Chosen(RE::TESObjectREFR& ref)
{
    // Not a vehicle, with one entry that runs at once (a pump's Collect): no menu.
    if (!VehicleConfig(ref) && Label(ref) != vehicleLabel)
        if (auto items = Entries(ref, nullptr); items.size() == 1 && items[0].chosen && !items[0].page) return items[0].chosen(ref);
    ShowMenu(ref);
}

// --- The trunk --------------------------------------------------------------------------------------------

using TransferFn = void (*)(RE::ContainerMenu*, std::uint32_t, std::uint32_t, bool);
TransferFn originalTransfer{};

// How many of the player's list entry `index` fit in the trunk.
std::uint32_t Fits(RE::ContainerMenu& menu, RE::TESObjectREFR& trunk, std::uint32_t index, std::uint32_t count, float capacity)
{
    const auto* entry = menu.GetInventoryItemByListIndex(false, index);
    const auto* inventory = RE::BGSInventoryInterface::GetSingleton();
    auto* item = entry && inventory ? const_cast<RE::BGSInventoryItem*>(inventory->RequestInventoryItem(entry->invHandle.id)) : nullptr;
    const auto total = item ? item->GetCount() : 0;
    // An entry the menu cannot name is let in rather than refused unweighed.
    if (!total) return count;
    // A stack with its own instance (a modded weapon or armour) weighs its own; plain ones all weigh the same, as the
    // engine's total says (survival's ammo weight included).
    const auto* stack = entry->stackIndex.empty() ? nullptr : item->GetStackByID(entry->stackIndex[0]);
    const auto* extra = stack ? stack->extra.get() : nullptr;
    const auto* instance = extra ? extra->GetByType<RE::ExtraInstanceData>() : nullptr;
    const float unit = instance && instance->data ? RE::TESWeightForm::GetFormWeight(item->object, instance->data.get())
                                                  : item->GetTotalWeight() / static_cast<float>(total);
    return TrunkFits(trunk.GetWeightInContainer(), unit, count, capacity);
}

// ContainerMenu::DoItemTransfer: the player's items go into a vehicle's trunk up to its weight.
void DoItemTransfer(RE::ContainerMenu* menu, std::uint32_t index, std::uint32_t count, bool fromContainer)
{
    const auto ref = menu && !fromContainer ? menu->containerRef.get() : RE::NiPointer<RE::TESObjectREFR>{};
    if (const auto* config = ref ? VehicleConfig(*ref) : nullptr; config && config->trunk > 0.0F) {
        const auto fits = Fits(*menu, *ref, index, count, config->trunk);
        if (fits < count) Notify(i18n::Text("The trunk is full.").c_str());
        if (fits == 0) return;
        count = fits;
    }
    originalTransfer(menu, index, count, fromContainer);
}

// --- Co-save ----------------------------------------------------------------------------------------------
//
// Per vehicle: its reference, paint, trailer paint and horn form ids, the drive layout (v2), then the name's length
// and bytes.

void Save(const F4SE::SerializationInterface* serial)
{
    const std::scoped_lock guard(lock);
    if (!serial->OpenRecord(kRecord, 2)) return;
    for (const auto& [id, chosen] : picks) {
        serial->WriteRecordData(std::array{id, chosen.paint, chosen.trailerPaint, chosen.horn, static_cast<std::uint32_t>(chosen.drive),
            static_cast<std::uint32_t>(chosen.name.size())});
        if (!chosen.name.empty()) serial->WriteRecordData(chosen.name.data(), static_cast<std::uint32_t>(chosen.name.size()));
    }
}

bool Load(const F4SE::SerializationInterface* serial, std::uint32_t type, std::uint32_t version, std::uint32_t length)
{
    if (type != kRecord) return false;
    if (version != 1 && version != 2) return true;
    const auto resolve = [serial](std::uint32_t id) { return id ? serial->ResolveFormID(id).value_or(0) : 0; };
    const auto paint = [&resolve](std::uint32_t id) {
        using fusionframework::forms::LookupFormID;
        const auto saved = resolve(id);
        const auto retired = std::ranges::find_if(kRetiredPaints, [saved](const RetiredPaint& old) { return saved && LookupFormID(old.local, old.plugin) == saved; });
        return retired == kRetiredPaints.end() ? saved : LookupFormID(retired->own, retired->ownPlugin);
    };
    const std::scoped_lock guard(lock);
    // v1 has no drive layout.
    const std::uint32_t fields = version == 1 ? 5 : 6, rowSize = fields * sizeof(std::uint32_t);
    std::array<std::uint32_t, 6> row{};
    for (std::uint32_t read = 0; read + rowSize <= length;) {
        if (serial->ReadRecordData(row.data(), rowSize) != rowSize) break;
        read += rowSize;
        if (version == 1) row[5] = std::exchange(row[4], 0);
        const std::uint32_t size = row[5];
        if (size > length - read) break;
        std::string name(size, '\0');
        if (size && serial->ReadRecordData(name.data(), size) != size) break;
        read += size;
        // A vehicle from a plugin no longer loaded is dropped; a paint or horn from one is its own again.
        const auto drive = row[4] < kDriveRow.size() ? static_cast<DriveLayout>(row[4]) : DriveLayout::kOwn;
        if (const auto ref = serial->ResolveFormID(row[0])) picks[*ref] = {paint(row[1]), paint(row[2]), resolve(row[3]), CleanName(name), drive};
    }
    return true;
}

// The co-save handlers may run off the main thread: the painted 3D is let go by the next Update.
void Revert()
{
    const std::scoped_lock guard(lock);
    picks.clear();
    reverted = true;
}
}

void Refuse(std::string why) { refusal = std::move(why); }

void AddMenuEntry(MenuEntry entry)
{
    if (entry.label.empty() || !entry.shown || !(entry.chosen || (entry.page && entry.take))) return;
    others.push_back(std::move(entry));
}

void Install()
{
    menu::Register({.pick = [](int entry) { fusionui::QueueGameTask([entry] { Pick(entry); }); },
        .change = [](int row, int value) { fusionui::QueueGameTask([row, value] { Change(row, value); }); },
        .rename = [](std::string name) { fusionui::QueueGameTask([name = std::move(name)] { Rename(name); }); },
        .take = [](int entry, int option) { fusionui::QueueGameTask([entry, option] { Take(entry, option); }); }});
    if (!fusionframework::hooks::Install(fusionframework::hooks::Hook{ids::ApplyMaterialSwap, reinterpret_cast<void*>(&SwapLands),
                                             reinterpret_cast<void**>(&originalApplySwap)},
            "vehicles: paints"))
        spdlog::error("vehicles: a paint changed in the menu can crash the game");
    vehicleLabel = i18n::Text("Vehicle");
    salvageLabel = i18n::Text("Salvage");
    if (!fusionframework::activatechoices::AddProvider(100, {&OfferChoice, &Chosen}))
        spdlog::error("vehicles: activate choice hooks failed; no R) Vehicle prompt");
    // CommonLib's ContainerMenu vtable (id 1098621: OG 0x2D86418, AE 0x25AC6C8); slot 0x15 DoItemTransfer on both.
    REL::Relocation<std::uintptr_t> container{RE::VTABLE::ContainerMenu[0]};
    WriteVfunc(container, 0x15, originalTransfer, &DoItemTransfer);
}

bool Reloading(const RE::TESObjectREFR& vehicle)
{
    return std::ranges::any_of(reloading, [&](const Reload& reload) { return reload.handle.get().get() == &vehicle; });
}

void BringBack(RE::TESObjectREFR& vehicle)
{
    const std::scoped_lock guard(lock);
    if (!Reloading(vehicle)) reloading.push_back({vehicle.GetHandle()});
}

void Update()
{
    const std::scoped_lock guard(lock);
    if (std::exchange(reverted, false)) {
        for (auto& [id, held] : painted)
            if (held.body.root) PaintHelmet(*held.body.root, 0);
        painted.clear();
        reloading.clear();
    }
    {
        const std::scoped_lock wornGuard(landingLock);
        std::erase_if(worn, [](const auto& entry) { return entry.second.root->refCount == 1; });
    }
    std::erase_if(reloading, [](Reload& reload) {
        const auto ref = reload.handle.get();
        if (!ref || ref->IsDeleted()) return true;
        if (!ref->Get3D()) {
            if (!reload.enabled) ref->Enable(false);
            reload.enabled = true;
            return false;
        }
        if (!reload.enabled) return false;
        Resettle(*ref);
        return true;
    });
    for (auto it = picks.begin(); it != picks.end();) {
        const auto id = it->first;
        auto* ref = RE::TESForm::GetFormByID<RE::TESObjectREFR>(id);
        // A deleted vehicle's choices go with it, before a new reference can get its form id; one that is not loaded
        // (not in the form table) keeps them.
        if (ref && ref->IsDeleted()) {
            painted.erase(id);
            it = picks.erase(it);
            continue;
        }
        const auto* config = ref ? VehicleConfig(*ref) : nullptr;
        if (!config) ref = nullptr;
        auto& held = painted[id];
        // A downed mount keeps its own skin while wrecks use separate hulk models.
        Dress(ref, held.body, ref && (!Wrecked(*ref) || HasCoats(*config)) ? it->second.paint : 0);
        Dress(ref && it->second.trailerPaint ? TrailerFor(*ref) : nullptr, held.trailer, it->second.trailerPaint);
        ++it;
    }
}

bool HasMenu(RE::TESObjectREFR& vehicle) { return !Entries(vehicle, VehicleConfig(vehicle)).empty(); }

void ShowMenu(RE::TESObjectREFR& vehicle)
{
    const auto* config = VehicleConfig(vehicle);
    auto items = Entries(vehicle, config);
    if (items.empty()) return;
    Picks current;
    {
        const std::scoped_lock guard(lock);
        if (const auto found = picks.find(vehicle.GetFormID()); found != picks.end()) current = found->second;
    }
    menu::View view;
    const char* own = vehicle.GetDisplayFullName();
    // A static wreck has no name of its own.
    view.ownName = own && *own ? i18n::Text(own) : config ? std::string() : i18n::Text("Wreck");
    if (const auto given = CustomName(vehicle); !given.empty() && current.name.empty()) view.ownName = given;
    view.name = current.name;
    view.look = settings::HudLook();
    for (auto& item : items) {
        if (item.page) item.entry.page = item.page(vehicle);
        view.entries.push_back(item.entry);
    }
    open = {vehicle.GetHandle(), std::move(items), {}};
    if (!config) {
        menu::Open(std::move(view));
        return;
    }
    if (HasCoats(*config)) {
        menu::Row r{i18n::Text("Coat")};
        for (const auto& coat : config->paints) r.values.push_back(i18n::Text(coat.name));
        r.index = static_cast<int>(PaintIndex(vehicle));
        view.rows.push_back(std::move(r));
        open.rows.push_back(Row::kCoat);
    } else if (config->sounds.contains("horn")) {
        menu::Row r{i18n::Text("Horn"), {i18n::Text("Default")}};
        for (std::size_t i = 1; i <= kHorns.size(); ++i) {
            r.values.push_back(i18n::Text(kHorns[i - 1].name));
            if (current.horn && HornId(i) == current.horn) r.index = static_cast<int>(i);
        }
        view.rows.push_back(std::move(r));
        open.rows.push_back(Row::kHorn);
    }
    if (DriveChoosable(*config)) {
        menu::Row r{i18n::Text("Drive")};
        r.values.push_back(i18n::Format("Default ({})", i18n::Text(LayoutName(OwnLayout(*config)))));
        for (std::size_t i = 1; i < kDriveRow.size(); ++i)
            r.values.push_back(DriveFuel(*config, static_cast<DriveLayout>(i)) > 1.0F ? i18n::Format("{} (more fuel)", i18n::Text(kDriveRow[i])) : i18n::Text(kDriveRow[i]));
        r.index = static_cast<int>(current.drive);
        view.rows.push_back(std::move(r));
        open.rows.push_back(Row::kDrive);
    }
    // Paint used to be a row here, and players look for it here still. With ModifyAnywhere, Modify is an entry of this menu.
    if (!HasCoats(*config) && config->paints.size() > 1 && !settings::ModifyAnywhere())
        view.rowsNote = i18n::Text("Paint is at a garage terminal, under Modify.");
    menu::Open(std::move(view));
}

namespace {
std::size_t IndexOf(const std::vector<Paint>& paints, std::uint32_t swapId)
{
    const auto found = std::ranges::find_if(paints, [&](const Paint& p) { return SwapId(p) == swapId; });
    return found == paints.end() ? 0 : static_cast<std::size_t>(found - paints.begin());
}

std::uint32_t Picked(const RE::TESObjectREFR& vehicle, std::uint32_t Picks::*paint)
{
    const std::scoped_lock guard(lock);
    const auto found = picks.find(vehicle.GetFormID());
    return found == picks.end() ? 0 : found->second.*paint;
}
}

std::size_t PaintIndex(const RE::TESObjectREFR& vehicle)
{
    const auto* config = VehicleConfig(vehicle);
    return config ? IndexOf(config->paints, Picked(vehicle, &Picks::paint)) : 0;
}

std::size_t TrailerPaintIndex(const RE::TESObjectREFR& vehicle)
{
    const auto* config = VehicleConfig(vehicle);
    return config && config->trailer ? IndexOf(config->trailer->vehicle.paints, Picked(vehicle, &Picks::trailerPaint)) : 0;
}

void PaintModel(RE::NiAVObject& model, const Paint& paint)
{
    const auto* swap = RE::TESForm::GetFormByID<RE::BGSMaterialSwap>(SwapId(paint));
    PaintHelmet(model, swap ? swap->GetFormID() : 0);
    // Not queued and no render passes cleared (SwapLands): a model never drawn has none.
    if (swap && originalApplySwap) originalApplySwap(&model, swap, std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), nullptr);
}

void SetPaint(RE::TESObjectREFR& vehicle, std::size_t index)
{
    const auto* config = VehicleConfig(vehicle);
    if (!config || index >= config->paints.size()) return;
    const auto to = SwapId(config->paints[index]);
    std::uint32_t from = 0;
    {
        const std::scoped_lock guard(lock);
        from = std::exchange(picks[vehicle.GetFormID()].paint, to);
    }
    Repaint(&vehicle, painted[vehicle.GetFormID()].body, from, to);
}

void SetTrailerPaint(RE::TESObjectREFR& vehicle, std::size_t index)
{
    const auto* config = VehicleConfig(vehicle);
    if (!config || !config->trailer || index >= config->trailer->vehicle.paints.size()) return;
    const auto to = SwapId(config->trailer->vehicle.paints[index]);
    std::uint32_t from = 0;
    {
        const std::scoped_lock guard(lock);
        from = std::exchange(picks[vehicle.GetFormID()].trailerPaint, to);
    }
    Repaint(TrailerFor(vehicle), painted[vehicle.GetFormID()].trailer, from, to);
}

std::string CustomName(const RE::TESObjectREFR& vehicle)
{
    {
        const std::scoped_lock guard(lock);
        const auto found = picks.find(vehicle.GetFormID());
        if (found != picks.end() && !found->second.name.empty()) return found->second.name;
    }
    const auto* config = VehicleConfig(vehicle);
    return config && !config->paints.empty() ? config->paints[PaintIndex(vehicle)].vehicleName : std::string{};
}

std::string DisplayName(const RE::TESObjectREFR& vehicle)
{
    // TESObjectREFR::GetDisplayFullName only reads (CommonLib declares it non-const).
    const char* own = const_cast<RE::TESObjectREFR&>(vehicle).GetDisplayFullName();
    return std::string(ShownName(CustomName(vehicle), own && *own ? i18n::Text(own) : std::string()));
}

RE::BGSSoundDescriptorForm* Horn(const RE::TESObjectREFR& vehicle)
{
    std::uint32_t horn = 0;
    {
        const std::scoped_lock guard(lock);
        if (const auto found = picks.find(vehicle.GetFormID()); found != picks.end()) horn = found->second.horn;
    }
    return horn ? RE::TESForm::GetFormByID<RE::BGSSoundDescriptorForm>(horn) : nullptr;
}

DriveLayout Drive(const RE::TESObjectREFR& vehicle)
{
    const std::scoped_lock guard(lock);
    const auto found = picks.find(vehicle.GetFormID());
    return found == picks.end() ? DriveLayout::kOwn : found->second.drive;
}

void OpenTrunk(RE::TESObjectREFR& vehicle)
{
    // A FURN reference has no inventory until it is given one.
    if (!vehicle.inventoryList) vehicle.CreateInventoryList(nullptr);
    using Fn = void (*)(RE::TESObjectREFR&, std::uint32_t, bool);
    static REL::Relocation<Fn> openMenu{ids::OpenContainerMenu};
    // Loot mode (the engine makes it steal on a vehicle someone else owns), with no opening animation to wait for.
    openMenu(vehicle, 0, false);
}

fusionframework::cosave::Handler CoSave() { return {.save = Save, .load = Load, .revert = Revert}; }

}
