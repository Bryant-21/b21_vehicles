#include "pch.h"

#include "Loot.h"
#include "UiText.h"
#include "GameIDs.h"
#include "Garage.h"
#include "Repair.h"
#include "Vehicles.h"

#include "fusionframework/FormLookup.h"

#include <map>
#include <mutex>

namespace vehicles::loot {
namespace {
constexpr std::uint32_t kRecord = 'LOOT';
// B21_Veh_WreckLoot: a hidden container whose leveled lists are LootRules.h's odds; a catalog's `wreck_loot` names
// another (the tank's and APC's B21_Veh_WreckLootMilitary).
constexpr std::uint32_t kContainer = 0x000940;

// Each searched wreck's container. Main thread writes, the co-save reads.
std::mutex lock;
std::map<std::uint32_t, std::uint32_t> containers;
bool enabled = true;

bool Shown(RE::TESObjectREFR& wreck) { return Lootable(wreck); }

// The wreck's container: placed (and so filled by the engine, once) the first time it is aimed at or searched,
// persistent so it keeps what is left in the save.
RE::TESObjectREFR* ContainerFor(RE::TESObjectREFR& wreck)
{
    {
        const std::scoped_lock guard(lock);
        if (const auto found = containers.find(wreck.GetFormID()); found != containers.end())
            if (auto* ref = RE::TESForm::GetFormByID<RE::TESObjectREFR>(found->second); ref && !ref->IsDeleted()) return ref;
    }
    const auto* vehicle = repair::Wreck(wreck);
    const auto* config = vehicle ? VehicleConfig(*vehicle) : nullptr;
    const auto key = config && config->wreckLoot ? *config->wreckLoot : FormKey{"B21_Vehicles.esp", kContainer};
    auto* base = fusionframework::forms::LookupForm<RE::TESBoundObject>(key.local, key.plugin);
    auto* data = RE::TESDataHandler::GetSingleton();
    auto* cell = wreck.GetParentCell();
    if (!base || !data || !cell) return nullptr;
    RE::NEW_REFR_DATA create;
    create.location = wreck.data.location;
    create.direction = {0.0F, 0.0F, wreck.data.angle.z};
    create.object = base;
    if (cell->IsInterior()) create.interior = cell;
    else create.world = cell->worldSpace;
    create.forcePersist = true;
    const auto placed = data->CreateReferenceAtLocation(create).get();
    if (!placed) return nullptr;
    const std::scoped_lock guard(lock);
    containers[wreck.GetFormID()] = placed->GetFormID();
    spdlog::info("vehicles: wreck {:08X} gets loot container {:08X}", wreck.GetFormID(), placed->GetFormID());
    return placed.get();
}

void Open(RE::TESObjectREFR& wreck)
{
    if (!Shown(wreck)) return;
    auto* container = ContainerFor(wreck);
    if (!container) {
        RE::SendHUDMessage::ShowHUDMessage(i18n::Text("The wreck could not be searched.").c_str(), nullptr, true, true);
        return;
    }
    using Fn = void (*)(RE::TESObjectREFR&, std::uint32_t, bool);
    static REL::Relocation<Fn> openMenu{ids::OpenContainerMenu};
    openMenu(*container, 0, false);
}

void Save(const F4SE::SerializationInterface* serial)
{
    const std::scoped_lock guard(lock);
    if (!serial->OpenRecord(kRecord, 1)) return;
    for (const auto& [wreck, container] : containers) {
        serial->WriteRecordData(wreck);
        serial->WriteRecordData(container);
    }
}

bool Load(const F4SE::SerializationInterface* serial, std::uint32_t type, std::uint32_t version, std::uint32_t length)
{
    if (type != kRecord) return false;
    if (version != 1) return true;
    const std::scoped_lock guard(lock);
    std::uint32_t wreck = 0, container = 0;
    for (std::uint32_t read = 0; read + 8 <= length; read += 8) {
        if (serial->ReadRecordData(wreck) != 4 || serial->ReadRecordData(container) != 4) break;
        const auto w = serial->ResolveFormID(wreck), c = serial->ResolveFormID(container);
        if (w && c) containers[*w] = *c;
    }
    return true;
}

void Revert()
{
    const std::scoped_lock guard(lock);
    containers.clear();
}
}

void SetEnabled(bool on) { enabled = on; }

bool Lootable(RE::TESObjectREFR& wreck) { return enabled && repair::Wreck(wreck); }

RE::TESObjectREFR* Pick(RE::TESObjectREFR* ref)
{
    if (!ref || !Shown(*ref)) return ref;
    auto* container = ContainerFor(*ref);
    return container ? container : ref;
}

RE::TESObjectREFR* WreckFor(RE::TESObjectREFR* ref)
{
    if (!ref) return ref;
    const auto id = ref->GetFormID();
    const std::scoped_lock guard(lock);
    for (const auto& [wreck, container] : containers)
        if (container == id) return RE::TESForm::GetFormByID<RE::TESObjectREFR>(wreck);
    return ref;
}

void Restored(const RE::TESObjectREFR& wreck)
{
    std::uint32_t container = 0;
    {
        const std::scoped_lock guard(lock);
        const auto found = containers.find(wreck.GetFormID());
        if (found == containers.end()) return;
        container = found->second;
        containers.erase(found);
    }
    if (auto* ref = RE::TESForm::GetFormByID<RE::TESObjectREFR>(container)) {
        ref->Disable();
        ref->SetDelete(true);
    }
}

fusionframework::cosave::Handler CoSave() { return {.save = Save, .load = Load, .revert = Revert}; }

void Register() { garage::AddMenuEntry({.label = i18n::Text("Loot"), .shown = &Shown, .chosen = &Open}); }
}
