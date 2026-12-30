#include "pch.h"

#include "Pump.h"
#include "UiText.h"
#include "Garage.h"
#include "FuelRules.h"
#include "PumpRules.h"

#include "fusionframework/Config.h"
#include "fusionframework/FormLookup.h"
#include "fusionframework/Paths.h"

#include <cmath>
#include <filesystem>
#include <format>
#include <mutex>
#include <random>
#include <unordered_map>

namespace vehicles::pump {
namespace {
constexpr std::uint32_t kRecord = 'PUMP';

// The loaded pump bases (a key whose plugin is not loaded is left out).
std::unordered_map<const RE::TESForm*, std::vector<Box>> bases;
// Pump reference and part (PumpKey) -> the game day it was last collected.
std::unordered_map<std::uint64_t, float> collected;
std::uint64_t aimed = 0;
// The co-save handler may run off the main thread.
std::mutex lock;

void Notify(const std::string& text) { RE::SendHUDMessage::ShowHUDMessage(text.c_str(), nullptr, true, true); }

std::uint64_t PumpKey(std::uint32_t ref, std::size_t part) { return static_cast<std::uint64_t>(part) << 32 | ref; }

float Today()
{
    const auto* calendar = RE::Calendar::GetSingleton();
    return calendar && calendar->gameDaysPassed ? calendar->gameDaysPassed->GetValue() : 0.0F;
}

// The prompt shows the object's name, and only the pumps that stand alone have one.
void NameAfterPump(const RE::TESForm& station)
{
    const auto* pump = fusionframework::forms::LookupForm<RE::TESForm>(0x0FFB8A, "Fallout4.esm");
    // Where the engine keeps the names of statics. Not SetFullName: it writes the change into the save, and finds none on a static.
    auto& names = RE::TESFullName::GetSparseFullNameMap();
    const auto named = pump ? names.find(pump) : names.end();
    if (named == names.end()) return;
    const RE::BGSLocalizedString name = named->second;
    names.emplace(&station, name);
}

void ReadCatalogs()
{
    const auto folder = fusionframework::paths::GameRoot() / L"Data" / L"F4SE" / L"Plugins" / L"B21_Vehicles" / L"Pumps";
    std::error_code error;
    // The error_code overloads throughout: a third-party file's name need not fit the ANSI code page.
    for (std::filesystem::directory_iterator it(folder, error), end; !error && it != end; it.increment(error)) {
        const auto& entry = *it;
        if (entry.path().extension() != L".json") continue;
        const auto text = fusionframework::config::ReadFile(entry.path());
        const auto document = text ? nlohmann::json::parse(*text, nullptr, false) : nlohmann::json();
        std::size_t loaded = 0;
        for (auto& [key, parts] : ParseBases(document)) {
            auto* base = fusionframework::forms::LookupForm<RE::TESForm>(key.local, key.plugin);
            if (!base) continue;
            if (!parts.empty()) NameAfterPump(*base);
            loaded += bases.try_emplace(base, std::move(parts)).second;
        }
        spdlog::info("vehicles: {}: {} coolant pump bases loaded", fusionframework::config::Utf8(entry.path().filename()), loaded);
    }
}

void Collect(RE::TESObjectREFR& pump)
{
    static auto* const coolant = fusionframework::forms::LookupForm<RE::TESObjectMISC>(0x0C437F, "Fallout4.esm");
    static std::mt19937 rng{std::random_device{}()};
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!coolant || !player) return;
    const auto key = static_cast<std::uint32_t>(aimed) == pump.GetFormID() && !Parts(pump).empty() ? aimed : PumpKey(pump.GetFormID(), 0);
    const float today = Today();
    std::optional<float> last;
    {
        const std::scoped_lock guard(lock);
        if (const auto found = collected.find(key); found != collected.end()) last = found->second;
    }
    if (!Ready(last, today)) {
        const int hours = static_cast<int>(std::ceil(HoursLeft(last, today)));
        Notify(hours == 1 ? i18n::Format("The pump is dry. It refills in {} hour.", hours) : i18n::Format("The pump is dry. It refills in {} hours.", hours));
        return;
    }
    const int units = Yield(rng);
    player->AddObjectToContainer(coolant, {}, units, nullptr, RE::ITEM_REMOVE_REASON::kNone);
    {
        const std::scoped_lock guard(lock);
        collected[key] = today;
    }
    Notify(i18n::Format("Collected {} coolant", units));
    spdlog::info("vehicles: {} coolant from pump {:08X} ({}) on day {:.2f}", units, pump.GetFormID(), key >> 32, today);
}

void Save(const F4SE::SerializationInterface* serial)
{
    const std::scoped_lock guard(lock);
    if (!serial->OpenRecord(kRecord, 2)) return;
    for (const auto& [key, day] : collected) {
        serial->WriteRecordData(static_cast<std::uint32_t>(key));
        serial->WriteRecordData(static_cast<std::uint32_t>(key >> 32));
        serial->WriteRecordData(day);
    }
}

bool Load(const F4SE::SerializationInterface* serial, std::uint32_t type, std::uint32_t version, std::uint32_t length)
{
    if (type != kRecord) return false;
    if (version != 1 && version != 2) return true;
    const std::scoped_lock guard(lock);
    std::uint32_t id = 0, part = 0;
    float day = 0;
    const std::uint32_t size = version == 1 ? 8 : 12;
    for (std::uint32_t read = 0; read + size <= length; read += size) {
        if (serial->ReadRecordData(id) != 4 || (version == 2 && serial->ReadRecordData(part) != 4) || serial->ReadRecordData(day) != 4) break;
        // A pump from a plugin no longer loaded is dropped.
        if (const auto resolved = serial->ResolveFormID(id); resolved && std::isfinite(day)) collected[PumpKey(*resolved, part)] = day;
    }
    return true;
}

void Revert()
{
    const std::scoped_lock guard(lock);
    collected.clear();
}
}

bool Collectable(RE::TESObjectREFR& ref)
{
    return !bases.empty() && bases.contains(ref.GetObjectReference()) && !ref.IsDisabled() && !ref.IsDeleted();
}

std::span<const Box> Parts(const RE::TESObjectREFR& ref)
{
    const auto found = bases.find(ref.GetObjectReference());
    return found == bases.end() ? std::span<const Box>{} : found->second;
}

void Aim(const RE::TESObjectREFR& ref, std::size_t part) { aimed = PumpKey(ref.GetFormID(), part); }

void StockVendors()
{
    // VL_Vendor_General and Trudy's own copy of it. Added at run time, so no list of the game's or another mod's is overridden.
    auto* const coolant = fusionframework::forms::LookupForm<RE::TESForm>(0x0C437F, "Fallout4.esm");
    for (const std::uint32_t id : {0x075789U, 0x2492EBU})
        if (auto* list = fusionframework::forms::LookupForm<RE::TESLevItem>(id, "Fallout4.esm"); list && coolant)
            list->AddLeveledObject(1, fuel::kTank, 0, coolant, nullptr);
}

void Register()
{
    ReadCatalogs();
    if (bases.empty()) return;
    garage::AddMenuEntry({.label = i18n::Text("Collect"), .shown = &Collectable, .chosen = &Collect});
}

fusionframework::cosave::Handler CoSave() { return {.save = Save, .load = Load, .revert = Revert}; }

}
