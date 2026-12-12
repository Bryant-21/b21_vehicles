#pragma once

#include "RepairRules.h"
#include "VehicleMenu.h"

#include <cstddef>
#include <vector>

namespace RE {
class TESFurniture;
class TESObjectREFR;
}

// Repairing a vehicle (rules: RepairRules.h): with B21_CND's repair kits (a soft dependency: B21_CND.esp's RepairKit
// 000800 and ImprovedRepairKit 000801, looked up at runtime) or with scrap, FO4's own components with junk counting for
// what it scraps into. A wreck is rebuilt, its own model back, for one full repair at once. The vehicle menu's Repair
// entry (Register) shows the Page and calls Apply. Restore, on a placed vanilla wreck (a catalog's `hulks`), turns it
// into a working vehicle, painted the hulk's colour, for more scrap and, for some, Fusion Cores. The other Restore,
// on a vehicle painted post-war (GarageRules.h Prewar), repaints it pre-war for paint cans, acid and coolant. Main thread.
namespace vehicles::repair {
// kGameDataReady, after vehicles::Load: the vehicle menu's Repair entry, shown on a damaged vehicle or a wreck, and
// Restore, shown on a world wreck (a precombined one, which has no pick of its own, is aimed at by its bounds).
void Register();
// vehicles::Load, from [Vehicles] fRestoreCost: scales RestoreBill.
void SetRestoreScale(float scale);
// From [Vehicles] bPrecombinedWrecks: off, a precombined wreck is no Wreck, so it gets no prompt at all.
void SetPrecombined(bool on);
enum class RestoreWrecks { kAll, kBikes, kNone };
// From [Vehicles] sRestoreWrecks: all, bikes or none; anything else is all.
void SetRestoreWrecks(std::string_view which);
// The vehicle a placed vanilla wreck stands for: one of the catalogs' hulks, not disabled or deleted. A precombined one
// is restored beside itself (it cannot be hidden) and aimed at by its bounds (Repair.cpp).
RE::TESFurniture* Wreck(RE::TESObjectREFR& wreck);
// Its Wreck, when sRestoreWrecks lets that vehicle be restored.
RE::TESFurniture* Restorable(RE::TESObjectREFR& wreck);
// A workshop bay's terminal (helipad, carport, pier), on E: the build menu of the vehicles it builds (BayMenu.h).
void OpenBayTerminal(RE::TESObjectREFR& bay);
// Each frame (main thread): the bay terminal's selected vehicle in 3D beside its list, while the menu is open.
void UpdateBayModel();
// Its health as a share of full (0 a wreck), for a bar; 1 with health off or for anything but a vehicle.
float Condition(const RE::TESObjectREFR& vehicle);
// The Repair page for `vehicle` now: its condition (Status), then a row per way (Describe): each B21_CND kit (when
// B21_CND is loaded), then scrap. Empty with health off or for anything but a vehicle.
menu::Page Page(RE::TESObjectREFR& vehicle);
// Repairs with Page(vehicle).options[option]: takes what it costs and restores the health. False, with nothing taken, when it
// is not possible (any more).
bool Apply(RE::TESObjectREFR& vehicle, std::size_t option);
// Customize's repaint bill (GarageRules.h kPaintAdhesive, kPaintOil): its lines with what the player holds, junk
// counting for what it scraps into.
std::vector<menu::Need> PaintNeeds();
// Takes that bill from the player, as a workbench takes scrap. False, with nothing taken, when the player is short.
bool PayPaint();
// Scrap vehicle's refund: ScrapRefund of what restoring or building it costs now (RestoreBill at fRestoreCost).
Bill ScrapRefundOf(const RE::TESFurniture& vehicle);
// Gives `bill` to the player as the parts' scrap items.
void GiveToPlayer(const Bill& bill);
}
