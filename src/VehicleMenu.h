#pragma once

#include "StatRules.h"
#include "UiLook.h"

#include <cstdint>
#include <string>
#include <vector>

// The vehicle menu (R on foot at a vehicle): Fusion UI in Fusion HUD's style, drawn with the shared screen kit in every
// family: the entries in a titled box and an entry's page (Customize's rows, Rename's field, another feature's options)
// in a second one beside it, the hint bar at the style's bottom position.
// Engine-free: Garage.cpp fills the view and gets the picks back.
namespace vehicles::menu {

// One thing an option needs and how much of it the player has: a line under the rows, red while short.
struct Need {
    std::string label;
    std::uint32_t need = 0, have = 0;
    std::string icon;  // a Fusion UI icon key before the label (caps, ammo, a fusion core); empty: none
};

// A Customize row: a value stepped left and right; while it is selected, what a step costs (`needs`) under the rows.
struct Row {
    std::string label;
    std::vector<std::string> values;
    int index = 0;
    std::vector<Need> needs;
};

// A row of an options page (Repair's): `cost` (what it does) right of the label; while it is selected, its `needs` and
// `note` under the rows. A disabled one is dimmed and not taken.
struct Option {
    std::string label, cost;
    std::vector<Need> needs;
    std::string note;
    // A perk it asks for (the bay terminal's requirement row), red while the player lacks it.
    std::string perk;
    bool perkMissing = false;
    bool enabled = true;
    // A build terminal's stats box under the card, a stat a row (VehicleStats).
    std::vector<Stat> stats;
};

// An options page: `status` above its rows (Repair's: the vehicle's condition).
struct Page {
    std::string status;
    std::vector<Option> options;
};

enum class Kind : std::uint8_t {
    kPick,       // closes the menu, then runs
    kCustomize,  // View::rows
    kRename,     // a text field
    kOptions,    // Entry::page; taking an option keeps the menu open
};

struct Entry {
    std::string label;
    Kind kind = Kind::kPick;
    Page page;
};

struct View {
    // The vehicle's own name (Rename's hint, and the title with no name of the player's) and the player's.
    std::string ownName, name;
    std::vector<Entry> entries;
    std::vector<Row> rows;
    // Fusion HUD's style and colours (settings::HudLook).
    ui::Look look;
};

// Render thread. `pick` runs once the menu has closed.
struct Handlers {
    void (*pick)(int entry) = nullptr;
    void (*change)(int row, int value) = nullptr;
    void (*rename)(std::string name) = nullptr;
    void (*take)(int entry, int option) = nullptr;
};

// Render thread, from a client's PrepareAppearance: Fusion HUD's scheme, highlight and family, which are process-wide, so
// a client that never sets them draws in whatever the last one set.
void ApplyLook(const ui::Look& look);

// kGameDataReady.
void Register(Handlers handlers);
// Any thread.
void Open(View view);
// Any thread: entry `entry`'s page after an option was taken.
void SetPage(int entry, Page page);
// Any thread: Customize's row `row` set to `index` (a step refused: back where it was; -1 keeps it) with `needs`.
void SetRow(int row, int index, std::vector<Need> needs);
// Any thread: closes the menu (an entry whose option ended it: Restore, its wreck gone).
void Close();

}
