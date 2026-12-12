#include "pch.h"

#include "Pump.h"
#include "UiText.h"
#include "Garage.h"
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
#include <unordered_set>

namespace vehicles::pump {
namespace {
constexpr std::uint32_t kRecord = 'PUMP';

// The loaded pump bases (a key whose plugin is not loaded is left out).
std::unordered_set<const RE::TESForm*> bases;
// Pump reference -> the game day it was last collected.
std::unordered_map<std::uint32_t, float> collected;
// The co-save handler may run off the main thread.
std::mutex lock;

void Notify(const std::string& text) { RE::SendHUDMessage::ShowHUDMessage(text.c_str(), nullptr, true, true); }

float Today()
{
    const auto* calendar = RE::Calendar::GetSingleton();
    return calendar && calendar->gameDaysPassed ? calendar->gameDaysPassed->GetValue() : 0.0F;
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
        for (const auto& key : ParseBases(document))
            if (auto* base = fusionframework::forms::LookupForm<RE::TESForm>(key.local, key.plugin)) loaded += bases.insert(base).second;
        spdlog::info("vehicles: {}: {} coolant pump bases loaded", fusionframework::config::Utf8(entry.path().filename()), loaded);
    }
}

void Collect(RE::TESObjectREFR& pump)
{
    static auto* const coolant = fusionframework::forms::LookupForm<RE::TESObjectMISC>(0x0C437F, "Fallout4.esm");
    static std::mt19937 rng{std::random_device{}()};
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!coolant || !player) return;
    const float today = Today();
    std::optional<float> last;
    {
        const std::scoped_lock guard(lock);
        if (const auto found = collected.find(pump.GetFormID()); found != collected.end()) last = found->second;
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
        collected[pump.GetFormID()] = today;
    }
    Notify(i18n::Format("Collected {} coolant", units));
    spdlog::info("vehicles: {} coolant from pump {:08X} on day {:.2f}", units, pump.GetFormID(), today);
}

void Save(const F4SE::SerializationInterface* serial)
{
    const std::scoped_lock guard(lock);
    if (!serial->OpenRecord(kRecord, 1)) return;
    for (const auto& [id, day] : collected) {
        serial->WriteRecordData(id);
        serial->WriteRecordData(day);
    }
}

bool Load(const F4SE::SerializationInterface* serial, std::uint32_t type, std::uint32_t version, std::uint32_t length)
{
    if (type != kRecord) return false;
    if (version != 1) return true;
    const std::scoped_lock guard(lock);
    std::uint32_t id = 0;
    float day = 0;
    for (std::uint32_t read = 0; read + 8 <= length; read += 8) {
        if (serial->ReadRecordData(id) != 4 || serial->ReadRecordData(day) != 4) break;
        // A pump from a plugin no longer loaded is dropped.
        if (const auto resolved = serial->ResolveFormID(id); resolved && std::isfinite(day)) collected[*resolved] = day;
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

void Register()
{
    ReadCatalogs();
    if (bases.empty()) return;
    garage::AddMenuEntry({.label = i18n::Text("Collect"), .shown = &Collectable, .chosen = &Collect});
}

fusionframework::cosave::Handler CoSave() { return {.save = Save, .load = Load, .revert = Revert}; }

}
