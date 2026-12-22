#pragma once

#include "VehicleRules.h"

#include <unordered_set>

namespace vehicles::camp {

inline constexpr float kReach = 6000.0F;

// Both outcomes use up the marker. The bike itself lives in the game save, where it can be taken or scrapped.
inline bool RollBike(std::unordered_set<std::uint32_t>& visited, std::uint32_t marker, float roll)
{
    return visited.insert(marker).second && roll < 0.5F;
}

template <class Ground>
std::optional<Vec3> BikeSpot(const Box& box, Vec3 marker, Ground&& ground)
{
    const auto place = PlaceOn(box, ground, {});
    // A different floor or roof can be level but is not the pad picked for this camp.
    if (!place || std::abs(place->origin.z) > 60.0F) return std::nullopt;
    return marker + place->origin;
}

}
