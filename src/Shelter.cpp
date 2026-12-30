#include "pch.h"

#include "Shelter.h"
#include "GameIDs.h"
#include "VehicleRules.h"

#include "fusionframework/FormLookup.h"

#include <atomic>
#include <chrono>
#include <mutex>

namespace vehicles::shelter {
namespace {
constexpr std::uint32_t kRecord = 'HEAT';
constexpr auto kWinter = "Nuclear Winter.esp";

std::atomic<bool> sheltered{false};
// Nuclear Winter's Winter_LOSBox and Winter_HeatMarker; none without it.
const RE::TESForm* losBox = nullptr;
RE::TESBoundObject* heatMarker = nullptr;
// The heat marker placed for the Heater. The co-save handler may run off the main thread.
std::uint32_t marker = 0;
std::mutex lock;

// Nuclear Winter's DetectInteriors casts a hitscan spell each second from 200 units over the player's origin at its
// LOS box 8000 units up: the box's OnHit is open sky. A cab's roof is under that start, so in an enclosed vehicle
// the hit on the box never reaches the Papyrus handler, and its check finds cover.
using ScriptHitFn = RE::BSEventNotifyControl (*)(RE::BSTEventSink<RE::TESHitEvent>*, const RE::TESHitEvent&, RE::BSTEventSource<RE::TESHitEvent>*);
ScriptHitFn originalScriptHit = nullptr;

RE::BSEventNotifyControl ScriptHit(RE::BSTEventSink<RE::TESHitEvent>* sink, const RE::TESHitEvent& hit, RE::BSTEventSource<RE::TESHitEvent>* source)
{
    if (sheltered.load(std::memory_order_relaxed) && hit.target && hit.target->GetObjectReference() == losBox) return RE::BSEventNotifyControl::kContinue;
    return originalScriptHit(sink, hit, source);
}

std::atomic<float> spared{0.5F};
// The player's rads as last seen sheltered; below zero, not sheltered.
std::atomic<float> lastRads{-1.0F};
// Eaten or drunk rads are the player's own doing, not the weather's: a rise this soon after the player uses an ALCH is
// left alone. shortcut: a storm's rads in that second are not spared either; hook the ingestion path if that matters.
constexpr auto kIngestWindow = std::chrono::seconds(1);
std::atomic<std::chrono::steady_clock::rep> ateAt{0};

struct Ingested : RE::BSTEventSink<RE::TESEquipEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::TESEquipEvent& e, RE::BSTEventSource<RE::TESEquipEvent>*) override
    {
        if (e.actor && e.actor.get() == RE::PlayerCharacter::GetSingleton()) {
            if (const auto* item = RE::TESForm::GetFormByID(e.baseObject); item && item->Is(RE::ENUM_FORM_ID::kALCH))
                ateAt.store(std::chrono::steady_clock::now().time_since_epoch().count(), std::memory_order_relaxed);
        }
        return RE::BSEventNotifyControl::kContinue;
    }
} ingested;

bool JustAte()
{
    const auto at = std::chrono::steady_clock::time_point(std::chrono::steady_clock::duration(ateAt.load(std::memory_order_relaxed)));
    return std::chrono::steady_clock::now() - at < kIngestWindow;
}

// Whatever the rads came from outside (a storm's thunderclap, the Glowing Sea's constant effect, the ground), the shelter
// hands back its share of each rise. Rads is a damage-is-positive value: its damage modifier is what exposure adds to.
void SpareRadiation(RE::PlayerCharacter& player, bool shelter)
{
    auto* rads = RE::ActorValue::GetSingleton()->rads;
    if (!shelter || !rads) {
        lastRads = -1.0F;
        return;
    }
    float now = player.GetActorValue(*rads);
    if (const float last = lastRads; last >= 0.0F && now > last && !JustAte()) {
        player.ModActorValue(RE::ACTOR_VALUE_MODIFIER::kDamage, *rads, -(now - last) * spared.load(std::memory_order_relaxed));
        now = player.GetActorValue(*rads);
    }
    lastRads = now;
}

std::uint32_t Place(RE::PlayerCharacter& player)
{
    auto* cell = player.GetParentCell();
    auto* data = RE::TESDataHandler::GetSingleton();
    if (!cell || !data) return 0;
    RE::NEW_REFR_DATA create;
    create.location = player.data.location;
    create.object = heatMarker;
    if (cell->IsInterior()) create.interior = cell;
    else create.world = cell->worldSpace;
    const auto placed = data->CreateReferenceAtLocation(create).get();
    return placed ? placed->GetFormID() : 0;
}

void Follow(RE::TESObjectREFR& placed, RE::PlayerCharacter& player)
{
    placed.SetLocationOnReference(player.data.location);
    if (placed.GetParentCell() != player.GetParentCell()) {
        static REL::Relocation<void (*)(RE::TESObjectREFR*)> updateParentCell{ids::UpdateParentCell};
        updateParentCell(&placed);
    }
}

void Save(const F4SE::SerializationInterface* serial)
{
    const std::scoped_lock guard(lock);
    if (marker && serial->OpenRecord(kRecord, 1)) serial->WriteRecordData(marker);
}

bool Load(const F4SE::SerializationInterface* serial, std::uint32_t type, std::uint32_t version, std::uint32_t length)
{
    if (type != kRecord) return false;
    const std::scoped_lock guard(lock);
    std::uint32_t id = 0;
    // The next frame takes it up again, or removes it.
    if (version == 1 && length == sizeof(id) && serial->ReadRecordData(id) == 4) marker = serial->ResolveFormID(id).value_or(0);
    return true;
}

void Revert()
{
    const std::scoped_lock guard(lock);
    marker = 0;
    lastRads = -1.0F;
}
}

void Install()
{
    if (auto* source = RE::TESEquipEvent::GetEventSource()) source->RegisterSink(&ingested);
    losBox = fusionframework::forms::LookupForm(0x01693A, kWinter);
    heatMarker = fusionframework::forms::LookupForm<RE::TESBoundObject>(0x0133D8, kWinter);
    if (!losBox) return;
    REL::Relocation<std::uintptr_t> handler{RE::VTABLE::GameScript__CombatEventHandler[0]};
    WriteVfunc(handler, 1, originalScriptHit, &ScriptHit);
    spdlog::info("vehicles: Nuclear Winter is loaded: enclosed vehicles are its shelter{}", heatMarker ? ", the Heater its heat source" : "");
}

void SetRadiation(float share) { spared.store(std::clamp(share, 0.0F, 1.0F), std::memory_order_relaxed); }

fusionframework::cosave::Handler CoSave() { return {.save = Save, .load = Load, .revert = Revert}; }

bool Heats(const Config& config) { return heatMarker && config.heater; }

void Frame(RE::PlayerCharacter& player, RE::TESObjectREFR* seated, const Config* config, bool engineRunning)
{
    const bool shelter = seated && config && config->enclosed;
    sheltered.store(shelter, std::memory_order_relaxed);
    SpareRadiation(player, shelter);
    const bool heating = seated && config && Heats(*config) && engineRunning;
    const std::scoped_lock guard(lock);
    auto* placed = marker ? RE::TESForm::GetFormByID<RE::TESObjectREFR>(marker) : nullptr;
    // Never another reference that came to have its id.
    if (placed && (placed->IsDeleted() || !heatMarker || placed->GetObjectReference() != heatMarker)) placed = nullptr;
    if (!heating) {
        if (placed) {
            placed->Disable();
            placed->SetDelete(true);
        }
        marker = 0;
    } else if (placed) Follow(*placed, player);
    else marker = Place(player);
}
}
