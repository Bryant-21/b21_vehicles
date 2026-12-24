#pragma once

#include <algorithm>

// A ship's shield (catalog `shield`): it takes hits before the hull does, and comes back once it has not been hit for a while.
// Pure rules; Vehicles.cpp keeps one Shield a vehicle for as long as the game runs, so a loaded save starts with it full.
namespace vehicles::shield {

struct Spec {
    float strength = 0;          // damage it takes before the hull does; 0 = no shield
    float delay = 6.0F;          // seconds without a hit before it charges
    float rechargeSeconds = 12;  // from empty to full
};

struct Shield {
    float charge = 0;  // at `hitAt`
    double hitAt = 0;  // seconds of play
};

inline Shield Full(const Spec& spec, double now) { return {spec.strength, now}; }

inline float Charge(const Shield& shield, const Spec& spec, double now)
{
    const auto charging = static_cast<float>(std::max(0.0, now - shield.hitAt - spec.delay));
    if (spec.rechargeSeconds <= 0) return charging > 0 ? spec.strength : shield.charge;
    return std::min(spec.strength, shield.charge + charging * spec.strength / spec.rechargeSeconds);
}

// Takes what it can of `damage`; what is left goes to the hull. Every hit holds the recharge off.
inline float Absorb(Shield& shield, const Spec& spec, float damage, double now)
{
    if (spec.strength <= 0 || damage <= 0) return damage;
    const float charge = Charge(shield, spec, now);
    const float taken = std::min(charge, damage);
    shield = {charge - taken, now};
    return damage - taken;
}

}
