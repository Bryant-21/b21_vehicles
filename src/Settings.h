#pragma once

#include "UiLook.h"
#include "Vehicles.h"

#include "fusionframework/Config.h"

#include <string_view>

namespace vehicles::settings {
// Data/F4SE/Plugins/B21_Vehicles.toml, written from the shipped defaults when missing.
fusionframework::config::Store& Store();
// Every [Vehicles] setting, read the same at the start of the game and on a change in the page.
Settings Read(const fusionframework::config::Document& document);
// [General] sLogLevel.
void SetLogLevel(const fusionframework::config::Document& document);
// The Fusion settings page (MOD SETTINGS > Fusion > Vehicles) over B21_Vehicles.toml; call at data ready.
void RegisterPage();
// The driving controls on the Fusion Keybindings page, one hotkey per control and vehicle group, after moving keys the old
// Controls page saved; at data ready, before the vehicles load.
void RegisterControls();
// A vehicle group's keys as the Keybindings page has them now; a control the group lacks keeps its default. Any thread.
void ReadKeys(bindings::Profile& profile, bindings::Mode mode);
// [Vehicles] bRayCastWheels as the file has it now: a vehicle reads it each time it is built.
bool RayCastWheels();
// [Vehicles] bPaintCost as the file has it now: a repaint costs adhesive and oil (GarageRules.h PaintCharges).
bool PaintCost();
// [Vehicles] bModifyAnywhere as the file has it now: the vehicle menu's Modify entry (Repair.cpp OpenModifyHere).
bool ModifyAnywhere();
// Fusion HUD's [Status] sDistanceUnits is "imperial" (FusionHUD.toml, which its settings page writes; read again at
// most once a second, so a change there shows at once). Metric without Fusion HUD.
bool ImperialUnits();
// Any thread: the shared game style's family (fusionui::gamestyle::Current), scheme and highlight (FusionUI.toml
// [Style] re-read at most once a second), with or without Fusion HUD.
ui::Look HudLook();
}
