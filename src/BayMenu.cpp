// Engine-free (no pch): only Fusion UI and the view.
#include "BayMenu.h"
#include "UiText.h"

#include "fusionui/FusionUI.h"
#include "fusionui/fo4/Style.h"
#include "fusionui/screens/Workbench.h"

#include <algorithm>
#include <array>
#include <format>
#include <mutex>
#include <optional>
#include <utility>

namespace vehicles::baymenu {
namespace {
namespace workbench = fusionui::screens::workbench;
namespace fo4 = fusionui::fo4;

workbench::Recipe RecipeOf(const menu::Option& option)
{
    workbench::Recipe recipe{.name = option.label, .enabled = option.enabled, .description = option.note};
    // A row the player can build says nothing over its price unless it is free; otherwise why it cannot be built.
    if (!option.enabled || option.needs.empty()) recipe.status = option.cost;
    for (const auto& need : option.needs)
        recipe.requirements.push_back({.label = need.label, .value = std::format("{}/{}", need.have, need.need), .missing = need.have < need.need, .icon = need.icon});
    if (!option.perk.empty()) recipe.requirements.push_back({.label = option.perk, .missing = option.perkMissing});
    return recipe;
}

// The stats box's rows: compared where the option weighs a change (a vehicle mod) against what is fitted.
std::vector<workbench::Stat> StatsOf(const menu::Option& option)
{
    std::vector<workbench::Stat> out;
    for (const auto& stat : option.stats)
        out.push_back({.label = stat.label, .value = stat.value, .amount = stat.amount, .compared = stat.before.has_value(), .before = stat.before.value_or(0.0F),
                       .higherIsBetter = stat.higherIsBetter, .decimals = stat.decimals, .icon = stat.icon, .labelIcon = stat.labelIcon});
    return out;
}

std::mutex lock;
std::optional<View> pending;
std::optional<menu::Page> refreshed;
Shown shown;
void (*build)(int) = nullptr;
// A build asked for and its page not back yet (SetPage).
bool building = false;

// Whether a key or button that builds is still held: Enter, E (also the activate key that opened the terminal), A, the mouse.
bool BuildKeyHeld()
{
    return ImGui::IsMouseDown(ImGuiMouseButton_Left) || std::ranges::any_of(std::array{ImGuiKey_Enter, ImGuiKey_KeypadEnter, ImGuiKey_E, ImGuiKey_GamepadFaceDown}, [](ImGuiKey k) { return ImGui::IsKeyDown(k); });
}

class Menu final : public fusionui::Client {
public:
    void OnContextCreated(const fusionui::FrameContext&) override { fo4::InitContext(); }

    bool PrepareAppearance() override
    {
        Take();
        menu::ApplyLook(view_.look);
        return false;
    }

    void Draw(const fusionui::FrameContext&) override
    {
        Take();
        workbench::View view{.title = view_.bay, .corner = i18n::Text("Garage"), .requirementsTitle = i18n::Text("HAVE / NEED")};
        std::vector<std::vector<workbench::Stat>> stats;
        for (const auto& option : view_.page.options) {
            view.recipes.push_back(RecipeOf(option));
            stats.push_back(StatsOf(option));
        }
        const std::string buildLabel = i18n::Text("Build"), backLabel = i18n::Text("Back");
        const std::array<fo4::Hint, 2> hints{{{FUSIONUI_PAD_A, "Enter", buildLabel.c_str()}, {FUSIONUI_PAD_B, "Tab", backLabel.c_str()}}};
        view.hints = hints;
        fo4::BeginMenu("##b21veh-bay", 0.0F, fo4::kFo4Stage);
        const auto nav = fo4::ReadNav();
        const auto result = workbench::Workbench(view, {.title = i18n::Text("STATS"), .rows = stats}, list_, nav);
        fo4::EndMenu();
        if (result.back || result.hint == 1) {
            Publish({});
            fusionui::Close(*this);
            return;
        }
        Publish({list_.Selected(), result.previewX, result.previewY, result.previewSize});
        // A row that cannot be built asks too, so the build says why on it and in the log (BuildAtBayChosen).
        const bool asked = list_.Selected() >= 0 && list_.Selected() < static_cast<int>(view.recipes.size()) && (result.craft || result.hint == 0 || nav.accept);
        // One build a press (a held key once built 16 Rowboats in 5 s): after one, the keys are let go and its page is
        // back before the next. Opened by E, which also builds, the menu waits for it to be let go too.
        if (asked && armed_ && build && StartBuild()) {
            armed_ = false;
            build(list_.Selected());
        }
        if (!BuildKeyHeld()) armed_ = true;
    }

private:
    static void Publish(Shown now)
    {
        const std::scoped_lock guard(lock);
        shown = now;
    }

    static bool StartBuild()
    {
        const std::scoped_lock guard(lock);
        return !std::exchange(building, true);
    }

    void Take()
    {
        const std::scoped_lock guard(lock);
        if (pending) {
            view_ = std::move(*pending);
            pending.reset();
            refreshed.reset();
            list_ = {};
            armed_ = false;
            building = false;
        }
        if (refreshed) view_.page = std::move(*std::exchange(refreshed, std::nullopt));
    }

    View view_;
    fo4::ListModel list_;
    bool armed_ = false;
};

Menu menu;
}

void Register(void (*onBuild)(int option))
{
    build = onBuild;
    fusionui::Register(menu, {.name = "B21_Vehicles Bay Terminal", .modal = true, .pausesGame = false});
}

void Open(View view)
{
    {
        const std::scoped_lock guard(lock);
        pending = std::move(view);
    }
    fusionui::Open(menu);
}

void SetPage(menu::Page page)
{
    const std::scoped_lock guard(lock);
    refreshed = std::move(page);
    building = false;
}

Shown Model()
{
    // Closed by anything else (a load, the game's own menus) the menu publishes nothing more.
    if (!fusionui::IsOpen(menu)) return {};
    const std::scoped_lock guard(lock);
    return shown;
}

}
