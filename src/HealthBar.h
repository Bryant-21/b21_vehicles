#pragma once

struct FUSIONHUD_Actor;
struct FUSIONHUD_EncounterSink;

// A hostile hull gets a named bar when targeted directly, or a second meter under the rider.
// The player's vehicle health stays on the speedometer.
namespace vehicles::healthbar {
void SetEnabled(bool on);
// Every frame.
void Frame();
// The Fusion HUD provider's `actor`: the vehicle an actor rides.
void Answer(void* user, const void* actor, FUSIONHUD_Actor* out);
void Encounters(void* user, FUSIONHUD_EncounterSink* sink);
// Confirmed player hit, including on the projectile thread.
void VehicleHit();
}
