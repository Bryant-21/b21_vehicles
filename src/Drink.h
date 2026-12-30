#pragma once

namespace RE { class PlayerCharacter; }

// How many alcoholic drinks are working on the player (DrinkRules.h Tally). Main thread.
namespace vehicles::drink {
// kGameDataReady.
void Install();
// [Vehicles] bDrunkDriving.
void SetEnabled(bool on);
// Before a load and on a new game: the drinks are not saved, so a loaded player still under the influence had one.
void Reset();
// Every frame, driving or not.
void Frame(RE::PlayerCharacter& player, float delta);
// 0 when off.
int Drinks();
}
