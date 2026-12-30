#include "pch.h"

#include "Drink.h"
#include "DrinkRules.h"

#include "fusionframework/FormLookup.h"

#include <mutex>

namespace vehicles::drink {
namespace {
constexpr float kLookSeconds = 0.5F;

// ObjectTypeAlcohol is on Fallout 4's own drinks, most mods' and the ones converted from Fallout 3 and New Vegas;
// AlcoholEffect is on the effects of Fallout 4's and Fallout 76's, whose drinks lack the first.
const RE::BGSKeyword* drinkKeyword = nullptr;
const RE::BGSKeyword* effectKeyword = nullptr;

bool enabled = false;
int working = 0;
float sinceLook = 0;
// The equip event may come off the main thread.
std::mutex lock;
Tally tally;
double clock = 0;

bool IsAlcohol(const RE::EffectItem* effect)
{
    return effect && effect->effectSetting && effectKeyword && effect->effectSetting->HasKeyword(effectKeyword);
}

// The effects that are the alcohol's: the marked ones, or all of a drink whose own are not.
bool Intoxicates(const RE::MagicItem& item, const RE::EffectItem* effect)
{
    if (std::ranges::any_of(item.listOfEffects, IsAlcohol)) return IsAlcohol(effect);
    return effect && drinkKeyword && item.HasKeyword(drinkKeyword);
}

struct Drunk : RE::BSTEventSink<RE::TESEquipEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::TESEquipEvent& e, RE::BSTEventSource<RE::TESEquipEvent>*) override
    {
        if (!e.equipped || !e.actor || e.actor.get() != RE::PlayerCharacter::GetSingleton()) return RE::BSEventNotifyControl::kContinue;
        const auto* item = RE::TESForm::GetFormByID<RE::AlchemyItem>(e.baseObject);
        if (!item) return RE::BSEventNotifyControl::kContinue;
        std::int32_t seconds = 0;
        for (const auto* effect : item->listOfEffects)
            if (Intoxicates(*item, effect)) seconds = std::max(seconds, effect->data.duration);
        if (seconds > 0) {
            const std::scoped_lock guard(lock);
            tally.Take(clock, static_cast<float>(seconds));
        }
        return RE::BSEventNotifyControl::kContinue;
    }
} drunk;

float SecondsLeft(RE::PlayerCharacter& player)
{
    using Flags = RE::ActiveEffect::Flags;
    float left = 0;
    if (const auto* active = player.GetActiveEffectList())
        for (const auto& effect : active->data) {
            if (!effect || !effect->spell || !effect->spell->Is(RE::ENUM_FORM_ID::kALCH) ||
                effect->flags.any(Flags::kInactive, Flags::kDispelled, Flags::kWornOff, Flags::kRemovedEffects)) continue;
            if (Intoxicates(*effect->spell, effect->effect)) left = std::max(left, effect->duration - effect->elapsedSeconds);
        }
    return left;
}
}

void Install()
{
    drinkKeyword = fusionframework::forms::LookupForm<RE::BGSKeyword>(0x10C416, "Fallout4.esm");
    effectKeyword = fusionframework::forms::LookupForm<RE::BGSKeyword>(0x05240A, "Fallout4.esm");
    if (auto* source = RE::TESEquipEvent::GetEventSource()) source->RegisterSink(&drunk);
    else spdlog::error("vehicles: no equip event source; every drink counts as the first");
}

void SetEnabled(bool on) { enabled = on; }

void Reset()
{
    const std::scoped_lock guard(lock);
    tally = {};
    working = 0;
}

void Frame(RE::PlayerCharacter& player, float delta)
{
    const std::scoped_lock guard(lock);
    clock += delta;
    if ((sinceLook += delta) < kLookSeconds) return;
    sinceLook = 0;
    const int count = tally.Count(clock, SecondsLeft(player));
    if (count != std::exchange(working, count)) spdlog::info("vehicles: {} alcoholic drinks working on the player", count);
}

int Drinks() { return enabled ? working : 0; }
}
