#pragma once

#include "VehicleRules.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

// Ground effects, the engine-free half (Vehicles.cpp GroundFx spawns them): the dust a wheel or track kicks up on loose
// ground and the sparks a tank's tracks strike off hard ground, chosen by the FO4 material (BGSMaterialType name) under
// each lane. Speeds in km/h, times in seconds.
namespace vehicles::groundfx {

enum class Kind : std::uint8_t { kNone, kDust, kGrass, kSparks, kTyreSmoke };

// Loose ground throws dust and grass throws grass; hard ground (concrete, stone, brick, metal, and the roads the game
// names no material for: FO4 has no asphalt type) sparks under a track only; water, glass, wood and the rest give nothing.
inline Kind KindOf(std::string_view material, bool tracked)
{
    for (const char* pattern : {"*water*", "*puddle*"})
        if (GlobMatch(pattern, material)) return Kind::kNone;
    for (const char* pattern : {"*grass*", "*leaves*"})
        if (GlobMatch(pattern, material)) return Kind::kGrass;
    for (const char* pattern : {"*dirt*", "*sand*", "*gravel*", "*mud*"})
        if (GlobMatch(pattern, material)) return Kind::kDust;
    if (!tracked) return Kind::kNone;
    if (material.empty()) return Kind::kSparks;
    for (const char* pattern : {"*concrete*", "*stone*", "*brick*", "*metal*"})
        if (GlobMatch(pattern, material)) return Kind::kSparks;
    return Kind::kNone;
}

// Vanilla Fallout4 - Meshes.ba2 effects, played by path: the vertibird's light rotor-wash dust, a power-armoured
// sprint's grass, a bullet's ricochet sparks. Lifetimes are their impact data's.
struct Model {
    const char* path;
    float lifetime;
};

inline std::optional<Model> ModelOf(Kind kind)
{
    switch (kind) {
    case Kind::kDust: return Model{"Effects\\HoveringImpactDirtVbirdLite.nif", 0.5F};
    case Kind::kGrass: return Model{"Footsteps\\FootFXGrassLarge.nif", 0.25F};
    case Kind::kSparks: return Model{"Effects\\ImpactBallisticMetal.nif", 0.25F};
    case Kind::kTyreSmoke: return Model{"Effects\\MPSSmokeDustGeneric.nif", 1.5F};
    case Kind::kNone: return std::nullopt;
    }
    return std::nullopt;
}

// A skid counts as full speed. Dust has its own rate because burnouts share kFastSeconds.
inline constexpr float kDustRate = 0.25F;
inline constexpr float kLooseSeconds = 0.15F;

// A wheel can touch the landscape for a frame or two through a crack in a paved road.
inline bool DustReady(float& seconds, bool loose, float delta)
{
    seconds = loose ? std::min(kLooseSeconds, seconds + std::min(delta, kLooseSeconds / 3)) : 0.0F;
    return seconds >= kLooseSeconds;
}

inline constexpr float kMinKmh = 12, kFullKmh = 70, kSlowSeconds = 0.6F, kFastSeconds = 0.15F, kSmallScale = 0.35F, kLargeScale = 1.0F;
// Live effects across every vehicle at most (each counted for kLiveSeconds); none for a vehicle further than
// kMaxDistance (game units, about 60 m) from the player.
inline constexpr std::size_t kMaxLive = 24;
inline constexpr float kLiveSeconds = 1.5F, kMaxDistance = 4096;
// The [Vehicles] fGroundEffects slider's range: a rate scale; 0 turns dust and sparks off.
inline constexpr float kMaxIntensity = 2;

inline float Strength(float kmh, float slip)
{
    if (!(kmh >= kMinKmh)) return 0.0F;
    return std::clamp(std::max((kmh - kMinKmh) / (kFullKmh - kMinKmh), slip), 0.0F, 1.0F);
}

struct Puff {
    float interval;
    float scale;
};

// The dust a lane on loose ground throws at `kmh` and `slip`, `intensity` the player's slider.
inline std::optional<Puff> DustPuff(float kmh, float slip, float intensity)
{
    if (!(intensity > 0.0F) || !(kmh >= kMinKmh)) return std::nullopt;
    const float s = Strength(kmh, slip);
    const float interval = (kSlowSeconds + (kFastSeconds - kSlowSeconds) * s) / (kDustRate * std::min(intensity, kMaxIntensity));
    return Puff{interval, kSmallScale + (kLargeScale - kSmallScale) * s};
}

// A tank's track on hard ground: about one spark every 4 s per track at full speed (kSparksPerSecond), fewer slower.
inline constexpr float kSparksPerSecond = 0.25F;

// The chance a track sparks this frame of `delta` seconds (a Poisson rate, so it does not depend on the frame rate).
inline float SparkChance(float kmh, float delta, float intensity)
{
    const float rate = kSparksPerSecond * Strength(kmh, 0.0F) * std::clamp(intensity, 0.0F, kMaxIntensity);
    if (!(rate > 0.0F) || !(delta > 0.0F)) return 0.0F;
    return 1.0F - std::exp(-rate * delta);
}
}
