// Engine-free (no pch): only Fusion UI and the view.
#include "BayMenu.h"
#include "UiText.h"

#include "fusionui/Common.h"
#include "fusionui/FusionUI.h"
#include "fusionui/Keybindings.h"
#include "fusionui/fo4/Style.h"
#include "fusionui/fo76/Theme.h"
#include "fusionui/screens/Workbench.h"
#include "styles/Frames.h"

#include <algorithm>
#include <array>
#include <format>
#include <mutex>
#include <optional>
#include <span>
#include <utility>

namespace vehicles::baymenu {
namespace {
namespace workbench = fusionui::screens::workbench;
namespace fo4 = fusionui::fo4;
namespace frames = fusionui::styles::frames;
namespace draw = fusionui::styles::hudDraw;
namespace controls = fusionui::styles::controls;

constexpr const char *kKeyProvider = "B21_Vehicles", *kPreviousTab = "BayPreviousTab", *kNextTab = "BayNextTab";

std::string KeyCap(const char* id)
{
    const auto [key, modifiers] = fusionui::keys::CurrentHotkey(kKeyProvider, id);
    if (!key) return {};
    fusionui::keys::Binding binding;
    binding.key = fusionui::keys::FromKeyCode(key);
    binding.modifiers = modifiers;
    return fusionui::keys::ChordName(binding) + ")";
}

workbench::Recipe RecipeOf(const menu::Option& option)
{
    workbench::Recipe recipe{.name = option.label, .detail = option.detail, .enabled = option.enabled};
    // A row the player can build says nothing over its price unless it is free; otherwise why it cannot be built.
    if (!option.enabled || option.needs.empty()) recipe.status = option.cost;
    for (const auto& need : option.needs)
        recipe.requirements.push_back({.label = need.label, .value = std::format("{}/{}", need.have, need.need), .missing = need.have < need.need, .icon = need.icon});
    if (!option.perk.empty()) recipe.requirements.push_back({.label = option.perk, .missing = option.perkMissing});
    // The bench fits a description into one line, however small: the note goes under the needs instead, a row a line.
    constexpr float kNote = 17.0F, kNoteW = 248.0F;
    if (!option.note.empty() && !recipe.requirements.empty()) recipe.requirements.emplace_back();
    draw::WrapLines(kNote, kNoteW, option.note, false, [&](std::string_view line) { recipe.requirements.push_back({.label = std::string(line)}); });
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
std::optional<Pages> refreshed;
Shown shown;
void (*picked)(Pick) = nullptr;
// A pick asked for and its pages not back yet (SetPages).
bool waiting = false;

// Whether a key or button that picks is still held: Enter, E (also the activate key that opened the terminal), A, the mouse.
bool PickKeyHeld()
{
    return ImGui::IsMouseDown(ImGuiMouseButton_Left) || std::ranges::any_of(std::array{ImGuiKey_Enter, ImGuiKey_KeypadEnter, fusionui::fo4::AcceptKey(), ImGuiKey_GamepadFaceDown}, [](ImGuiKey k) { return ImGui::IsKeyDown(k); });
}

std::string TabName(Tab tab)
{
    switch (tab) {
    case Tab::kModify: return i18n::Text("Modify");
    case Tab::kStore: return i18n::Text("Store");
    case Tab::kRecall: return i18n::Text("Recall");
    case Tab::kBoard: return i18n::Text("Board");
    default: return i18n::Text("Buy");
    }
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
        fo4::BeginMenu("##b21veh-bay", 0.0F, fo4::kFo4Stage);
        const auto page = Page();
        auto& list = lists_[depth_];
        const auto* selected = list.Selected() >= 0 && list.Selected() < static_cast<int>(page.options.size()) ? &page.options[static_cast<std::size_t>(list.Selected())] : nullptr;
        workbench::View view{.title = Title(), .corner = i18n::Text("Garage"),
            .requirementsTitle = selected && selected->needs.empty() && selected->perk.empty() ? std::string{} : i18n::Text("HAVE / NEED")};
        std::vector<std::vector<workbench::Stat>> stats;
        for (const auto& option : page.options) {
            view.recipes.push_back(RecipeOf(option));
            stats.push_back(StatsOf(option));
        }
        const std::string pickLabel = PickLabel(), backLabel = i18n::Text("Back");
        const std::array<fo4::Hint, 2> hints{{{FUSIONUI_PAD_A, "Enter", pickLabel.c_str()}, {FUSIONUI_PAD_B, "Tab", backLabel.c_str()}}};
        view.hints = hints;
        const auto nav = fo4::ReadNav();
        const auto result = workbench::Workbench(view, {.title = i18n::Text("STATS"), .rows = stats}, list, nav);
        const int tab = Tabs(nav.dx);
        fo4::EndMenu();
        if (tab != tab_) {
            Publish({});
            TurnTo(tab);
            return;
        }
        if (result.back || result.hint == 1) {
            Publish({});
            if (depth_ == 0) return fusionui::Close(*this);
            --depth_;
            armed_ = false;
            return;
        }
        Pick now = Selected(list.Selected());
        if (now.option >= 0 && static_cast<std::size_t>(now.option) < page.options.size())
            now.catalogIndex = page.options[static_cast<std::size_t>(now.option)].catalogIndex;
        Publish({now, result.previewX, result.previewY, result.previewSize});
        // A row that cannot be taken asks too, so the answer says why on it and in the log (Repair.cpp).
        const bool asked = list.Selected() >= 0 && list.Selected() < static_cast<int>(view.recipes.size()) && (result.craft || result.hint == 0 || nav.accept);
        // One pick a press (a held key once built 16 Rowboats in 5 s): after one, the keys are let go and its pages are
        // back before the next. Opened by E, which also picks, the menu waits for it to be let go too.
        if (asked && armed_) {
            armed_ = false;
            if (now.tab == Tab::kModify && depth_ == 1) Descend();
            else if (picked && StartPick()) {
                opening_ = now.tab == Tab::kModify && depth_ == 0;
                picked(now);
            }
        }
        if (!PickKeyHeld()) armed_ = true;
    }

private:
    Tab Now() const { return view_.tabs.empty() ? Tab::kBuy : view_.tabs[static_cast<std::size_t>(tab_)]; }

    // The rows of the level shown: on the Modify tab the vehicles, the picked one's slots, then a slot's options.
    menu::Page Page() const
    {
        const auto& pages = view_.pages;
        if (Now() != Tab::kModify) return Now() == Tab::kBuy ? pages.buy : Now() == Tab::kStore ? pages.storage : Now() == Tab::kBoard ? pages.board : pages.recalls;
        if (depth_ == 0 || !pages.vehicle) return pages.parked;
        if (depth_ == 2) return pages.vehicle->slots[SlotRow()].page;
        menu::Page slots;
        for (const auto& slot : pages.vehicle->slots) slots.options.push_back({.label = slot.name, .cost = slot.fitted, .detail = slot.fitted, .stats = pages.vehicle->stats});
        return slots;
    }

    std::size_t SlotRow() const
    {
        const auto count = view_.pages.vehicle ? view_.pages.vehicle->slots.size() : 0;
        return std::min(static_cast<std::size_t>(std::max(0, lists_[1].Selected())), count ? count - 1 : 0);
    }

    std::string Title() const
    {
        if (Now() == Tab::kStore) return i18n::Text("Store a vehicle");
        if (Now() == Tab::kRecall) return i18n::Text("Recall a vehicle");
        if (Now() == Tab::kBoard) return i18n::Text("Board a docked aircraft");
        if (Now() == Tab::kBuy) return view_.bay;
        if (depth_ == 0 || !view_.pages.vehicle) return i18n::Text("Modify a vehicle");
        return depth_ == 1 ? view_.pages.vehicle->name : view_.pages.vehicle->slots[SlotRow()].name;
    }

    std::string PickLabel() const
    {
        if (Now() == Tab::kStore) {
            const auto& rows = view_.pages.storage.options;
            const auto row = static_cast<std::size_t>(std::max(0, lists_[0].Selected()));
            return i18n::Text(row < rows.size() && !rows[row].detail.empty() ? "Take out" : "Store");
        }
        if (Now() == Tab::kRecall) return i18n::Text("Recall");
        if (Now() == Tab::kBoard) return i18n::Text("Board");
        if (Now() == Tab::kBuy) return i18n::Text("Build");
        return depth_ == 2 ? i18n::Text("Fit") : i18n::Text("Select");
    }

    Pick Selected(int row) const
    {
        if (Now() != Tab::kModify || depth_ == 0) return {Now(), row};
        return {Now(), lists_[0].Selected(), depth_ == 1 ? row : lists_[1].Selected(), depth_ == 2 ? row : -1};
    }

    // The tab bar over the bench, in the style's own frame with its keys at the ends, as the barter window's; the tab they, `dx`
    // or a click turn to.
    int Tabs(int dx) const
    {
        const int count = static_cast<int>(view_.tabs.size());
        if (count < 2) return tab_;
        constexpr controls::Rect kBar{40.0F, 12.0F, 1200.0F, 42.0F};
        constexpr float kSize = 20.0F, kPitch = 160.0F, kPad = 18.0F, kKeyInset = 26.0F, kGlyph = 11.0F;
        const ImU32 ink = fusionui::fo76::theme::MenuInk();
        frames::Panel(kBar.x, kBar.y, kBar.width, kBar.height, ink, true);
        int to = tab_;
        for (int i = 0; i < count; ++i) {
            const auto name = frames::Caption(TabName(view_.tabs[static_cast<std::size_t>(i)]));
            const float middle = kBar.x + kBar.width / 2 + (static_cast<float>(i) - static_cast<float>(count - 1) / 2) * kPitch;
            const float width = draw::TextWidth(kSize, name) + 2 * kPad;
            const controls::Rect plate{middle - width / 2, kBar.y + 5.0F, width, kBar.height - 10.0F};
            const bool on = i == tab_, over = controls::Hover(plate);
            if (on) frames::Highlight(plate, ink);
            draw::Text(middle, draw::TextTop(plate.y, plate.height, kSize), kSize, name, on ? frames::OnHighlight(ink) : draw::Fade(ink, over ? 1.0F : 0.75F), fo4::Align::Center);
            if (over && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) to = i;
        }
        const float left = kBar.x + kKeyInset, right = kBar.x + kBar.width - kKeyInset;
        if (fusionui::common::ActiveDevice() == FUSIONUI_DEVICE_GAMEPAD) {
            fusionui::common::PadGlyph(fo4::Canvas(), draw::At(left, kBar.y + kBar.height / 2), draw::Px(kGlyph), FUSIONUI_PAD_LB, ink);
            fusionui::common::PadGlyph(fo4::Canvas(), draw::At(right, kBar.y + kBar.height / 2), draw::Px(kGlyph), FUSIONUI_PAD_RB, ink);
        } else {
            const float top = draw::TextTop(kBar.y, kBar.height, kSize, false);
            draw::Text(left, top, kSize, KeyCap(kPreviousTab), ink, fo4::Align::Center, false);
            draw::Text(right, top, kSize, KeyCap(kNextTab), ink, fo4::Align::Center, false);
        }
        const auto pressed = [](const char* id, ImGuiKey pad) { return fusionui::keys::HotkeyPressed(kKeyProvider, id) || ImGui::IsKeyPressed(pad, false) ? 1 : 0; };
        const int step = std::clamp(dx + pressed(kNextTab, ImGuiKey_GamepadR1) - pressed(kPreviousTab, ImGuiKey_GamepadL1), -1, 1);
        return to == tab_ ? (tab_ + step + count) % count : to;
    }

    void TurnTo(int tab)
    {
        tab_ = tab;
        depth_ = 0;
        lists_ = {};
        armed_ = opening_ = false;
    }

    // Into the list of what was picked; a slot's on its fitted option.
    void Descend()
    {
        ++depth_;
        lists_[depth_] = {};
        if (depth_ != 2) return;
        const auto& options = view_.pages.vehicle->slots[SlotRow()].page.options;
        const auto fitted = std::ranges::find_if(options, [](const menu::Option& option) { return !option.detail.empty(); });
        lists_[2].SetCount(static_cast<int>(options.size()));
        if (fitted != options.end()) lists_[2].Select(static_cast<int>(fitted - options.begin()));
    }

    static void Publish(Shown now)
    {
        const std::scoped_lock guard(lock);
        shown = now;
    }

    static bool StartPick()
    {
        const std::scoped_lock guard(lock);
        return !std::exchange(waiting, true);
    }

    void Take()
    {
        const std::scoped_lock guard(lock);
        if (pending) {
            view_ = std::move(*pending);
            pending.reset();
            refreshed.reset();
            TurnTo(0);
            waiting = false;
        }
        if (auto pages = std::exchange(refreshed, std::nullopt)) {
            view_.pages = std::move(*pages);
            const bool slots = view_.pages.vehicle && !view_.pages.vehicle->slots.empty();
            if (!slots) depth_ = 0;
            if (std::exchange(opening_, false) && slots && Now() == Tab::kModify && depth_ == 0) Descend();
        }
    }

    View view_;
    int tab_ = 0;
    std::size_t depth_ = 0;
    std::array<fo4::ListModel, 3> lists_;
    // `opening_`: a vehicle was picked to modify and its page is asked for.
    bool armed_ = false, opening_ = false;
};

Menu menu;
}

void Register(void (*onPicked)(Pick pick))
{
    picked = onPicked;
    fusionui::Register(menu, {.name = "B21_Vehicles Bay Terminal", .modal = true, .pausesGame = false});
    // The pad's LB and RB stay the menu's page keys.
    const auto label = i18n::Text("Vehicles");
    const auto add = [&](const char* id, std::string name, int key) {
        fusionui::keys::RegisterHandledHotkey(kKeyProvider, label.c_str(), {id, std::move(name), key}, [](fusionui::keys::Binding& binding) {
            binding.contexts = {"Menu"};
            binding.conditions = i18n::Text("At a garage terminal.");
        });
    };
    add(kPreviousTab, i18n::Text("Garage terminal: previous tab"), 'Z');
    add(kNextTab, i18n::Text("Garage terminal: next tab"), 'C');
}

void Open(View view)
{
    {
        const std::scoped_lock guard(lock);
        pending = std::move(view);
    }
    fusionui::Open(menu);
}

void SetPages(Pages pages)
{
    const std::scoped_lock guard(lock);
    refreshed.emplace(std::move(pages));
    waiting = false;
}

void Close() { fusionui::Close(menu); }

Shown Model()
{
    // Closed by anything else (a load, the game's own menus) the menu publishes nothing more.
    if (!fusionui::IsOpen(menu)) return {};
    const std::scoped_lock guard(lock);
    return shown;
}

}
