#pragma once
#include "fusionframework/contracts/FusionWorld.h"
#include <algorithm>
#include <optional>
#include <span>

namespace vehicles::taxi {
struct Waypoint { float x, y; };

// Trees and pad furniture can support the fuselage before any wheel touches down.
inline bool AtPad(float& settled, float distance, float height, float speed, float delta)
{
    settled = distance <= 512 && height >= -128 && height <= 512 && speed < 0.5F ? settled + delta : 0;
    return settled >= 2.0F;
}

// The worlds lie on one map with open country between them, so a flight simply heads for the middle of the other world.
// Every crossing on the way changes the local coordinates and asks again.
inline std::optional<Waypoint> Next(std::span<const FusionWorld_Region> regions, std::uint32_t from, std::uint32_t to)
{
    const auto a = std::ranges::find(regions, from, &FusionWorld_Region::world), b = std::ranges::find(regions, to, &FusionWorld_Region::world);
    if (from == to || a == regions.end() || b == regions.end()) return {};
    constexpr float cell = 4096.0F;
    return Waypoint{(b->x - a->x + (b->west + b->east) * 0.5F) * cell, (b->y - a->y + (b->south + b->north) * 0.5F) * cell};
}
}
