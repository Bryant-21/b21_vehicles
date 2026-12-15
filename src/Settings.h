#pragma once

#include "UiLook.h"
#include "Vehicles.h"

#include "fusionframework/Config.h"

#include <string_view>

namespace vehicles::settings {
// Every [Vehicles] setting, read the same at the start of the game and on a change in the page.
Settings Read(const fusionframework::config::Document& document);
// [General] sLogLevel.
void SetLogLevel(const fusionframework::config::Document& document);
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
