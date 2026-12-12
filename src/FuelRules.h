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

// What a vehicle burns (catalog `fuel_type`): "coolant", "oil", an item of its own ("Plugin|ID", kItem: one fills the
// tank); anything else, or none, a fusion core.
enum class Type : std::uint8_t { kCore, kOil, kCoolant, kItem };

inline Type ParseType(std::string_view text) { return text == "coolant" ? Type::kCoolant : text == "oil" ? Type::kOil : Type::kCore; }

// The HUD meter's word for it, and the messages'.
inline const char* MeterName(Type type) { return type == Type::kCoolant ? "COOLANT" : type == Type::kOil ? "OIL" : "FUSION CORE"; }
// FusionFramework's icon for it: the fusion core is power armor's own (hud.fusioncore's art).
inline const char* IconKey(Type type) { return type == Type::kCoolant ? "fuel.coolant" : type == Type::kOil ? "fuel.oil" : "fuel.core"; }
inline const char* Noun(Type type) { return type == Type::kCoolant ? "coolant" : type == Type::kOil ? "oil" : "fusion core"; }

// A full core lasts this long at full load in a vehicle whose catalog `fuel_rate` is 1 (a car).
inline constexpr float kCoreSeconds = 30.0F * 60.0F;
// The share of full load an idling engine draws.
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
// unit lasts a car 3 minutes at full load.
inline constexpr int kTank = 10;

// The whole units a tank of `size` units at `charge` has room for.
inline int TankSpace(double charge, int size = kTank)
{
    return std::clamp(static_cast<int>(std::floor((1.0 - charge) * size + 1e-6)), 0, size);
}

// The charge crossed kLowCharge on the way down this frame.
inline bool TurnedLow(double before, double after) { return before > kLowCharge && after <= kLowCharge && after > 0.0; }

}
