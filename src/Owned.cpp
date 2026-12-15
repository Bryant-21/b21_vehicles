#include "pch.h"

#include "Owned.h"

#include "HealthBar.h"
#include "UiText.h"
#include "Garage.h"
#include "RepairRules.h"
#include "Settings.h"
#include "Vehicles.h"

#include "fusionhud/Provider.h"

#include <format>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace vehicles::owned {
namespace {
constexpr std::uint32_t kRecord = 'OWND';
constexpr float kRefreshSeconds = 0.25F;
constexpr float kMapSeconds = 2.0F;
// Fusion HUD's compass and the full-screen map draw it in their style's art.
const char* IconOf(const RE::TESObjectREFR& vehicle)
{
    const auto* config = VehicleConfig(vehicle);
    return config ? MarkerIcon(*config) : "fo4_Car";
}

// FusionMap's public marker message (the wire contract of its DynamicMarkers.h, copied here).
namespace map {
constexpr std::uint32_t kMessage = 0x42324D4BU;
constexpr std::uint32_t kRegister = 0, kClear = 1;
struct Message {
    std::uint32_t magic = kMessage, version = 1, size = sizeof(Message), op = kRegister, worldspaceFormID = 0;
    float x = 0, y = 0, z = 0;
    char id[64]{}, label[96]{}, icon[64]{};
};
static_assert(sizeof(Message) == 256);
}

struct Point {
    double x, y, z;
    std::string label;
    const char* icon;
};

repair::Owners owners;
// Main thread writes, the co-save and the UI thread read.
std::mutex lock;
std::vector<Point> points;
float refresh = 0;
// Main thread: each owned vehicle's map marker as last sent.
std::unordered_map<std::uint32_t, repair::MapMark> mapped;
// Set by the co-save's revert (under `lock`): `mapped` belongs to the game that was.
bool reverted = false;
float mapRefresh = 0;

// The map keeps its markers in its own co-save: a plugin's vehicle is named by plugin and local id, so after a
// load-order change its marker moves instead of a second one appearing.
std::string MarkerId(RE::TESObjectREFR& vehicle)
{
    if (const auto* file = vehicle.GetFile(0)) return std::format("b21veh.{:06X}.{}", vehicle.GetLocalFormID(), file->GetFilename());
    return std::format("b21veh.{:08X}", vehicle.GetFormID());
}

void SendToMap(std::uint32_t op, const std::string& id, const repair::MapMark& mark, const char* icon = "")
{
    map::Message message{.op = op, .worldspaceFormID = mark.world, .x = mark.x, .y = mark.y, .z = mark.z};
    id.copy(message.id, sizeof(message.id) - 1);
    mark.label.copy(message.label, sizeof(message.label) - 1);
    std::string_view(icon).copy(message.icon, sizeof(message.icon) - 1);
    // False without the map: nothing to mark.
    F4SE::GetMessagingInterface()->Dispatch(map::kMessage, &message, sizeof(message), "FusionMap");
}

// Every owned vehicle in a worldspace, wherever it is, on the full-screen map; one in an interior or gone is taken off,
// and so is the ship carrying the home aboard, which its own map marker marks. An unloaded temporary reference is out of
// the form table but has not moved, so its marker stays.
void UpdateMap(const std::vector<std::uint32_t>& ids)
{
    for (const auto id : ids) {
        auto* ref = RE::TESForm::GetFormByID<RE::TESObjectREFR>(id);
        if (!ref) continue;
        auto* cell = ref->IsDeleted() || ref->IsDisabled() || CarriesHome(*ref) ? nullptr : ref->GetParentCell();
        auto* world = cell && !cell->IsInterior() ? cell->worldSpace : nullptr;
        if (!world) {
            if (mapped.erase(id)) SendToMap(map::kClear, MarkerId(*ref), {});
            continue;
        }
        const auto& at = ref->data.location;
        const repair::MapMark now{world->GetFormID(), at.x, at.y, at.z, garage::DisplayName(*ref)};
        const auto sent = mapped.find(id);
        if (!repair::MapStale(sent == mapped.end() ? nullptr : &sent->second, now)) continue;
        SendToMap(map::kRegister, MarkerId(*ref), now, IconOf(*ref));
        mapped[id] = now;
    }
}

// A temporary reference (a console spawn, one a plugin placed) leaves memory with its cell, where nothing can find or move
// it. The engine's own promotion keeps it, as it does a linked reference, and is saved with it; the base as its owner, since
// SetLinkedRef takes back one owned by the reference itself.
void Keep(RE::TESObjectREFR& vehicle)
{
    constexpr std::uint32_t kPersistent = 1U << 10;
    auto* manager = (vehicle.GetFormFlags() & kPersistent) ? nullptr : RE::BGSDynamicPersistenceManager::GetSingleton();
    if (manager && manager->PromoteReference(&vehicle, vehicle.GetObjectReference())) spdlog::info("vehicles: {:08X} stays in memory", vehicle.GetFormID());
}

void Save(const F4SE::SerializationInterface* serial)
{
    const std::scoped_lock guard(lock);
    if (!serial->OpenRecord(kRecord, 1)) return;
    for (const auto id : owners.ids) serial->WriteRecordData(id);
}

bool Load(const F4SE::SerializationInterface* serial, std::uint32_t type, std::uint32_t version, std::uint32_t length)
{
    if (type != kRecord) return false;
    if (version != 1) return true;
    const std::scoped_lock guard(lock);
    std::uint32_t id = 0;
    for (std::uint32_t read = 0; read + 4 <= length; read += 4) {
        if (serial->ReadRecordData(id) != 4) break;
        // A vehicle from a plugin no longer loaded is dropped.
        if (const auto resolved = serial->ResolveFormID(id)) owners.ids.insert(*resolved);
    }
    return true;
}

void Revert()
{
    const std::scoped_lock guard(lock);
    owners.ids.clear();
    points.clear();
    // The map restores its own markers with the save; each is sent again once.
    reverted = true;
}

// Same worldspace (exterior) or the same interior cell: the compass has no way to point elsewhere.
bool SameSpace(const RE::TESObjectCELL& a, const RE::TESObjectCELL& b)
{
    return a.IsInterior() || b.IsInterior() ? &a == &b : a.worldSpace == b.worldSpace;
}
}

fusionframework::cosave::Handler CoSave() { return {.save = Save, .load = Load, .revert = Revert}; }

void Register()
{
    const auto* host = fusionhud::FindHost();
    if (!host) {
        spdlog::info("vehicles: Fusion HUD is not loaded; owned vehicles are not marked on the compass");
        return;
    }
    FUSIONHUD_Provider provider{};
    provider.size = sizeof(provider);
    provider.name = "B21_Vehicles";
    provider.actor = &healthbar::Answer;
    provider.compassMarkers = [](void*, FUSIONHUD_CompassPointSink* sink) {
        if (!sink || !sink->add) return;
        const std::scoped_lock guard(lock);
        for (const auto& at : points) {
            const FUSIONHUD_CompassPoint point{sizeof(point), at.x, at.y, at.z, at.icon, at.label.c_str()};
            sink->add(sink->host, &point);
        }
    };
    if (host->registerProvider(&provider)) spdlog::info("vehicles: owned vehicles go on Fusion HUD's compass");
    else spdlog::error("vehicles: Fusion HUD refused the B21_Vehicles provider; owned vehicles are not on the compass");
}

void Drive(const RE::TESObjectREFR& vehicle)
{
    bool first = false;
    {
        const std::scoped_lock guard(lock);
        first = owners.Drive(vehicle.GetFormID());
    }
    if (!first) return;
    spdlog::info("vehicles: {:08X} is the player's now", vehicle.GetFormID());
    RE::SendHUDMessage::ShowHUDMessage(i18n::Text("This vehicle is yours now: it shows on your compass and map.").c_str(), nullptr, true, true);
}

bool Owns(const RE::TESObjectREFR& vehicle)
{
    const std::scoped_lock guard(lock);
    return owners.Owns(vehicle.GetFormID());
}

void Forget(RE::TESObjectREFR& vehicle)
{
    {
        const std::scoped_lock guard(lock);
        owners.ids.erase(vehicle.GetFormID());
    }
    if (mapped.erase(vehicle.GetFormID())) SendToMap(map::kClear, MarkerId(vehicle), {});
    refresh = 0;
}

std::vector<std::uint32_t> Ids()
{
    const std::scoped_lock guard(lock);
    return {owners.ids.begin(), owners.ids.end()};
}

std::size_t OutOfReach()
{
    return static_cast<std::size_t>(std::ranges::count_if(Ids(), [](std::uint32_t id) { return !RE::TESForm::GetFormByID(id); }));
}

void Update(RE::PlayerCharacter& player, const RE::TESObjectREFR* driving, float delta)
{
    const bool compass = (refresh -= delta) <= 0, map = (mapRefresh -= delta) <= 0;
    std::vector<std::uint32_t> ids;
    {
        const std::scoped_lock guard(lock);
        if (std::exchange(reverted, false)) mapped.clear();
        if (!compass && !map) return;
        ids.assign(owners.ids.begin(), owners.ids.end());
    }
    if (map) {
        mapRefresh = kMapSeconds;
        UpdateMap(ids);
    }
    if (!compass) return;
    refresh = kRefreshSeconds;
    std::vector<Point> now;
    auto* here = player.GetParentCell();
    for (const auto id : ids) {
        // An unloaded temporary reference may be out of the form table for now: it shows again once loaded.
        auto* ref = RE::TESForm::GetFormByID<RE::TESObjectREFR>(id);
        // A deleted one is let go before a new reference can get its form id, and with it the marker.
        if (ref && ref->IsDeleted()) {
            Forget(*ref);
            continue;
        }
        if (ref) Keep(*ref);
        auto* cell = ref && !ref->IsDisabled() ? ref->GetParentCell() : nullptr;
        if (!cell || !here || !SameSpace(*cell, *here)) continue;
        const auto& at = ref->data.location;
        const float distance = (at - player.data.location).Length();
        if (repair::OnCompass(true, ref == driving, distance)) now.push_back({at.x, at.y, at.z, garage::DisplayName(*ref), IconOf(*ref)});
    }
    const std::scoped_lock guard(lock);
    points = std::move(now);
}
}
