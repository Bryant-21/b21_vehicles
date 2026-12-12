#pragma once

#include "VehicleRules.h"

// Mounted guns: a vehicle's turret and hull guns (Vehicles.cpp).
namespace vehicles::gunfire {
// One shot of `weapon`, as `projectile`, fired by `shooter` from `origin` along `direction` (unit), at `speed` game
// units/s instead of the projectile's (a bomb leaving with its plane).
void Launch(RE::TESObjectWEAP& weapon, RE::BGSProjectile& projectile, RE::TESObjectREFR& shooter, RE::TESObjectCELL* cell, Vec3 origin,
    Vec3 direction,
    std::optional<float> speed = std::nullopt);
// The point `distance` down the camera's line of sight (world).
Vec3 CameraPoint(float distance);
// How far along start -> end (0..1) the first static, terrain, ground, tree or prop surface is, if there is one;
// with `keyframed`, keyframed bodies (ANIMSTATIC: parked vehicles, doors) count too; without `props`, props do not
// (the chase camera's: FO4's and Starfield's camera layers leave set dressing out); without `trees`, the tree layer
// does not either (the chase camera's: it never shortens for a tree, and most trees are on the static layer, see InTree).
std::optional<float> Pick(RE::TESObjectCELL* cell, Vec3 start, Vec3 end, bool keyframed = true, bool props = true, bool trees = true);
// The first hit from start -> end on a body of one of `layers` (bits by COL_LAYER): how far along (0..1) and the body.
// FO4's layer-masked pick (hknpBSCustomCollisionFilter::isCollisionEnabled) takes any body whose filter info has no
// group bits (its top 16 bits 0) whatever its layer, so each hit's own layer is checked and a stray one passed.
std::optional<std::pair<float, std::uint32_t>> PickBody(RE::TESObjectCELL* cell, Vec3 start, Vec3 end, std::uint64_t layers);
// The same for the terrain and ground layers alone.
std::optional<float> PickGround(RE::TESObjectCELL* cell, Vec3 start, Vec3 end);
// What the player aims at: where the camera's line first meets the world (Pick), `range` out at most. The line is
// picked from level with `guns`, so nothing behind them counts. A driven vehicle's chassis is keyframed: its guns
// pass `keyframed` false so their own hull is not what they aim at.
Vec3 SightPoint(RE::TESObjectCELL* cell, Vec3 guns, float range, bool keyframed);
void PlaySoundAt(RE::BGSSoundDescriptorForm* sound, const RE::NiPoint3& at);
RE::BSSoundHandle StartSound(RE::BGSSoundDescriptorForm* sound, RE::NiAVObject* follow);
// Any loop flag (a compound sound: any of its layers').
bool Loops(const RE::BGSSoundDescriptorForm* sound);
}
