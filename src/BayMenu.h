#pragma once

#include "VehicleMenu.h"

#include <string>

// A workshop bay's build terminal (helipad, carport, pier): Fusion UI's crafting bench (fusionui::screens::workbench), as
// FO4's chemistry and cooking stations: the vehicles the bay builds in a list, the selected one's model beside it
// (Repair.cpp draws it there from Shown), its price under that, red where the player is short. Engine-free: Repair.cpp
// fills the page and builds the pick.
namespace vehicles::baymenu {

struct View {
    std::string bay;
    // A row per vehicle, as RepairRules.h DescribeBuild writes it: a disabled row's `cost` says why.
    menu::Page page;
    ui::Look look;
};

// kGameDataReady. `build` runs on the render thread with the chosen row; the menu stays open.
void Register(void (*build)(int option));
// Any thread.
void Open(View view);
// Any thread: the page again after a build.
void SetPage(menu::Page page);

// The row whose model the menu shows and where: the screen's share from its top left and of its height. `option` is -1
// while the menu is closed. Any thread.
struct Shown {
    int option = -1;
    float x = 0, y = 0, size = 0;
};
Shown Model();

}
