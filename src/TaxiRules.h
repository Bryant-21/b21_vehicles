#pragma once
#include "fusionframework/contracts/FusionWorld.h"
#include <algorithm>
#include <optional>
#include <span>
#include <vector>

namespace vehicles::taxi {
struct Waypoint { float x, y; };

inline std::uint32_t RegionAt(std::span<const FusionWorld_Region> regions, std::uint32_t world, int x, int y)
{
    const auto source = std::ranges::find(regions, world, &FusionWorld_Region::world);
    if (source == regions.end()) return 0;
    for (const auto& region : regions) {
        const int u = x + source->x - region.x, v = y + source->y - region.y;
        if (u >= region.west && u < region.east && v >= region.south && v < region.north) return region.world;
    }
    return 0;
}

// Trees and pad furniture can support the fuselage before any wheel touches down.
inline bool AtPad(float& settled, float distance, float height, float speed, float delta)
{
    settled = distance <= 512 && height >= -128 && height <= 512 && speed < 0.5F ? settled + delta : 0;
    return settled >= 2.0F;
}

inline std::optional<Waypoint> Edge(const FusionWorld_Region& a, const FusionWorld_Region& b)
{
    const int left = std::max(a.x + a.west, b.x + b.west), right = std::min(a.x + a.east, b.x + b.east);
    const int bottom = std::max(a.y + a.south, b.y + b.south), top = std::min(a.y + a.north, b.y + b.north);
    // Aim through the middle of a shared edge and beyond the crossing threshold.
    constexpr float cell = 4096.0F;
    if (left == right && bottom < top)
        return Waypoint{(left - a.x + (left == a.x + a.east ? 2 : -2)) * cell, ((bottom + top) * 0.5F - a.y) * cell};
    if (bottom == top && left < right)
        return Waypoint{((left + right) * 0.5F - a.x) * cell, (bottom - a.y + (bottom == a.y + a.north ? 2 : -2)) * cell};
    return {};
}

inline std::optional<Waypoint> Next(std::span<const FusionWorld_Region> regions, std::uint32_t from, std::uint32_t to)
{
    const auto end = std::ranges::find(regions, to, &FusionWorld_Region::world);
    if (from == to || end == regions.end()) return {};
    std::vector<const FusionWorld_Region*> queue{&*end};
    for (std::size_t i = 0; i < queue.size(); ++i)
        for (const auto& candidate : regions) {
            if (std::ranges::contains(queue, &candidate)) continue;
            const auto edge = Edge(candidate, *queue[i]);
            if (!edge) continue;
            if (candidate.world == from) return edge;
            queue.push_back(&candidate);
        }
    return {};
}
}
