#pragma once

struct FUSIONHUD_Actor;

// The health of the vehicle an enemy rides, under their health bar ([Vehicles] bVehicleHealthBar): drawn by Fusion HUD
// where it is loaded and takes it, by VehicleUi.h's TargetBar where Fusion HUD is not loaded (HealthBarRules.h). Main
// thread. The player's own vehicle has one only with bOwnVehicleHealthBar, and only Fusion HUD draws it.
namespace vehicles::healthbar {
void SetEnabled(bool on, bool own);
// Every frame.
void Frame();
// The Fusion HUD provider's `actor`: the vehicle an actor rides.
void Answer(void* user, const void* actor, FUSIONHUD_Actor* out);
}
