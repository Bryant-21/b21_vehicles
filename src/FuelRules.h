#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

// Fuel, the engine-free half (Fuel.cpp is the engine's): every vehicle holds a charge of 0..1 that drains with the
// engine's load: a tank of the player's Coolant or Oil, or one vanilla Fusion Core swapped for the player's next when
// it runs dry.
namespace vehicles::fuel {

// What a vehicle burns (catalog `fuel_type`): "coolant", "oil", "food" (any food the player carries: the brahmin), an item of
// its own ("Plugin|ID", kItem: one fills the tank); anything else, or none, a fusion core.
enum class Type : std::uint8_t { kCore, kOil, kCoolant, kItem, kFood };

inline Type ParseType(std::string_view text)
{
    return text == "coolant" ? Type::kCoolant : text == "oil" ? Type::kOil : text == "food" ? Type::kFood : Type::kCore;
}

// The HUD meter's word for it, and the messages'.
inline const char* MeterName(Type type)
{
    return type == Type::kCoolant ? "COOLANT" : type == Type::kOil ? "OIL" : type == Type::kFood ? "FOOD" : "FUSION CORE";
}
// FusionFramework's icon for it: the fusion core is power armor's own (hud.fusioncore's art). Food and an item fuel have none.
inline const char* IconKey(Type type)
{
    return type == Type::kCoolant ? "fuel.coolant" : type == Type::kOil ? "fuel.oil" : type == Type::kCore ? "fuel.core" : nullptr;
}
inline const char* Noun(Type type) { return type == Type::kCoolant ? "coolant" : type == Type::kOil ? "oil" : type == Type::kFood ? "food" : "fusion core"; }

// A full core lasts this long at full load in a vehicle whose catalog `fuel_rate` is 1 (a car).
inline constexpr float kCoreSeconds = 24.0F * 60.0F;
// The share of full load an idling engine draws. A stopped one draws nothing (AutoStopped).
inline constexpr float kIdleLoad = 0.05F;
// The HUD meter turns red, and the driver is told once, from here.
inline constexpr float kLowCharge = 0.10F;
// Below this speed (km/h) a pedal against the motion no longer brakes: an unpowered vehicle would reverse instead.
inline constexpr float kCoastKmh = 3.0F;

// The charge left after `seconds` at `load` (0..1; idling draws kIdleLoad) in a vehicle that burns `rate` cores per
// kCoreSeconds at full load. A double: a frame's idle draw (2e-7 of a core at 240 fps) is a few float steps near 1.
inline double Drain(double charge, float rate, float load, float seconds)
{
    const double draw = kIdleLoad + (1.0 - kIdleLoad) * std::clamp(load, 0.0F, 1.0F);
    return std::max(0.0, charge - rate * draw * seconds / kCoreSeconds);
}

// An engine with nothing to do stops by itself after this long, short of a stop at a crossing, and the next touch of a
// control starts it.
inline constexpr float kAutoStopSeconds = 10.0F;

// Whether it has something to do: a control is held, the vehicle still rolls, or the engine holds it up (in the air, on
// a hover car's cushion).
inline bool EngineWorks(bool controlled, bool heldUp, float speedKmh) { return controlled || heldUp || speedKmh >= kCoastKmh; }
// The seconds it has had nothing to do, a frame later.
inline float StillSeconds(float still, bool works, float seconds) { return works ? 0.0F : still + seconds; }
inline bool AutoStopped(float still) { return still >= kAutoStopSeconds; }

// The HUD's burn rate (charge a second), eased over kRateSeconds so a blip of throttle does not swing the time left. A
// rise is a refill, which says nothing about the burn, so it keeps the rate.
inline constexpr float kRateSeconds = 4.0F;
inline float EasedRate(float rate, double before, double after, float seconds)
{
    if (seconds <= 0.0F || after > before) return rate;
    const float now = static_cast<float>((before - after) / seconds);
    return rate + (now - rate) * std::min(1.0F, seconds / kRateSeconds);
}

// Seconds until `charge` is spent at `rate`; none while nothing is burnt.
inline std::optional<float> SecondsLeft(double charge, float rate)
{
    if (rate <= 0.0F || charge <= 0.0) return std::nullopt;
    return static_cast<float>(charge / rate);
}

// A ground vehicle's load from Havok's pedal (negative is forward, AnalogInput): forward, or back while the
// transmission reverses. Back while rolling forward is the brake, which takes nothing.
inline float PedalLoad(float positionY, bool reversing)
{
    return std::min(1.0F, positionY < 0.0F ? -positionY : reversing ? positionY : 0.0F);
}

// A vehicle with no core, or a spent one, takes the player's best core.
inline bool NeedsCore(std::optional<double> charge) { return !charge || *charge <= 0.0; }

// Which of the player's cores goes in: the most charged (a full one has no ExtraHealth and counts 1), the first of
// equals; spent ones never.
inline std::optional<std::size_t> BestCore(const std::vector<float>& charges)
{
    std::optional<std::size_t> best;
    for (std::size_t i = 0; i < charges.size(); ++i)
        if (charges[i] > 0.0F && (!best || charges[i] > charges[*best])) best = i;
    return best;
}

// With the engine dead the pedal only brakes: against the motion (`alongKmh`, forward positive) and above kCoastKmh.
// Anything else is no pedal, so the vehicle coasts and the idle handbrake stops it.
inline float UnpoweredPedal(float positionY, float alongKmh)
{
    return positionY * alongKmh > 0.0F && std::abs(alongKmh) > kCoastKmh ? positionY : 0.0F;
}

// A Coolant or Oil tank holds this many units of the player's item: a full tank lasts as long as a full core, so a
// unit lasts a car about 2.5 minutes at full load.
inline constexpr int kTank = 10;

// The whole units a tank of `size` units at `charge` has room for.
inline int TankSpace(double charge, int size = kTank)
{
    return std::clamp(static_cast<int>(std::floor((1.0 - charge) * size + 1e-6)), 0, size);
}

// A food burner's stack of one item: its value (caps) and how many there are; a quest's food is never eaten.
struct FoodStack {
    std::int64_t value = 0;
    int count = 0;
    bool quest = false;
};

// How many of each stack go in for `room` units, one item a unit: the cheapest food first, so a meal the player cooked
// or paid for goes last; the first of equals.
inline std::vector<int> FoodToEat(const std::vector<FoodStack>& stacks, int room)
{
    std::vector<std::size_t> order(stacks.size());
    for (std::size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::ranges::stable_sort(order, {}, [&](std::size_t i) { return stacks[i].value; });
    std::vector<int> eat(stacks.size());
    for (const auto i : order) {
        if (room <= 0) break;
        if (stacks[i].quest || stacks[i].count <= 0) continue;
        eat[i] = std::min(stacks[i].count, room);
        room -= eat[i];
    }
    return eat;
}

// The charge crossed kLowCharge on the way down this frame.
inline bool TurnedLow(double before, double after) { return before > kLowCharge && after <= kLowCharge && after > 0.0; }

// Anti-freeze (Fallout 2287 Nuclear Winter loaded, [Vehicles] bAntifreeze): a liquid-cooled engine (VehicleRules.h
// NeedsAntifreeze) holds a level of 0..1 that a vanilla AntiFreeze bottle fills; it drains while the engine runs
// outside a warm place, whatever the load. Dry, the engine heats to seizing in kOverheatSeconds; seized, it stays dead
// until a bottle goes in. Engine heat 0..1: kRunningHeat is the needle's middle.
inline constexpr float kAntifreezeSeconds = 36.0F * 60.0F;
inline constexpr float kOverheatSeconds = 60.0F;
inline constexpr float kRunningHeat = 0.5F;
// The HUD's temperature turns red from here.
inline constexpr float kHotHeat = 0.75F;

inline double DrainAntifreeze(double level, float seconds) { return std::max(0.0, level - seconds / kAntifreezeSeconds); }

// With anti-freeze the heat settles at kRunningHeat; dry it climbs to 1 in kOverheatSeconds.
inline float EngineHeat(float heat, bool cooled, float seconds)
{
    const float target = cooled ? kRunningHeat : 1.0F, step = seconds / kOverheatSeconds;
    return heat < target ? std::min(target, heat + step) : std::max(target, heat - step);
}

inline bool Seized(double level, float heat) { return level <= 0.0 && heat >= 1.0F; }

}
