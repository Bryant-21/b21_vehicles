// Engine-free (no pch): only Fusion UI, the view struct and the name rules.
#include "VehicleMenu.h"
#include "UiText.h"

#include "GarageRules.h"

#include "fusionhud/Abi.h"
#include "fusionhud/QuickLootPlace.h"
#include "fusionui/Common.h"
#include "fusionui/FusionUI.h"
#include "fusionui/fo4/Style.h"
#include "fusionui/fo76/Theme.h"
#include "styles/Frames.h"

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>

#include <algorithm>
#include <array>
#include <format>
#include <mutex>
#include <optional>
#include <utility>

namespace vehicles::menu {
namespace {
namespace fo4 = fusionui::fo4;
namespace theme = fusionui::fo76::theme;
namespace frames = fusionui::styles::frames;
namespace draw = fusionui::styles::hudDraw;
namespace controls = fusionui::styles::controls;
using controls::Rect;

static_assert(static_cast<std::uint8_t>(theme::ColorScheme::Dark) == 1 && static_cast<std::uint8_t>(theme::ColorScheme::Fo76) == 2);

// Two boxes side by side on the 720-line stage: the entries, where quick loot lists its items, and the open entry's page.
constexpr float kListW = 300.0F, kPageW = 450.0F, kGap = 14.0F, kInset = 14.0F, kFoot = 16.0F, kRowsTop = 6.0F;
constexpr float kPitch = 34.0F, kRowH = 30.0F, kText = 20.0F, kNote = 16.0F, kNeedPitch = 22.0F, kStatusH = 28.0F;
// The boxes keep between the screen edge and the hint bar.
constexpr float kScreenEdge = 20.0F, kBottom = 650.0F;
constexpr int kListRows = 6, kPageRows = 8, kOptionRows = 3;
// A need the player is short of.
constexpr ImU32 kShort = IM_COL32(255, 90, 70, 255);

bool MouseMoved()
{
    const auto& io = ImGui::GetIO();
    return io.MouseDelta.x != 0.0F || io.MouseDelta.y != 0.0F;
}

// Quick loot's top-left: the style's own place for it without a Fusion HUD that says.
ImVec2 LootPlace()
{
    static const auto ask = [] {
        const auto hud = GetModuleHandleW(L"FusionHUD.dll");
        return hud ? reinterpret_cast<FUSIONHUD_QuickLootPlaceFn>(GetProcAddress(hud, FUSIONHUD_QUICK_LOOT_PLACE)) : nullptr;
    }();
    ImVec2 at;
    if (ask) ask(&at.x, &at.y);
    else at = fusionhud::quicklootplace::ScreenTopLeft({});
    return fo4::hud::ScreenToStage(at);
}

float ScreenLeft() { return fo4::hud::ScreenToStage({0.0F, 0.0F}).x; }
float ScreenRight() { return fo4::hud::ScreenToStage(ImGui::GetIO().DisplaySize).x; }

float ListX() { return std::clamp(LootPlace().x, ScreenLeft(), ScreenRight() - kListW); }

// Right of the list, or left of it without the room.
float PageX()
{
    const float x = ListX(), right = x + kListW + kGap;
    return right + kPageW <= ScreenRight() ? right : x - kGap - kPageW;
}

// A box with its title, level with quick loot, higher where it would reach the hints; returns the top of the first row,
// `body` tall.
float OpenBox(float x, float width, std::string_view title, float body)
{
    const float height = (frames::ClassicFrame() ? 26.0F : 52.0F) + kRowsTop + body + kFoot;
    const float top = std::clamp(LootPlace().y, kScreenEdge, std::max(kScreenEdge, kBottom - height));
    return frames::TitledPanel(x, top, width, height, title, theme::MenuInk(), true) + kRowsTop;
}

// The row's highlight when selected (dimmed while the keys are elsewhere or the row is off); returns its text ink.
ImU32 DrawRow(Rect box, bool selected, bool focused, bool enabled = true)
{
    const ImU32 ink = theme::MenuInk();
    if (selected) frames::Highlight(box, focused && enabled ? ink : draw::Fade(ink, 0.35F));
    if (!enabled) return draw::Fade(ink, 0.45F);
    return selected && focused ? frames::OnHighlight(ink) : ink;
}

void RowText(Rect box, float inset, std::string_view text, ImU32 ink, fo4::Align align = fo4::Align::Left)
{
    const float x = align == fo4::Align::Right ? box.x + box.width - inset : box.x + inset;
    draw::Text(x, draw::TextTop(box.y, box.height, kText, false), kText, text, ink, align, false);
}

void Arrow(float tipX, float midY, bool right, ImU32 ink)
{
    constexpr float kHalf = 5.0F;
    const float base = right ? tipX - kHalf : tipX + kHalf;
    fo4::Canvas()->AddTriangleFilled(draw::At(tipX, midY), draw::At(base, midY - kHalf), draw::At(base, midY + kHalf), ink);
}

bool Lacks(const Option& option)
{
    return !option.enabled && (!option.note.empty() || std::ranges::any_of(option.needs, [](const Need& n) { return n.have < n.need; }));
}

std::mutex lock;
std::optional<View> pending;
std::vector<std::pair<int, Page>> refreshed;
struct RowUpdate {
    int row, index;
    std::vector<Need> needs;
};
std::vector<RowUpdate> rowUpdates;
Handlers handlers;

class Menu final : public fusionui::Client {
public:
    void OnContextCreated(const fusionui::FrameContext&) override { fo4::InitContext(); }

    // FusionHUD's scheme and highlight: the framework's stores are process-wide, so a client that never sets them draws
    // in whatever the last one set.
    bool PrepareAppearance() override
    {
        Take();
        ApplyLook(view_.look);
        return false;
    }

    void Draw(const fusionui::FrameContext&) override
    {
        Take();
        // While the name field has the keyboard, letters are text, not navigation (E accepts, W and S move).
        const auto read = fo4::ReadNav();
        const auto nav = ImGui::GetIO().WantTextInput ? fo4::Nav{} : read;
        fo4::BeginMenu("##b21veh-menu", 0.0F, fo4::kFo4Stage);
        const int picked = List(nav);
        // A Customize choice is kept as it is stepped, so Enter there accepts it and goes back to the list.
        const bool customizing = page_ >= 0 && view_.entries[static_cast<std::size_t>(page_)].kind == Kind::kCustomize;
        if (const int open = page_; open >= 0) {
            switch (view_.entries[static_cast<std::size_t>(open)].kind) {
            case Kind::kCustomize: Rows(open, nav); break;
            case Kind::kRename: Rename(open); break;
            case Kind::kOptions: Options(open, nav); break;
            case Kind::kPick: break;
            }
        }
        const std::string selectLabel = i18n::Text(customizing ? "Accept" : "Select"), backLabel = i18n::Text("Back");
        const std::array<fo4::Hint, 2> hints{{{FUSIONUI_PAD_A, "Enter", selectLabel.c_str()}, {FUSIONUI_PAD_B, "Tab", backLabel.c_str()}}};
        const int hint = controls::ScreenHints(hints, theme::MenuInk());
        const bool back = hint == 1 || nav.cancel || (customizing && (hint == 0 || nav.accept));
        frames::MenuPlate(i18n::Text("Garage"));
        fo4::EndMenu();
        if (picked >= 0) Choose(picked);
        else if (back && page_ >= 0) page_ = -1;
        else if (back) Finish(-1);
    }

private:
    void Take()
    {
        const std::scoped_lock guard(lock);
        if (pending) {
            view_ = std::move(*pending);
            pending.reset();
            // Options taken in the menu this one replaces.
            refreshed.clear();
            rowUpdates.clear();
            list_ = {};
            rows_ = {};
            page_ = -1;
            armed_ = false;
        }
        for (auto& [entry, page] : refreshed)
            if (entry >= 0 && static_cast<std::size_t>(entry) < view_.entries.size()) view_.entries[static_cast<std::size_t>(entry)].page = std::move(page);
        refreshed.clear();
        for (auto& update : rowUpdates)
            if (update.row >= 0 && static_cast<std::size_t>(update.row) < view_.rows.size()) {
                auto& row = view_.rows[static_cast<std::size_t>(update.row)];
                if (update.index >= 0) row.index = update.index;
                row.needs = std::move(update.needs);
            }
        rowUpdates.clear();
    }

    void Choose(int entry)
    {
        const auto kind = view_.entries[static_cast<std::size_t>(entry)].kind;
        if (kind == Kind::kPick) return Finish(entry);
        page_ = entry;
        rows_ = {};
        if (kind == Kind::kRename) {
            name_.fill('\0');
            view_.name.copy(name_.data(), name_.size() - 1);
            focusName_ = true;
        }
    }

    // The entries under the vehicle's name; returns the picked one or -1. A click picks even while a page has the keys.
    int List(const fo4::Nav& nav)
    {
        const bool focused = page_ < 0;
        list_.SetVisibleRows(kListRows);
        list_.SetCount(static_cast<int>(view_.entries.size()));
        if (focused && nav.dy != 0) list_.Move(nav.dy, true);
        // shortcut: no scroll markers; nothing has more than kListRows entries yet.
        const float x = ListX(), top = OpenBox(x, kListW, garage::ShownName(view_.name, view_.ownName), static_cast<float>(list_.Last() - list_.First()) * kPitch);
        int picked = focused && nav.accept ? list_.Selected() : -1;
        for (int i = list_.First(); i < list_.Last(); ++i) {
            const Rect box{x + kInset, top + static_cast<float>(i - list_.First()) * kPitch, kListW - 2 * kInset, kRowH};
            if (controls::Hover(box)) {
                if (focused && MouseMoved()) list_.Select(i);
                if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) picked = i;
            }
            RowText(box, 12.0F, view_.entries[static_cast<std::size_t>(i)].label, DrawRow(box, i == list_.Selected(), focused));
        }
        return picked;
    }

    // Customize's rows: the label, its value between arrows; left and right (a click: right half on, left half back) step it.
    // Each step is kept at once (Garage.cpp), so Enter only accepts (Draw).
    void Rows(int entry, const fo4::Nav& nav)
    {
        const int count = static_cast<int>(view_.rows.size());
        rows_.SetVisibleRows(kPageRows);
        rows_.SetCount(count);
        if (nav.dy != 0) rows_.Move(nav.dy, true);
        float needs = 0.0F;
        for (const auto& r : view_.rows) needs = std::max(needs, NeedsHeight(Option{.needs = r.needs}));
        const float rows = static_cast<float>(rows_.Last() - rows_.First()) * kPitch;
        const float x = PageX(), top = OpenBox(x, kPageW, view_.entries[static_cast<std::size_t>(entry)].label, rows + needs);
        for (int row = rows_.First(); row < rows_.Last(); ++row) {
            auto& r = view_.rows[static_cast<std::size_t>(row)];
            const Rect box{x + kInset, top + static_cast<float>(row - rows_.First()) * kPitch, kPageW - 2 * kInset, kRowH};
            int step = row == rows_.Selected() ? nav.dx : 0;
            if (controls::Hover(box)) {
                if (MouseMoved()) rows_.Select(row);
                if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) step = ImGui::GetIO().MousePos.x >= draw::At(box.x + box.width / 2, box.y).x ? 1 : -1;
            }
            const int n = static_cast<int>(r.values.size());
            if (step != 0 && n > 1) {
                r.index = (r.index + step + n) % n;
                if (handlers.change) handlers.change(row, r.index);
            }
            const ImU32 ink = DrawRow(box, row == rows_.Selected(), true);
            RowText(box, 12.0F, r.label, ink);
            const std::string_view value = r.index >= 0 && r.index < n ? std::string_view(r.values[static_cast<std::size_t>(r.index)]) : "";
            const float right = box.x + box.width - 14.0F, mid = box.y + box.height / 2;
            const float valueRight = right - 13.0F, valueLeft = valueRight - draw::TextWidth(kText, value, false);
            Arrow(right, mid, true, ink);
            Arrow(valueLeft - 8.0F - 5.0F, mid, false, ink);
            draw::Text(valueRight, draw::TextTop(box.y, box.height, kText, false), kText, value, ink, fo4::Align::Right, false);
        }
        if (const int s = rows_.Selected(); s >= 0 && static_cast<std::size_t>(s) < view_.rows.size())
            DrawNeeds(Option{.needs = view_.rows[static_cast<std::size_t>(s)].needs}, x, top + rows + 4.0F);
    }

    // A text field in the first row, focused as the page opens (a gamepad gets Fusion UI's on-screen keyboard). Enter
    // keeps the name; Esc or a click away leaves it as it was.
    void Rename(int entry)
    {
        const float x = PageX(), top = OpenBox(x, kPageW, view_.entries[static_cast<std::size_t>(entry)].label, kRowH + 30.0F);
        const Rect row{x + kInset, top, kPageW - 2 * kInset, kRowH};
        const ImU32 ink = theme::MenuInk();
        RowText(row, 12.0F, i18n::Text("Name"), ink);
        const float x0 = row.x + 100.0F, x1 = row.x + row.width;
        fo4::Canvas()->AddRect(draw::At(x0, row.y), draw::At(x1, row.y + row.height), ink, 0.0F, 0, std::max(1.0F, draw::Px(1.5F)));
        draw::Text(row.x + 12.0F, row.y + row.height + 10.0F, kNote, i18n::Text("Leave it empty for its own name."), draw::Fade(ink, 0.8F), fo4::Align::Left, false);
        NameField(x0, row.y, x1, row.y + row.height, ink, draw::Fade(ink, 0.5F));
    }

    // The name's text field over the stage box (x0, y0)-(x1, y1).
    void NameField(float x0, float y0, float x1, float y1, ImU32 ink, ImU32 hint)
    {
        ImGui::PushID("b21veh-name");
        ImGui::PushFont(nullptr, draw::Px(kText));
        ImGui::PushStyleColor(ImGuiCol_FrameBg, IM_COL32(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_Text, ink);
        ImGui::PushStyleColor(ImGuiCol_TextDisabled, hint);
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0F);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {draw::Px(6.0F), std::max(0.0F, (draw::Px(y1 - y0) - ImGui::GetFontSize()) / 2)});
        ImGui::SetCursorScreenPos(draw::At(x0, y0));
        ImGui::SetNextItemWidth(draw::Px(x1 - x0));
        if (std::exchange(focusName_, false)) ImGui::SetKeyboardFocusHere();
        const bool entered = ImGui::InputTextWithHint("##name", view_.ownName.c_str(), name_.data(), name_.size(),
            ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
        const bool left = ImGui::IsItemDeactivated();
        ImGui::PopStyleVar(2);
        ImGui::PopStyleColor(3);
        ImGui::PopFont();
        ImGui::PopID();
        if (entered) {
            view_.name = garage::CleanName(name_.data());
            if (handlers.rename) handlers.rename(view_.name);
        }
        if (entered || left) page_ = -1;
    }

    // An options page (Repair's): its status over the rows, at most kOptionRows rows, the selected one's needs and note
    // under them. The box is as tall as the option with the most to say, so it stays put as the selection moves.
    void Options(int entry, const fo4::Nav& nav)
    {
        const auto& page = view_.entries[static_cast<std::size_t>(entry)].page;
        const auto& options = page.options;
        rows_.SetVisibleRows(kOptionRows);
        rows_.SetCount(static_cast<int>(options.size()));
        if (nav.dy != 0) rows_.Move(nav.dy, true);
        float needs = 0.0F;
        for (const auto& option : options) needs = std::max(needs, NeedsHeight(option));
        const float status = page.status.empty() ? 0.0F : kStatusH, rows = static_cast<float>(rows_.Last() - rows_.First()) * kPitch;
        const float x = PageX(), top = OpenBox(x, kPageW, view_.entries[static_cast<std::size_t>(entry)].label, status + rows + needs);
        const ImU32 ink = theme::MenuInk();
        if (status > 0.0F) draw::Text(x + kInset + 12.0F, draw::TextTop(top, kStatusH, 18.0F), 18.0F, page.status, ink, fo4::Align::Left, true, kPageW - 2 * kInset - 24.0F);
        const float rowsTop = top + status;
        int taken = nav.accept ? rows_.Selected() : -1;
        for (int i = rows_.First(); i < rows_.Last(); ++i) {
            const auto& option = options[static_cast<std::size_t>(i)];
            const Rect box{x + kInset, rowsTop + static_cast<float>(i - rows_.First()) * kPitch, kPageW - 2 * kInset, kRowH};
            if (controls::Hover(box)) {
                if (MouseMoved()) rows_.Select(i);
                if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) taken = i;
            }
            const ImU32 text = DrawRow(box, i == rows_.Selected(), true, option.enabled);
            RowText(box, 12.0F, option.label, text);
            // An off row's cost says what it lacks: red, as its short needs are.
            RowText(box, 12.0F, option.cost, Lacks(option) ? kShort : text, fo4::Align::Right);
        }
        if (const int s = rows_.Selected(); s >= 0 && static_cast<std::size_t>(s) < options.size())
            DrawNeeds(options[static_cast<std::size_t>(s)], x, rowsTop + rows + 4.0F);
        // One take a press (2026-12-11: a refused restore logged 14 in 6 s): the next waits for Enter, E, A and the mouse to
        // be let go.
        if (taken >= 0 && armed_ && options[static_cast<std::size_t>(taken)].enabled && handlers.take) {
            armed_ = false;
            handlers.take(entry, taken);
        }
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)
            && std::ranges::none_of(std::array{ImGuiKey_Enter, ImGuiKey_KeypadEnter, ImGuiKey_E, ImGuiKey_GamepadFaceDown}, [](ImGuiKey k) { return ImGui::IsKeyDown(k); }))
            armed_ = true;
    }

    static float NeedsHeight(const Option& option)
    {
        return (option.needs.empty() ? 0.0F : kNeedPitch * static_cast<float>(option.needs.size() + 1) + 4.0F) + (option.note.empty() ? 0.0F : kNeedPitch)
             + (option.stats.empty() ? 0.0F : kNeedPitch * static_cast<float>(option.stats.size() + 1) + 4.0F);
    }

    // A rule captioned `caption` at `y`, from `left` to `right`.
    static void Rule(const std::string& caption, float left, float right, float y, ImU32 ink)
    {
        const std::string text = frames::Caption(caption);
        draw::Line(left, y + 8.0F, right - draw::TextWidth(14.0F, text, false) - 10.0F, y + 8.0F, draw::Fade(ink, 0.5F));
        draw::Text(right, y, 14.0F, text, draw::Fade(ink, 0.7F), fo4::Align::Right, false);
    }

    // From y `y`: a rule captioned HAVE / NEED, a line per need (red while short), then the note.
    // `icon` (if any) at the start of a 17-unit line at `y`; returns how far the line's text moves right for it.
    static constexpr float kLineIcon = 16.0F;
    static float IconLead(const std::string& icon, float x, float y, ImU32 ink)
    {
        if (icon.empty()) return 0.0F;
        draw::Icon(icon, x + kLineIcon / 2, y + 9.5F, kLineIcon, ink);
        return kLineIcon + 6.0F;
    }

    static void DrawNeeds(const Option& option, float boxX, float y)
    {
        const float left = boxX + kInset + 12.0F, right = boxX + kPageW - kInset - 12.0F;
        const ImU32 ink = theme::MenuInk();
        if (!option.needs.empty()) {
            Rule(i18n::Text("HAVE / NEED"), left, right, y, ink);
            for (const auto& need : option.needs) {
                y += kNeedPitch;
                const ImU32 line = need.have >= need.need ? ink : kShort;
                draw::Text(left + IconLead(need.icon, left, y, line), y, 17.0F, need.label, line, fo4::Align::Left, false);
                draw::Text(right, y, 17.0F, std::format("{} / {}", need.have, need.need), line, fo4::Align::Right, false);
            }
            y += kNeedPitch + 4.0F;
        }
        if (!option.note.empty()) {
            draw::Text(left, y, 16.0F, option.note, kShort, fo4::Align::Left, false);
            y += kNeedPitch;
        }
        // The shipyard's builds: a stat a line, as the bay terminals' stats box lists them.
        if (!option.stats.empty()) {
            Rule(i18n::Text("STATS"), left, right, y, ink);
            for (const auto& stat : option.stats) {
                y += kNeedPitch;
                draw::Text(left + IconLead(stat.labelIcon, left, y, ink), y, 17.0F, stat.label, ink, fo4::Align::Left, false);
                draw::Text(right, y, 17.0F, stat.value, ink, fo4::Align::Right, false);
                if (!stat.icon.empty()) draw::Icon(stat.icon, right - draw::TextWidth(17.0F, stat.value, false) - 6.0F - kLineIcon / 2, y + 9.5F, kLineIcon, ink);
            }
        }
    }

    void Finish(int entry)
    {
        fusionui::Close(*this);
        if (entry >= 0 && handlers.pick) handlers.pick(entry);
    }

    View view_;
    fo4::ListModel list_, rows_;
    // The entry whose page shows beside the list; -1: none.
    int page_ = -1;
    std::array<char, garage::kMaxName + 1> name_{};
    bool focusName_ = false;
    bool armed_ = false;
};

Menu menu;
}

void ApplyLook(const ui::Look& look)
{
    theme::SetScheme(static_cast<theme::ColorScheme>(look.scheme));
    theme::SetHighlight(look.highlight);
    if (look.white) fusionui::common::SetHudColor(IM_COL32_WHITE);
    // The kit draws in the current family, which is process-wide too: the style's, as the driving HUD sets it.
    namespace modern = fusionui::modern::theme;
    constexpr std::array kFamilies{modern::Family::Fallout4, modern::Family::Fallout76, modern::Family::NewVegas, modern::Family::Skyrim,
                                   modern::Family::Starfield};
    if (auto appearance = modern::CurrentAppearance(); appearance.family != kFamilies[static_cast<std::size_t>(look.game)]) {
        appearance.family = kFamilies[static_cast<std::size_t>(look.game)];
        modern::SetAppearance(appearance, false);
    }
}

void Register(Handlers h)
{
    handlers = h;
    // The horn plays as it is chosen: the vehicle sounds are paused while the game is.
    fusionui::Register(menu, {.name = "B21_Vehicles Menu", .modal = true, .pausesGame = false});
}

void Open(View view)
{
    {
        const std::scoped_lock guard(lock);
        pending = std::move(view);
    }
    fusionui::Open(menu);
}

void SetPage(int entry, Page page)
{
    const std::scoped_lock guard(lock);
    refreshed.emplace_back(entry, std::move(page));
}

void SetRow(int row, int index, std::vector<Need> needs)
{
    const std::scoped_lock guard(lock);
    rowUpdates.push_back({row, index, std::move(needs)});
}

void Close() { fusionui::Close(menu); }

}
