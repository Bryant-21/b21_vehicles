#pragma once

#include "SkidRules.h"
#include "WakeRules.h"

// Tyre marks: dark strips on the ground behind skidding wheels (SkidRules.h has the rules). Each vehicle's are a fixed
// ring of chunk meshes, clones of Meshes\B21_Vehicles\TyreMark.nif under the cell's 3D, whose vertices the renderer is
// handed afresh as a strip grows or fades (BSGraphics::Renderer::CreateTriShape). A boat's foam wake is drawn the same
// way from Meshes\B21_Vehicles\WakeFoam.nif (WakeRules.h). Main thread only.
namespace vehicles::marks {

// One lane's ground this frame (game units, world space).
struct Contact {
    bool down = false;
    Vec3 at, normal{0, 0, 1};
    float intensity = 0;
    skid::Surface surface = skid::Surface::kHard;
};

// B21_Vehicles.toml bTyreMarks; off clears every tyre mark (the foam is not one).
void SetEnabled(bool on);
bool Enabled();
// Each driven frame of a vehicle that leaves marks: its lanes' strips grow where they skid (`contacts` follow `lanes`).
void Lay(std::uint32_t vehicle, RE::TESObjectCELL* cell, const std::vector<skid::Lane>& lanes, const std::vector<Contact>& contacts);
// Each driven frame of a boat: its foam strips grow at `heads` (none: they end). Each point drifts on as its head's did.
void LayFoam(std::uint32_t vehicle, RE::TESObjectCELL* cell, const std::vector<wake::FoamHead>& heads);
// Every frame: the marks age and the old ones fade out.
void Tick(float delta);
// A load: every mark goes.
void Clear();
}
