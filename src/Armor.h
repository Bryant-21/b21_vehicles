#pragma once

#include "PenetrationRules.h"
#include "VehicleRules.h"

#include <map>
#include <vector>

namespace RE {
class Actor;
class Explosion;
class Projectile;
class TESObjectREFR;
}

// Armor models (catalog `ballistics`; rules PenetrationRules.h, ArmorRules.h): a hit on a vehicle that has one is weighed
// against the plate it meets before the engine deals its damage. Vehicles without one never come here.
namespace vehicles::armor {
// Main thread, as the catalogs are read. `rounds`: their top-level `penetration`.
void SetRounds(const std::map<FormKey, ballistics::Round>& rounds);
// Each vehicle that is set up: from the first with an armor model on, hits are looked at.
void Use(const Config& config);
// Every frame: where the plates near the player are, and the ricochets since the last.
void Frame(float delta);
// Before another save loads.
void Reset();

// A shot (just launched) whose own round is not its PROJ's, WEAP's or AMMO's.
void Tag(RE::ObjectRefHandle shot, const ballistics::Round& round);
// Any thread: what `projectile` does to a track.
bool BreaksTrack(RE::Projectile& projectile, float distance);

// The projectile's thread, before Projectile::ProcessImpacts: the new impacts a plate stopped. Their collidee is taken off
// them, so the engine draws the impact and deals no damage; PutBack returns it afterwards.
struct Stopped {
    std::size_t impact;
    RE::ObjectRefHandle vehicle;
    std::uint32_t ref;
    // On the plate: what is behind it is safe.
    Vec3 at;
};
std::vector<Stopped> Judge(RE::Projectile& projectile);
void PutBack(RE::Projectile& projectile, const std::vector<Stopped>& stopped);

// Any thread: whether `blast`, or a swing of `attacker`'s, does its damage to `vehicle`.
bool LetsBlast(const RE::TESObjectREFR& vehicle, const RE::Explosion& blast);
bool LetsSwing(const RE::TESObjectREFR& vehicle, const RE::TESObjectREFR& attacker, float damage);
}
