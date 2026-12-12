#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace RE { class TESObjectREFR; }

// Fusion Map, when installed: an airship's planned route on its map, and the destination pick that plans one, over
// Fusion Map's public route message (its contract is copied into MapLink.cpp). The ship's own marker is its owned
// vehicle marker (Owned.cpp). Main thread.
namespace vehicles::maplink {
struct Destination {
    std::uint32_t world = 0;  // the runtime FormID of its worldspace
    float x = 0, y = 0;
    std::optional<float> z;   // only when a location was picked
    std::string name;
};

bool Installed();
// The line from the ship to `to`; Fusion Map does not save it, so it is re-sent after a load.
void ShowRoute(const RE::TESObjectREFR& ship, const Destination& to);
void HideRoute(std::uint32_t ship);
// Opens the map to choose a destination; `chosen` gets the pick, or none when it was cancelled.
void PickDestination(std::string_view label, std::function<void(std::optional<Destination>)> chosen);
}
