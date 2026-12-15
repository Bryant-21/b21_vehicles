#pragma once

#include "VehicleRules.h"

#include <vector>

// The aiming arc: FO4's own grenade arc (Demolition Expert's), drawn along a path of the plugin's (Trajectory.cpp).
// Main thread.
namespace vehicles::trajectory {
// Draws the arc along `path` (world, from its start), the end marker at its last point. Fewer than two points, or a
// path with no way across the ground, hides it. With `blast` (game units) the marker is that wide a radius and the arc is
// thick enough to see at its far end too.
void Show(RE::TESObjectCELL* cell, const std::vector<Vec3>& path, float blast = 0);
void Hide();
}
