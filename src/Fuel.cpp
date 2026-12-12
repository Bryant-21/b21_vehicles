#include "pch.h"

#include "Fuel.h"
#include "UiText.h"
#include "FuelRules.h"
#include "Garage.h"
#include "GarageRules.h"
#include "Supplies.h"
#include "Vehicles.h"

#include "fusionframework/FormLookup.h"
#include "fusionframework/ItemInstance.h"

#include <algorithm>
#include <cctype>
#include <format>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace vehicles::fuel {
namespace {
constexpr std::uint32_t kRecord = 'FUEL';

bool enabled = true;
float use = 1.0F;
// Vehicle reference -> its core's charge. No entry: it never had one.
std::unordered_map<std::uint32_t, double> charges;
// The co-save handler may run off the main thread.
std::mutex lock;

void Notify(const std::string& text) { RE::SendHUDMessage::ShowHUDMessage(text.c_str(), nullptr, true, true); }

std::optional<double> ChargeOf(const RE::TESObjectREFR& vehicle)
{
    const std::scoped_lock guard(lock);
    const auto found = charges.find(vehicle.GetFormID());
    return found == charges.end() ? std::nullopt : std::optional(found->second);
}

void SetCharge(const RE::TESObjectREFR& vehicle, double charge)
{
    const std::scoped_lock guard(lock);
    charges[vehicle.GetFormID()] = charge;
}

// Moves `holder`'s most charged Fusion Core (AmmoFusionCore; a stack's charge is its ExtraHealth, as power armor
// reads it) into `vehicle`. False when it holds none.
bool InsertFrom(RE::TESObjectREFR* holder, const RE::TESObjectREFR& vehicle)
{
    static auto* const core = fusionframework::forms::LookupForm<RE::TESAmmo>(0x075FE4, "Fallout4.esm");
    if (!core || !holder || !holder->inventoryList) return false;
    std::vector<float> stacks;
    {
        RE::BSAutoReadLock read{holder->inventoryList->rwLock};
        for (auto& item : holder->inventoryList->data) {
            if (item.object != core) continue;
            std::uint32_t index = 0;
            // A quest's core stays where it is.
            for (auto* stack = item.stackData.get(); stack; stack = stack->nextStack.get(), ++index)
                stacks.push_back(stack->count && !item.IsQuestObject(index) ? fusionframework::itemrules::InstanceHealth(stack->extra.get()) : 0.0F);
            break;
        }
    }
    const auto best = BestCore(stacks);
    if (!best) return false;
    RE::TESObjectREFR::RemoveItemData removal{core, 1};
    removal.stackData.push_back(static_cast<std::uint32_t>(*best));
    holder->RemoveItem(removal);
    const float charge = std::min(stacks[*best], 1.0F);
    SetCharge(vehicle, charge);
    Notify(i18n::Format("Fusion core inserted ({:.0f}%)", std::ceil(charge * 100.0F)));
    spdlog::info("vehicles: fusion core inserted in {:08X} ({:.3f})", vehicle.GetFormID(), charge);
    return true;
}

// The player's, then one from the trunk.
bool Insert(RE::TESObjectREFR& vehicle) { return InsertFrom(RE::PlayerCharacter::GetSingleton(), vehicle) || InsertFrom(&vehicle, vehicle); }

// What a tank burns, how many fill it and what the messages call it: Oil is c_Oil_scrap (the item the Pip-Boy lists
// as Oil) and Coolant Coolant01, kTank a tank; a catalog's own item fills it alone.
struct Tank {
    RE::TESBoundObject* item = nullptr;
    int size = kTank;
    std::string noun;
};

std::string ItemName(const RE::TESBoundObject* item)
{
    const auto name = item ? RE::TESFullName::GetFullName(*item) : std::string_view{};
    return name.empty() ? i18n::Text("fuel") : std::string(name);
}

Tank TankOf(const Config& config)
{
    if (config.fuelItem) {
        auto* const item = fusionframework::forms::LookupForm<RE::TESBoundObject>(config.fuelItem->local, config.fuelItem->plugin);
        return {item, 1, ItemName(item)};
    }
    static auto* const oil = fusionframework::forms::LookupForm<RE::TESObjectMISC>(0x1BF732, "Fallout4.esm");
    static auto* const coolant = fusionframework::forms::LookupForm<RE::TESObjectMISC>(0x0C437F, "Fallout4.esm");
    return {config.fuelType == Type::kCoolant ? coolant : oil, kTank, i18n::Text(Noun(config.fuelType))};
}

// Tops `vehicle`'s tank up from `charge` with whole units of its fuel the player and its trunk hold, as many as it has
// room for. False when none went in.
bool Fill(RE::TESObjectREFR& vehicle, double charge, const Tank& tank)
{
    if (!tank.item) return false;
    const int units = static_cast<int>(std::min<std::int64_t>(TankSpace(charge, tank.size), supplies::Held(vehicle, *tank.item)));
    if (units <= 0) return false;
    supplies::Take(vehicle, *tank.item, units);
    const double filled = std::min(1.0, charge + static_cast<double>(units) / tank.size);
    SetCharge(vehicle, filled);
    Notify(i18n::Format("Filled up with {} {} ({:.0f}%)", units, tank.noun, std::ceil(filled * 100.0)));
    spdlog::info("vehicles: {} {} into {:08X} ({:.3f})", units, tank.noun, vehicle.GetFormID(), filled);
    return true;
}

void Save(const F4SE::SerializationInterface* serial)
{
    const std::scoped_lock guard(lock);
    if (!serial->OpenRecord(kRecord, 1)) return;
    for (const auto& [id, charge] : charges) {
        serial->WriteRecordData(id);
        serial->WriteRecordData(static_cast<float>(charge));
    }
}

bool Load(const F4SE::SerializationInterface* serial, std::uint32_t type, std::uint32_t version, std::uint32_t length)
{
    if (type != kRecord) return false;
    if (version != 1) return true;
    const std::scoped_lock guard(lock);
    std::uint32_t id = 0;
    float charge = 0;
    for (std::uint32_t read = 0; read + 8 <= length; read += 8) {
        if (serial->ReadRecordData(id) != 4 || serial->ReadRecordData(charge) != 4) break;
        // A vehicle from a plugin no longer loaded is dropped.
        if (const auto resolved = serial->ResolveFormID(id); resolved && std::isfinite(charge)) charges[*resolved] = std::clamp(charge, 0.0F, 1.0F);
    }
    return true;
}

void Revert()
{
    const std::scoped_lock guard(lock);
    charges.clear();
}
}

void SetEnabled(bool on) { enabled = on; }
void SetUse(float scale) { use = std::isfinite(scale) ? std::clamp(scale, 0.1F, 5.0F) : 1.0F; }

fusionframework::cosave::Handler CoSave() { return {.save = Save, .load = Load, .revert = Revert}; }

void Prune()
{
    const std::scoped_lock guard(lock);
    // One not loaded may be out of the form table for now: only a deleted one counts.
    std::erase_if(charges, [](const auto& entry) {
        auto* ref = RE::TESForm::GetFormByID<RE::TESObjectREFR>(entry.first);
        return ref && ref->IsDeleted();
    });
}

// God mode runs as fuel off: nothing burns, an empty tank runs and boarding takes no core, coolant or oil.
void Board(RE::TESObjectREFR& vehicle, const Config& config)
{
    if (!enabled || GodMode()) return;
    if (config.fuelType != Type::kCore) {
        const double charge = std::max(0.0, ChargeOf(vehicle).value_or(0.0));
        const auto tank = TankOf(config);
        if (!Fill(vehicle, charge, tank) && charge <= 0.0)
            Notify(i18n::Format("{} needs {}.", garage::ShownName(garage::CustomName(vehicle), i18n::Text("This vehicle")), tank.noun));
        return;
    }
    if (!NeedsCore(ChargeOf(vehicle))) return;
    if (!Insert(vehicle)) Notify(i18n::Format("{} needs a fusion core.", garage::ShownName(garage::CustomName(vehicle), i18n::Text("This vehicle"))));
}

void FillNew(const RE::TESObjectREFR& vehicle) { SetCharge(vehicle, 1.0); }

float Burn(RE::TESObjectREFR& vehicle, float rate, float load, float seconds, const Config& config)
{
    const auto type = config.fuelType;
    const bool tank = type != Type::kCore;
    if (!enabled || GodMode()) return 1.0F;
    const auto before = ChargeOf(vehicle);
    if (NeedsCore(before)) return 0.0F;
    const double after = Drain(*before, rate * use, load, seconds);
    SetCharge(vehicle, after);
    if (TurnedLow(*before, after))
        Notify(type == Type::kItem      ? i18n::Format("{} low (10%)", TankOf(config).noun)
               : type == Type::kCoolant ? i18n::Text("Coolant low (10%)")
               : tank                   ? i18n::Text("Oil low (10%)")
                                        : i18n::Text("Fusion core low (10%)"));
    if (after > 0.0) return static_cast<float>(after);
    // Spent, it is used up, as in power armor.
    Notify(type == Type::kItem      ? i18n::Format("Out of {}", TankOf(config).noun)
           : type == Type::kCoolant ? i18n::Text("Out of coolant")
           : tank                   ? i18n::Text("Out of oil")
                                    : i18n::Text("Fusion core depleted"));
    if (!(tank ? Fill(vehicle, 0.0, TankOf(config)) : Insert(vehicle))) return 0.0F;
    return static_cast<float>(ChargeOf(vehicle).value_or(0.0));
}

std::string MeterName(const Config& config)
{
    if (config.fuelType != Type::kItem) return fuel::MeterName(config.fuelType);
    auto name = TankOf(config).noun;
    std::ranges::transform(name, name.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    return name;
}

std::optional<float> Shown(const RE::TESObjectREFR& vehicle)
{
    if (!enabled) return std::nullopt;
    return static_cast<float>(ChargeOf(vehicle).value_or(0.0));
}

}
