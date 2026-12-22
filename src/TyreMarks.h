#pragma once

#include "SkidRules.h"
#include "WakeRules.h"

// Tyre marks: strips on the ground behind the wheels, prints where they roll on soft ground and dark where they skid (SkidRules.h
// has the rules); a tracked vehicle's are Meshes\B21_Vehicles\TrackMark.nif's link prints. Each vehicle's are a fixed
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
    std::uint32_t body = 0;
};

// B21_Vehicles.toml bTyreMarks; off clears every tyre mark (the foam is not one).
void SetEnabled(bool on);
bool Enabled();
// Each driven frame of a vehicle that leaves marks: its lanes' strips grow (`contacts` follow `lanes`; `tracked`: a tank's).
void Lay(std::uint32_t vehicle, RE::TESObjectCELL* cell, const std::vector<skid::Lane>& lanes, const std::vector<Contact>& contacts, bool tracked);
// Each driven frame of a boat: its foam strips grow at `heads` (none: they end). Each point drifts on as its head's did.
void LayFoam(std::uint32_t vehicle, RE::TESObjectCELL* cell, const std::vector<wake::FoamHead>& heads);
// Every frame: the marks age and the old ones fade out.
void Tick(float delta);
// A load: every mark goes.
void Clear();
}
