#include "pch.h"

#include "Fuel.h"
#include "UiText.h"
#include "FuelRules.h"
#include "Garage.h"
#include "GarageRules.h"
#include "Repair.h"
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
constexpr std::uint32_t kEngineRecord = 'FENG';
constexpr std::uint32_t kAntifreezeRecord = 'AFRZ';

bool enabled = true;
bool autoScrapOil = true;
float use = 1.0F;
// Vehicle reference -> its core's charge. No entry: it never had one.
std::unordered_map<std::uint32_t, double> charges;
// Vehicle reference -> its engine was not switched off as the player got out. It burns nothing until boarded.
std::unordered_map<std::uint32_t, bool> engines;
// Vehicle reference -> its anti-freeze level. No entry: full, as a vehicle comes.
std::unordered_map<std::uint32_t, double> antifreeze;
// Vehicle reference -> its engine's heat, for the anti-freeze rule; not saved (a load finds it running warm).
std::unordered_map<std::uint32_t, float> heats;
bool antifreezeOn = false;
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

RE::TESAmmo* FusionCore()
{
    static auto* const core = fusionframework::forms::LookupForm<RE::TESAmmo>(0x075FE4, "Fallout4.esm");
    return core;
}

// Moves `holder`'s most charged Fusion Core (AmmoFusionCore; a stack's charge is its ExtraHealth, as power armor
// reads it) into `vehicle`. False when it holds none.
bool InsertFrom(RE::TESObjectREFR* holder, const RE::TESObjectREFR& vehicle)
{
    auto* const core = FusionCore();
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
    bool oil = false, food = false;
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
    if (config.fuelType == Type::kFood) return {nullptr, kTank, i18n::Text(Noun(Type::kFood)), false, true};
    static auto* const oil = fusionframework::forms::LookupForm<RE::TESObjectMISC>(0x1BF732, "Fallout4.esm");
    static auto* const coolant = fusionframework::forms::LookupForm<RE::TESObjectMISC>(0x0C437F, "Fallout4.esm");
    return {config.fuelType == Type::kCoolant ? coolant : oil, kTank, i18n::Text(Noun(config.fuelType)), config.fuelType == Type::kOil};
}

// Eats up to `room` of any food (ObjectTypeFood, not a drink) the player holds, then its trunk: FoodToEat's pick. How many went.
int TakeFood(RE::TESObjectREFR& vehicle, int room)
{
    static auto* const food = fusionframework::forms::LookupForm<RE::BGSKeyword>(0x055ECC, "Fallout4.esm");
    static auto* const drink = fusionframework::forms::LookupForm<RE::BGSKeyword>(0x0F4AEC, "Fallout4.esm");
    if (!food) return 0;
    int eaten = 0;
    for (RE::TESObjectREFR* holder : {static_cast<RE::TESObjectREFR*>(RE::PlayerCharacter::GetSingleton()), &vehicle}) {
        if (!holder || !holder->inventoryList || eaten >= room) continue;
        std::vector<RE::TESBoundObject*> items;
        std::vector<FoodStack> stacks;
        {
            RE::BSAutoReadLock read{holder->inventoryList->rwLock};
            for (auto& entry : holder->inventoryList->data) {
                auto* meal = entry.object ? entry.object->As<RE::AlchemyItem>() : nullptr;
                if (!meal || !meal->HasKeyword(food) || (drink && meal->HasKeyword(drink))) continue;
                FoodStack stack{RE::TESValueForm::GetFormValue(meal, nullptr)};
                std::uint32_t index = 0;
                for (auto* data = entry.stackData.get(); data; data = data->nextStack.get(), ++index) {
                    // A removal takes from any stack of the item, so one with a quest's stack is left whole.
                    stack.quest = stack.quest || entry.IsQuestObject(index);
                    stack.count += static_cast<int>(data->count);
                }
                items.push_back(meal);
                stacks.push_back(stack);
            }
        }
        const auto eat = FoodToEat(stacks, room - eaten);
        for (std::size_t i = 0; i < eat.size(); ++i) {
            if (eat[i] <= 0) continue;
            RE::TESObjectREFR::RemoveItemData removal{items[i], eat[i]};
            holder->RemoveItem(removal);
            eaten += eat[i];
        }
    }
    return eaten;
}

// Tops `vehicle`'s tank up from `charge` with whole units of its fuel the player and its trunk hold, as many as it has
// room for. False when none went in.
bool Fill(RE::TESObjectREFR& vehicle, double charge, const Tank& tank)
{
    if (!tank.item && !tank.food) return false;
    const int room = TankSpace(charge, tank.size);
    if (room <= 0) return false;
    const int units = tank.food ? TakeFood(vehicle, room)
                      : tank.oil ? static_cast<int>(repair::TakeFuelOil(vehicle, room, autoScrapOil))
                                 : static_cast<int>(std::min<std::int64_t>(room, supplies::Held(vehicle, *tank.item)));
    if (units <= 0) return false;
    if (!tank.oil && !tank.food) supplies::Take(vehicle, *tank.item, units);
    const double filled = std::min(1.0, charge + static_cast<double>(units) / tank.size);
    SetCharge(vehicle, filled);
    Notify(i18n::Format("Added {} {} ({:.0f}% to {:.0f}%)", units, tank.noun, std::ceil(charge * 100.0), std::ceil(filled * 100.0)));
    spdlog::info("vehicles: {} {} into {:08X} ({:.3f})", units, tank.noun, vehicle.GetFormID(), filled);
    return true;
}

// Fallout 2287 Nuclear Winter: its plugin loaded, and its Winter_InWarmLocation global (set by its scripts for the
// player's interiors and heat sources) for where anti-freeze does not drain.
bool NuclearWinter()
{
    static const bool loaded = fusionframework::forms::LoadedFile("Nuclear Winter.esp") != nullptr;
    return loaded;
}

bool InWarmLocation()
{
    static auto* const warm = fusionframework::forms::LookupForm<RE::TESGlobal>(0x00A112, "Nuclear Winter.esp");
    return warm && warm->value > 0.0F;
}

bool AntifreezeApplies(const Config& config) { return enabled && antifreezeOn && NeedsAntifreeze(config) && NuclearWinter(); }

RE::TESBoundObject* AntifreezeBottle()
{
    static auto* const bottle = fusionframework::forms::LookupForm<RE::TESBoundObject>(0x060E73, "Fallout4.esm");
    return bottle;
}

double AntifreezeOf(const RE::TESObjectREFR& vehicle)
{
    const std::scoped_lock guard(lock);
    const auto found = antifreeze.find(vehicle.GetFormID());
    return found == antifreeze.end() ? 1.0 : found->second;
}

void SetAntifreezeLevel(const RE::TESObjectREFR& vehicle, double level)
{
    const std::scoped_lock guard(lock);
    antifreeze[vehicle.GetFormID()] = level;
}

// One bottle of the player's, else the trunk's, fills the engine. False when neither holds one.
bool PourAntifreeze(RE::TESObjectREFR& vehicle)
{
    auto* const bottle = AntifreezeBottle();
    if (!bottle || supplies::Held(vehicle, *bottle) <= 0) return false;
    supplies::Take(vehicle, *bottle, 1);
    SetAntifreezeLevel(vehicle, 1.0);
    Notify(i18n::Text("Anti-freeze added"));
    spdlog::info("vehicles: anti-freeze into {:08X}", vehicle.GetFormID());
    return true;
}

// One frame of a running engine under the anti-freeze rule. False while it is seized.
bool Cool(RE::TESObjectREFR& vehicle, float seconds, float* retrySeconds)
{
    double level = AntifreezeOf(vehicle);
    if (level <= 0.0 && retrySeconds && (*retrySeconds -= seconds) <= 0.0F) {
        *retrySeconds = 1.0F;
        if (PourAntifreeze(vehicle)) level = 1.0;
    }
    const double before = level;
    if (level > 0.0 && !InWarmLocation()) level = DrainAntifreeze(level, seconds);
    if (level != before) SetAntifreezeLevel(vehicle, level);
    if (before > 0.0 && level <= 0.0 && !PourAntifreeze(vehicle)) Notify(i18n::Text("Out of anti-freeze: the engine is overheating"));
    else if (TurnedLow(before, level)) Notify(i18n::Text("Anti-freeze low (10%)"));
    level = AntifreezeOf(vehicle);
    float heat = kRunningHeat;
    {
        const std::scoped_lock guard(lock);
        const auto found = heats.find(vehicle.GetFormID());
        if (found != heats.end()) heat = found->second;
    }
    const float after = EngineHeat(heat, level > 0.0, seconds);
    {
        const std::scoped_lock guard(lock);
        heats[vehicle.GetFormID()] = after;
    }
    if (!Seized(level, heat) && Seized(level, after)) Notify(i18n::Text("The engine has seized. It needs anti-freeze."));
    return !Seized(level, after);
}

// Whether the player is on board: a ferry or airship under way by itself burns wherever they are.
bool PlayerAboard(const RE::TESObjectREFR& vehicle)
{
    const auto* player = RE::PlayerCharacter::GetSingleton();
    const auto* base = vehicle.GetObjectReference();
    if (!player || !base || !player->GetParentCell() || !vehicle.GetParentCell() || player->GetParentCell()->IsInterior() ||
        player->GetParentCell()->worldSpace != vehicle.GetParentCell()->worldSpace) return false;
    const auto& low = base->boundData.boundMin;
    const auto& high = base->boundData.boundMax;
    const float reach = std::hypot(static_cast<float>(high.x - low.x), static_cast<float>(high.y - low.y), static_cast<float>(high.z - low.z)) * 0.5F;
    return (player->data.location - vehicle.data.location).Length() <= reach;
}

void Save(const F4SE::SerializationInterface* serial)
{
    const std::scoped_lock guard(lock);
    if (!serial->OpenRecord(kRecord, 1)) return;
    for (const auto& [id, charge] : charges) {
        serial->WriteRecordData(id);
        serial->WriteRecordData(static_cast<float>(charge));
    }
    if (!serial->OpenRecord(kEngineRecord, 1)) return;
    for (const auto& [id, running] : engines) {
        serial->WriteRecordData(id);
        serial->WriteRecordData(static_cast<std::uint8_t>(running));
    }
    if (!serial->OpenRecord(kAntifreezeRecord, 1)) return;
    for (const auto& [id, level] : antifreeze) {
        serial->WriteRecordData(id);
        serial->WriteRecordData(static_cast<float>(level));
    }
}

bool Load(const F4SE::SerializationInterface* serial, std::uint32_t type, std::uint32_t version, std::uint32_t length)
{
    if (type == kEngineRecord) {
        if (version != 1) return true;
        const std::scoped_lock guard(lock);
        std::uint32_t id = 0;
        std::uint8_t running = 0;
        for (std::uint32_t read = 0; read + 5 <= length; read += 5) {
            if (serial->ReadRecordData(id) != 4 || serial->ReadRecordData(running) != 1) break;
            if (const auto resolved = serial->ResolveFormID(id)) engines[*resolved] = running != 0;
        }
        return true;
    }
    if (type != kRecord && type != kAntifreezeRecord) return false;
    if (version != 1) return true;
    const std::scoped_lock guard(lock);
    auto& into = type == kRecord ? charges : antifreeze;
    std::uint32_t id = 0;
    float charge = 0;
    for (std::uint32_t read = 0; read + 8 <= length; read += 8) {
        if (serial->ReadRecordData(id) != 4 || serial->ReadRecordData(charge) != 4) break;
        // A vehicle from a plugin no longer loaded is dropped.
        if (const auto resolved = serial->ResolveFormID(id); resolved && std::isfinite(charge)) into[*resolved] = std::clamp(charge, 0.0F, 1.0F);
    }
    return true;
}

void Revert()
{
    const std::scoped_lock guard(lock);
    charges.clear();
    engines.clear();
    antifreeze.clear();
    heats.clear();
}
}

void SetEnabled(bool on) { enabled = on; }
void SetAutoScrapOil(bool on) { autoScrapOil = on; }
RE::TESBoundObject* RefillItem(const Config& config)
{
    if (config.fuelType == Type::kCore) return FusionCore();
    return TankOf(config).item;
}
void SetUse(float scale) { use = std::isfinite(scale) ? std::clamp(scale, 0.1F, 5.0F) : 1.0F; }

fusionframework::cosave::Handler CoSave() { return {.save = Save, .load = Load, .revert = Revert}; }

void Prune()
{
    const std::scoped_lock guard(lock);
    // One not loaded may be out of the form table for now: only a deleted one counts.
    const auto deleted = [](const auto& entry) {
        auto* ref = RE::TESForm::GetFormByID<RE::TESObjectREFR>(entry.first);
        return ref && ref->IsDeleted();
    };
    std::erase_if(charges, deleted);
    std::erase_if(engines, deleted);
    std::erase_if(antifreeze, deleted);
    std::erase_if(heats, deleted);
}

// God mode runs as fuel off: nothing burns, an empty tank runs and boarding takes no core, coolant or oil.
void Board(RE::TESObjectREFR& vehicle, const Config& config)
{
    if (!enabled || GodMode()) return;
    if (AntifreezeApplies(config) && AntifreezeOf(vehicle) <= 0.0) PourAntifreeze(vehicle);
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

float Burn(RE::TESObjectREFR& vehicle, float rate, float load, float seconds, const Config& config, float* retrySeconds)
{
    const auto type = config.fuelType;
    const bool tank = type != Type::kCore;
    if (!enabled || GodMode()) return 1.0F;
    if (AntifreezeApplies(config) && !Cool(vehicle, seconds, retrySeconds)) return 0.0F;
    const auto before = ChargeOf(vehicle);
    const auto next = [&] {
        if (!(tank ? Fill(vehicle, 0.0, TankOf(config)) : Insert(vehicle))) return 0.0F;
        return static_cast<float>(ChargeOf(vehicle).value_or(0.0));
    };
    if (NeedsCore(before)) {
        // A trunk transfer can finish after boarding. Only the active driver retries while stranded.
        if (!retrySeconds || (*retrySeconds -= seconds) > 0.0F) return 0.0F;
        *retrySeconds = 1.0F;
        return next();
    }
    const double after = Drain(*before, rate * use, load, seconds);
    SetCharge(vehicle, after);
    // The messages name no vehicle, so they are only about the one the player is using.
    const bool told = retrySeconds || PlayerAboard(vehicle);
    if (told && TurnedLow(*before, after))
        Notify(type == Type::kItem      ? i18n::Format("{} low (10%)", TankOf(config).noun)
               : type == Type::kFood    ? i18n::Text("Hungry (10%)")
               : type == Type::kCoolant ? i18n::Text("Coolant low (10%)")
               : tank                   ? i18n::Text("Oil low (10%)")
                                        : i18n::Text("Fusion core low (10%)"));
    if (after > 0.0) return static_cast<float>(after);
    // Spent, it is used up, as in power armor.
    if (told)
        Notify(type == Type::kItem      ? i18n::Format("Out of {}", TankOf(config).noun)
               : type == Type::kFood    ? i18n::Text("Out of food")
               : type == Type::kCoolant ? i18n::Text("Out of coolant")
               : tank                   ? i18n::Text("Out of oil")
                                        : i18n::Text("Fusion core depleted"));
    return next();
}

void LeaveEngine(const RE::TESObjectREFR& vehicle, bool on)
{
    const std::scoped_lock guard(lock);
    engines[vehicle.GetFormID()] = on;
}

void ForgetEngine(std::uint32_t vehicle)
{
    const std::scoped_lock guard(lock);
    engines.erase(vehicle);
}

bool LeftOn(const RE::TESObjectREFR& vehicle)
{
    const std::scoped_lock guard(lock);
    const auto found = engines.find(vehicle.GetFormID());
    return found != engines.end() && found->second;
}

std::string MeterName(const Config& config)
{
    if (config.fuelType != Type::kItem) return fuel::MeterName(config.fuelType);
    auto name = TankOf(config).noun;
    std::ranges::transform(name, name.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    return name;
}

std::optional<double> Shown(const RE::TESObjectREFR& vehicle)
{
    if (!enabled) return std::nullopt;
    return ChargeOf(vehicle).value_or(0.0);
}

void SetAntifreeze(bool on) { antifreezeOn = on; }

std::optional<ColdEngine> Cold(const RE::TESObjectREFR& vehicle, const Config& config)
{
    if (!AntifreezeApplies(config)) return std::nullopt;
    ColdEngine out{.antifreeze = AntifreezeOf(vehicle)};
    const std::scoped_lock guard(lock);
    if (const auto found = heats.find(vehicle.GetFormID()); found != heats.end()) out.heat = found->second;
    return out;
}

}
