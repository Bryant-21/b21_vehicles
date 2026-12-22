#pragma once

#include "VehicleMenu.h"
#include "VehicleRules.h"

#include "fusionframework/CoSave.h"

#include <functional>
#include <string>
#include <vector>

// The vehicle menu (R on foot at a vehicle, beside E's Drive; GarageRules.h): Customize (the horn, the drive), Rename and the trunk (the reference's own inventory, opened in the container menu, up to the catalog's
// `trunk` weight; a wreck keeps it and is searched). Customize and Rename are kept per vehicle reference in the co-save.
namespace vehicles::garage {

inline constexpr char kPrimeHelmet[] = "B21Veh_PrimeHelmet";

// Another feature's options page: its status, then rows (`cost` right of the label; the selected one's needs and note
// under them).
using MenuPage = menu::Page;

// Another feature's vehicle menu entry, after Customize, Rename and Trunk (Repair). `shown` is asked as the crosshair
// reaches anything activatable and as the menu opens; on a reference that is not a vehicle (a world wreck: Restore; a
// pump: Collect) the menu has only these entries and its prompt reads R) and that entry's label, or R) Salvage with several;
// a lone entry with `chosen` runs at once, without the menu. Picking it either closes the menu and runs
// `chosen`, or shows `page` beside the list (read as the menu opens and again after an option is taken) and runs
// `take` with the option's index, the menu staying open. Main thread, all of them. Add at kGameDataReady.
// `vehicle`: a reference it shows on reads as a vehicle, R) Vehicle and always the menu (a rail provider's train).
struct MenuEntry {
    std::string label;
    std::function<bool(RE::TESObjectREFR&)> shown;
    std::function<void(RE::TESObjectREFR&)> chosen;
    std::function<MenuPage(RE::TESObjectREFR&)> page;
    std::function<bool(RE::TESObjectREFR&, std::size_t)> take;
    bool vehicle = false;
};
void AddMenuEntry(MenuEntry entry);
// From a `take`: why the option was refused, shown on its row of the page read next (the open menu hides HUD notices).
void Refuse(std::string why);

// vehicles::Load: the R prompt, the menu and the trunk's weight limit.
void Install();
// Each frame (main thread): repaints customized vehicles and trailers whose 3D (re)loaded.
void Update();
// Whether `vehicle` is disabled only while a repaint reloads its 3D (main thread): it is back within a few frames.
bool Reloading(const RE::TESObjectREFR& vehicle);
// Enables a disabled `vehicle` once its old 3D is gone, then settles its new one.
void BringBack(RE::TESObjectREFR& vehicle);
// Whether the menu has anything for `vehicle` (main thread), and opens it.
bool HasMenu(RE::TESObjectREFR& vehicle);
void ShowMenu(RE::TESObjectREFR& vehicle);
// The index in its catalog `paints` of the paint `vehicle` wears: 0 (its own) if never painted or no longer listed.
std::size_t PaintIndex(const RE::TESObjectREFR& vehicle);
// Paints `vehicle` with its catalog paint `index` and keeps it; one not loaded yet is painted as its 3D loads. Main
// thread.
void SetPaint(RE::TESObjectREFR& vehicle, std::size_t index);
// The same for its trailer's paints.
std::size_t TrailerPaintIndex(const RE::TESObjectREFR& vehicle);
void SetTrailerPaint(RE::TESObjectREFR& vehicle, std::size_t index);
// Puts `paint` on a model that has never been drawn (the garage terminal's preview, a mod's part), at once. Main thread.
void PaintModel(RE::NiAVObject& model, const Paint& paint);
// The name the player gave `vehicle` (Rename), else its paint's, else its own: what its prompt, the driving HUD, the menu and map or
// compass markers show. Main thread.
std::string DisplayName(const RE::TESObjectREFR& vehicle);
// The name the player gave it, else its paint's; empty: none. Any thread.
std::string CustomName(const RE::TESObjectREFR& vehicle);
// The horn chosen for `vehicle`; none: its own.
RE::BGSSoundDescriptorForm* Horn(const RE::TESObjectREFR& vehicle);
// The drive layout chosen for `vehicle` (Customize's Drive row); kOwn: its catalog's. Any thread.
DriveLayout Drive(const RE::TESObjectREFR& vehicle);
// Opens `vehicle`'s trunk in the container menu (main thread).
void OpenTrunk(RE::TESObjectREFR& vehicle);
// Plugin load, for fusionframework::cosave::Add.
fusionframework::cosave::Handler CoSave();

}
