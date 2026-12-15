#include "pch.h"

#include "Fire.h"

#include "FireRules.h"
#include "GameIDs.h"
#include "Garage.h"
#include "NiBasis.h"
#include "Vehicles.h"

#include "fusionframework/FormLookup.h"

#include <RE/N/NiUpdateData.h>

#include <mutex>
#include <optional>
#include <unordered_map>

namespace vehicles::fire {
namespace {
constexpr std::uint32_t kRecord = 'FIRE';
constexpr float kScanSeconds = 1.0F, kScanRadius = 20000.0F, kMoveEpsilon = 1.0F;

struct Entry {
    // The placed fire's FormID; 0 until it is placed (the vehicle's 3D was not loaded yet).
    std::uint32_t fire = 0;
    Burning state;
};

float share = kDefaultShare;
float scan = 0;
std::unordered_map<std::uint32_t, Entry> burning;
// The co-save handler may run off the main thread.
std::mutex lock;

// Vanilla's placed fires, each looping its own crackle: FXFireSmall01 (FXFireSmallLPM), FXFireMed01 (FXFireMediumLPM).
RE::TESBoundObject* FireOf(bool small)
{
    static auto* const smallFire = fusionframework::forms::LookupForm<RE::TESBoundObject>(0x1DA027, "Fallout4.esm");
    static auto* const mediumFire = fusionframework::forms::LookupForm<RE::TESBoundObject>(0x1DA025, "Fallout4.esm");
    return small ? smallFire : mediumFire;
}

Box BoundsOf(const RE::TESBoundObject& base)
{
    const auto corner = [](const RE::NiNPShortPoint3& p) { return Vec3{float(p.x), float(p.y), float(p.z)}; };
    return {corner(base.boundData.boundMin), corner(base.boundData.boundMax)};
}

RE::TESObjectREFR* Lookup(std::uint32_t id) { return id ? RE::TESForm::GetFormByID<RE::TESObjectREFR>(id) : nullptr; }

// The fire's seat on the vehicle's 3D as it is now: driven, pushed or tipped over alike. None while it is not loaded.
std::optional<Vec3> SeatInWorld(RE::TESObjectREFR& vehicle, const Box& box)
{
    auto* root = vehicle.Get3D();
    if (!root) return std::nullopt;
    return ToVec(root->world.translate) + FromNi(root->world.rotate).Apply(SeatOf(box) * root->world.scale);
}

std::uint32_t Light(RE::TESObjectREFR& vehicle, const Box& box, Vec3 at)
{
    const auto size = SizeFor(box);
    auto* base = FireOf(size.small);
    auto* cell = vehicle.GetParentCell();
    auto* data = RE::TESDataHandler::GetSingleton();
    if (!base || !cell || !data) return 0;
    RE::NEW_REFR_DATA create;
    create.location = ToNi(at);
    create.object = base;
    if (cell->IsInterior()) create.interior = cell;
    else create.world = cell->worldSpace;
    const auto placed = data->CreateReferenceAtLocation(create).get();
    if (!placed) return 0;
    placed->SetScale(size.scale);
    spdlog::info("vehicles: {:08X} is burning ({} fire x{:.2f})", vehicle.GetFormID(), size.small ? "small" : "medium", size.scale);
    return placed->GetFormID();
}

void PutOut(std::uint32_t fire)
{
    if (auto* ref = Lookup(fire)) {
        ref->Disable();
        ref->SetDelete(true);
    }
}

// Moves the fire to its seat, into the vehicle's cell when the vehicle has driven out of the fire's.
void Follow(RE::TESObjectREFR& fire, RE::TESObjectREFR& vehicle, Vec3 at)
{
    if ((ToVec(fire.data.location) - at).Length() < kMoveEpsilon) return;
    fire.SetLocationOnReference(ToNi(at));
    if (auto* node = fire.Get3D()) {
        node->local.translate = ToNi(at);
        RE::NiUpdateData update;
        node->Update(update);
    }
    if (fire.GetParentCell() != vehicle.GetParentCell()) {
        static REL::Relocation<void (*)(RE::TESObjectREFR*)> updateParentCell{ids::UpdateParentCell};
        updateParentCell(&fire);
    }
}

void Save(const F4SE::SerializationInterface* serial)
{
    const std::scoped_lock guard(lock);
    if (!serial->OpenRecord(kRecord, 1)) return;
    for (const auto& [vehicle, entry] : burning) {
        serial->WriteRecordData(vehicle);
        serial->WriteRecordData(entry.fire);
    }
}

bool Load(const F4SE::SerializationInterface* serial, std::uint32_t type, std::uint32_t version, std::uint32_t length)
{
    if (type != kRecord) return false;
    const std::scoped_lock guard(lock);
    if (version != 1) return true;
    std::uint32_t vehicle = 0, fire = 0;
    for (std::uint32_t read = 0; read + 8 <= length; read += 8) {
        if (serial->ReadRecordData(vehicle) != 4 || serial->ReadRecordData(fire) != 4) break;
        // A vehicle from a plugin no longer loaded is dropped; a fire that did not resolve is lit again.
        if (const auto resolved = serial->ResolveFormID(vehicle)) burning[*resolved] = {serial->ResolveFormID(fire).value_or(0), {}};
    }
    return true;
}

void Revert()
{
    const std::scoped_lock guard(lock);
    burning.clear();
}
}

void SetShare(float value)
{
    const std::scoped_lock guard(lock);
    share = std::clamp(value, 0.0F, 1.0F);
}

fusionframework::cosave::Handler CoSave() { return {.save = Save, .load = Load, .revert = Revert}; }

void Frame(RE::PlayerCharacter& player, float delta)
{
    const std::scoped_lock guard(lock);
    if (share > 0.0F && (scan -= delta) <= 0.0F) {
        scan = kScanSeconds;
        if (auto* tes = RE::TES::GetSingleton()) {
            tes->ForEachReferenceInRange(player.data.location, kScanRadius, [&](RE::TESObjectREFR* ref) {
                if (ref && !ref->IsDisabled() && !burning.contains(ref->GetFormID()) && Ignites(share, Condition(*ref)))
                    burning.emplace(ref->GetFormID(), Entry{});
                return RE::BSContainer::ForEachResult::kContinue;
            });
        }
    }
    for (auto it = burning.begin(); it != burning.end();) {
        auto* vehicle = Lookup(it->first);
        // A repaint's reload disables the vehicle for a frame or two: its fire stays.
        const bool gone = !vehicle || vehicle->IsDeleted() || (vehicle->IsDisabled() && !garage::Reloading(*vehicle));
        if (gone || !KeepsBurning(it->second.state, share, Condition(*vehicle), delta)) {
            PutOut(it->second.fire);
            it = burning.erase(it);
            continue;
        }
        auto* base = vehicle->GetObjectReference();
        // A mech's wreck is on its knees, its back where a standing one has its thighs: the fire is on that.
        const auto* config = Wrecked(*vehicle) ? VehicleConfig(*vehicle) : nullptr;
        if (config && config->mech && config->wreck)
            if (auto* lying = fusionframework::forms::LookupForm<RE::TESBoundObject>(config->wreck->local, config->wreck->plugin)) base = lying;
        const Box box = base ? BoundsOf(*base) : Box{};
        if (const auto at = base ? SeatInWorld(*vehicle, box) : std::nullopt) {
            auto* fire = Lookup(it->second.fire);
            if (!fire || fire->IsDeleted()) it->second.fire = Light(*vehicle, box, *at);
            else Follow(*fire, *vehicle, *at);
        }
        ++it;
    }
}
}
