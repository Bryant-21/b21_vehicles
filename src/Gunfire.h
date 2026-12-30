#pragma once

#include "VehicleRules.h"

// Mounted guns: a vehicle's turret and hull guns (Vehicles.cpp).
namespace vehicles::gunfire {
// One shot of `weapon`, as `projectile`, fired by `shooter` from `origin` along `direction` (unit), at `speed` game
// units/s instead of the projectile's (a bomb leaving with its plane). The shot's handle.
RE::ObjectRefHandle Launch(RE::TESObjectWEAP& weapon, RE::BGSProjectile& projectile, RE::TESObjectREFR& shooter, RE::TESObjectCELL* cell, Vec3 origin,
    Vec3 direction,
    std::optional<float> speed = std::nullopt);
// `explosion` goes off at `at`, the doing of `owner`.
void Explode(RE::BGSExplosion& explosion, RE::TESObjectCELL& cell, RE::TESObjectREFR* owner, RE::TESObjectREFR* spawner, Vec3 at, const Basis& facing);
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
// `normal`: the surface's there.
std::optional<std::pair<float, std::uint32_t>> PickBody(RE::TESObjectCELL* cell, Vec3 start, Vec3 end, std::uint64_t layers,
    Vec3* normal = nullptr);
// The same for the terrain and ground layers alone.
std::optional<float> PickGround(RE::TESObjectCELL* cell, Vec3 start, Vec3 end);
// What the player aims at: where the camera's line first meets the world (Pick), `range` out at most. The line is
// picked from level with `guns`, so nothing behind them counts. A driven vehicle's chassis is keyframed: its guns
// pass `keyframed` false so their own hull is not what they aim at.
Vec3 SightPoint(RE::TESObjectCELL* cell, Vec3 guns, float range, bool keyframed);
// `ridden`: a sound of the vehicle the player drives. It fades with distance as ever but plays alike in both ears: placed,
// one a hand's width off the listener's middle is all but in one ear, and on surround speakers one dead ahead is in the
// centre speaker alone.
void PlaySoundAt(RE::BGSSoundDescriptorForm* sound, const RE::NiPoint3& at, bool ridden = false);
// `output` for such a sound: itself when it places nothing, else a copy that fades as it does.
const RE::BSISoundOutputModel* RiddenModel(const RE::BSISoundOutputModel* output);
RE::BSSoundHandle StartSound(RE::BGSSoundDescriptorForm* sound, RE::NiAVObject* follow, bool ridden = false, std::uint16_t fadeInMs = 0);
// For a vehicle changing worlds: the engine ends the sounds that follow its old 3D, and the listener jumps to other
// coordinates. HoldSound plays `voice`, a playing `sound`, at the listener as loud as it was `distance` away, and returns
// that share of its full volume. It is heard everywhere until FollowSound gives it a place again, or it stops.
float HoldSound(RE::BSSoundHandle& voice, const RE::BGSSoundDescriptorForm* sound, float distance);
void FollowSound(RE::BSSoundHandle& voice, const RE::NiAVObject& node);
// Any loop flag (a compound sound: any of its layers').
bool Loops(const RE::BGSSoundDescriptorForm* sound);
}
