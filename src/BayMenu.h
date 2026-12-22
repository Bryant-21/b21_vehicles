#pragma once

#include "VehicleMenu.h"

#include <optional>
#include <string>
#include <vector>

// A garage's terminal (helipad, carport, motor pool, pier, or one on its own; the airship's mooring tower and shipyard): Fusion UI's crafting
// bench (fusionui::screens::workbench), as FO4's workbenches: tabs to buy a vehicle, modify or store one parked near, recall or board one, the
// tab's rows in a list, the selected one's model beside it (Repair.cpp draws it there from Shown), its price, red where the
// player is short. Engine-free: Repair.cpp fills the pages and does what is picked.
namespace vehicles::baymenu {

enum class Tab : std::uint8_t { kBuy, kModify, kStore, kRecall, kBoard };

// A slot of the vehicle being modified and its options, the fitted one marked by its `detail`.
struct Slot {
    std::string name, fitted;
    menu::Page page;
};

// The vehicle being modified; `stats` as it stands.
struct Vehicle {
    std::string name;
    std::vector<Stat> stats;
    std::vector<Slot> slots;
};

struct Pages {
    // A row per vehicle, as RepairRules.h DescribeBuild writes it: a disabled row's `cost` says why.
    menu::Page buy;
    // The player's vehicles parked near, and the one picked of them.
    menu::Page parked;
    std::optional<Vehicle> vehicle;
    // The ones parked near and the ones stored here, which have a `detail`.
    menu::Page storage;
    // The player's vehicles the terminal brings back.
    menu::Page recalls;
    // The aircraft in a shipyard's docks, to board.
    menu::Page board;
};

struct View {
    std::string bay;
    std::vector<Tab> tabs;
    Pages pages;
    ui::Look look;
};

// What the menu has selected, or had picked: `row` of the tab, and on the Modify tab of that vehicle the slot and its
// option; -1 for none.
struct Pick {
    Tab tab = Tab::kBuy;
    int row = -1, slot = -1, option = -1;
    int catalogIndex = -1;
    int OptionIndex() const { return catalogIndex >= 0 ? catalogIndex : option; }
    bool operator==(const Pick&) const = default;
};

// kGameDataReady. `picked` runs on the render thread; the menu stays open until SetPages answers. A Modify pick without
// a slot asks for that vehicle's page.
void Register(void (*picked)(Pick pick));
// Any thread.
void Open(View view);
// Any thread: the pages again after a pick.
void SetPages(Pages pages);
// Any thread.
void Close();

// The selection whose model the menu shows and where: the screen's share from its top left and of its height. No row
// while the menu is closed. Any thread.
struct Shown {
    Pick pick;
    float x = 0, y = 0, size = 0;
};
Shown Model();

}
