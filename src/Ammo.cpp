#include "pch.h"

#include "Ammo.h"
#include "UiText.h"
#include "AmmoRules.h"
#include "Gunfire.h"
#include "Supplies.h"

#include "fusionframework/FormLookup.h"

#include <map>
#include <mutex>
#include <unordered_map>

namespace vehicles::ammo {
namespace {
constexpr std::uint32_t kRecord = 'AMMO';

bool enabled = true;
bool shells = true;
constexpr std::uint32_t kShellsChanceNone = 0xF9B, kShellList = 0xF99;
// LLI_Vendor_Ammo_WeaponStore: the ammo of the dedicated weapon vendors (Arturo, KL-E-0, Cricket, Far Harbor's and
// Nuka-World's), restocked UseAll. The odds of each calibre are the shell list's own.
constexpr std::uint32_t kVendorWeaponAmmo = 0x1FE31D;
// (vehicle reference, weapon, slot) -> rounds in its magazine. No entry: it was never loaded.
std::map<decltype(MagazineKey(0, 0, 0)), std::int32_t> magazines;
// The co-save handler may run off the main thread.
std::mutex lock;
// Ammo types the player was told they have none of; a reload clears it.
std::unordered_map<const RE::TESAmmo*, bool> toldEmpty;

void Keep(const RE::TESObjectREFR& vehicle, const RE::TESObjectWEAP& weapon, std::uint32_t slot, int rounds)
{
    const std::scoped_lock guard(lock);
    magazines[MagazineKey(vehicle.GetFormID(), weapon.GetFormID(), slot)] = rounds;
}

void Save(const F4SE::SerializationInterface* serial)
{
    const std::scoped_lock guard(lock);
    if (!serial->OpenRecord(kRecord, 2)) return;
    for (const auto& [key, rounds] : magazines) {
        serial->WriteRecordData(std::get<0>(key));
        serial->WriteRecordData(std::get<1>(key));
        serial->WriteRecordData(std::get<2>(key));
        serial->WriteRecordData(rounds);
    }
}

bool Load(const F4SE::SerializationInterface* serial, std::uint32_t type, std::uint32_t version, std::uint32_t length)
{
    if (type != kRecord) return false;
    if (version != 1 && version != 2) return true;
    const std::scoped_lock guard(lock);
    const std::uint32_t size = version == 1 ? 12 : 16;
    std::uint32_t vehicle = 0, weapon = 0, slot = kV1Slot;
    std::int32_t rounds = 0;
    for (std::uint32_t read = 0; read + size <= length; read += size) {
        if (serial->ReadRecordData(vehicle) != 4 || serial->ReadRecordData(weapon) != 4 || (version == 2 && serial->ReadRecordData(slot) != 4)
            || serial->ReadRecordData(rounds) != 4)
            break;
        // A vehicle or weapon from a plugin no longer loaded is dropped.
        const auto v = serial->ResolveFormID(vehicle), w = serial->ResolveFormID(weapon);
        if (v && w && rounds >= 0) magazines[MagazineKey(*v, *w, slot)] = rounds;
    }
    return true;
}

void Revert()
{
    const std::scoped_lock guard(lock);
    magazines.clear();
}
}

void SetEnabled(bool on) { enabled = on; }

void SetShells(bool on)
{
    shells = on;
    if (auto* none = fusionframework::forms::LookupForm<RE::TESGlobal>(kShellsChanceNone, "B21_Vehicles.esp")) none->value = on ? 0.0F : 100.0F;
}

bool Shells() { return shells; }

void StockVendors()
{
    auto* vendors = fusionframework::forms::LookupForm<RE::TESLevItem>(kVendorWeaponAmmo, "Fallout4.esm");
    auto* shells = fusionframework::forms::LookupForm<RE::TESLevItem>(kShellList, "B21_Vehicles.esp");
    if (!vendors || !shells) {
        spdlog::error("vehicles: no LLI_Vendor_Ammo_WeaponStore or B21_Veh_LL_TankShells; no vendor sells them");
        return;
    }
    vendors->AddLeveledObject(1, 1, 0, shells, nullptr);
}
bool Enabled() { return enabled; }

fusionframework::cosave::Handler CoSave() { return {.save = Save, .load = Load, .revert = Revert}; }

void Prune()
{
    const std::scoped_lock guard(lock);
    // One not loaded may be out of the form table for now: only a deleted one counts.
    std::erase_if(magazines, [](const auto& entry) {
        auto* ref = RE::TESForm::GetFormByID<RE::TESObjectREFR>(std::get<0>(entry.first));
        return ref && ref->IsDeleted();
    });
}

int Reserve(const RE::TESObjectREFR& vehicle, const RE::TESAmmo& ammo) { return supplies::Held(vehicle, ammo); }

void Restore(const RE::TESObjectREFR& vehicle, const RE::TESObjectWEAP& weapon, std::uint32_t slot, const Weapon& config, PowerMeter& meter)
{
    const std::scoped_lock guard(lock);
    const auto found = magazines.find(MagazineKey(vehicle.GetFormID(), weapon.GetFormID(), slot));
    meter.charge = ChargeFor(found == magazines.end() ? 0 : found->second, Capacity(config));
    meter.barrels.clear();
}

int TakeOut(const RE::TESObjectREFR& vehicle, const RE::TESObjectWEAP& weapon, std::uint32_t slot)
{
    const std::scoped_lock guard(lock);
    const auto kept = magazines.extract(MagazineKey(vehicle.GetFormID(), weapon.GetFormID(), slot));
    return kept ? kept.mapped() : 0;
}

void Reload(RE::TESObjectREFR& vehicle, const RE::TESObjectWEAP& weapon, std::uint32_t slot, RE::TESAmmo& type,
    const Weapon& config, PowerMeter& meter, float dt)
{
    const int loaded = ammo::Reload(meter, config, dt, Reserve(vehicle, type));
    if (loaded > 0) {
        supplies::Take(vehicle, type, loaded);
        toldEmpty.erase(&type);
    }
    // Every frame, so a shot fired since the last is kept too.
    Keep(vehicle, weapon, slot, Loaded(meter.charge, Capacity(config)));
}

void Trigger(const RE::TESObjectREFR& vehicle, RE::TESAmmo& type, const Weapon& config, const PowerMeter& meter, const RE::NiPoint3& at)
{
    if (!Dry(Loaded(meter.charge, Capacity(config)), Reserve(vehicle, type))) return;
    static auto* const click = fusionframework::forms::LookupForm<RE::BGSSoundDescriptorForm>(0x01DACD, "Fallout4.esm");  // WPNRifleFireDry
    gunfire::PlaySoundAt(click, at, true);
    if (std::exchange(toldEmpty[&type], true)) return;
    const char* name = type.GetFullName();
    RE::SendHUDMessage::ShowHUDMessage(NoneLeft(name ? std::string(name) : i18n::Text("ammo")).c_str(), nullptr, true, true);
}
}
