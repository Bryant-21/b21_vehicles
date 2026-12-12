#pragma once

#include "fusionframework/CoSave.h"

namespace RE { class PlayerCharacter; }

// Badly damaged vehicles burn (rules: FireRules.h): each one below the critical share of its health carries a placed
// vanilla fire, which brings its own crackle, moved with the chassis. Which fire belongs to which vehicle is kept in
// the co-save, as the headlights are. Main thread, except the co-save handler.
namespace vehicles::fire {
// [Vehicles] fCriticalFire, 0..1; 0 puts every fire out and lights none.
void SetShare(float share);
// Plugin load, for fusionframework::cosave::Add.
fusionframework::cosave::Handler CoSave();
// Every frame: lights the vehicles in range that have fallen under the share, keeps each fire on its vehicle and puts
// out the ones that are repaired, burnt out or gone.
void Frame(RE::PlayerCharacter& player, float delta);
}
