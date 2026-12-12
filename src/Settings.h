#pragma once

#include "UiLook.h"

#include <string_view>

namespace vehicles::settings {
// The Fusion settings page (MOD SETTINGS > Fusion > Vehicles) over B21_Vehicles.toml; call at data ready.
void RegisterPage();
// [Vehicles] bRayCastWheels as the file has it now: a vehicle reads it each time it is built.
bool RayCastWheels();
// [Vehicles] bPaintCost as the file has it now: a repaint costs adhesive and oil (GarageRules.h PaintCharges).
bool PaintCost();
// Fusion HUD's [Status] sDistanceUnits is "imperial" (FusionHUD.toml, which its settings page writes; read again at
// most once a second, so a change there shows at once). Metric without Fusion HUD.
bool ImperialUnits();
// Any thread: the shared game style's family (fusionui::gamestyle::Current), scheme and highlight (FusionUI.toml
// [Style] re-read at most once a second), with or without Fusion HUD.
ui::Look HudLook();
}
