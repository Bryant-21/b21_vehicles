#pragma once
// Where quick loot's list starts, for the styles that draw it and for other plugins' menus that open in its place.
// Those ask FusionHUD.dll (FUSIONHUD_QuickLootPlace, fusionhud/Abi.h), and use ScreenTopLeft({}) without it.
#include "fusionui/fo4/Hud.h"

#include <algorithm>

namespace fusionhud::quicklootplace {
    namespace hl = fusionui::core::hudlayout;

    // [QuickLoot] iRows and sComponents "below", [Icons] iSize; the defaults are the settings' own.
    struct Settings {
        int rows = 5;
        bool below = true;
        float iconScale = 1;
    };

    inline constexpr float kUnder = 14, kFo76Under = 9;

    inline bool Fo76(hl::Family family) { return family == hl::Family::Fo76 || family == hl::Family::Fo76Minimal; }

    // In the style's own units: the 76 styles' 1080-line stage, the others' 720-line one. `top` is the title's;
    // `grown` is how far a list past five rows moved up.
    struct Place {
        float x, top, pitch, grown;
        int rows;
    };
    inline Place Of(hl::Family family, const Settings& settings) {
        // Taller rows stop early: the 76 list clears the compass, the others stay on screen.
        const bool fo76 = Fo76(family), fo4 = family == hl::Family::Fo4;
        const int rows = settings.below ? std::min(settings.rows, fo76 ? 10 : 8) : settings.rows;
        const float stock = fo76 ? 45.0F : fo4 ? 30.0F : family == hl::Family::Starfield ? 40.0F : 32.0F;
        const float under = settings.below ? (fo76 ? kFo76Under : kUnder) : 0.0F;
        const float pitch = fo76 ? stock + under : std::max(stock + under, (stock - 8) * settings.iconScale + 8);
        const float grown = static_cast<float>(std::max(0, rows - 5)) * pitch / 2;
        const float x = fo76 ? 1015.0F : fo4 ? 758.0F : family == hl::Family::Skyrim ? 720.0F : 755.0F;
        return {x, (fo76 ? 368.0F : fo4 ? 190.0F : 240.0F) - grown, pitch, grown, rows};
    }

    // The list's top-left in screen pixels, in the current context's style and the player's layout. Draw thread.
    // shortcut: a resized list scales about the box it last drew; this takes a full page's, so it can be a little off.
    inline ImVec2 ScreenTopLeft(const Settings& settings) {
        namespace layout = fusionui::fo4::hud::layout;
        constexpr auto kStage = fusionui::fo4::kFo76Stage;
        const auto family = layout::CurrentFamily();
        const auto place = Of(family, settings);
        const bool fo76 = Fo76(family), fo4 = family == hl::Family::Fo4;
        const float unit = fo76 ? 1.0F : 1.5F, page = static_cast<float>(place.rows) * place.pitch;
        // The frame reaches past the list's column in the framed styles.
        const float x = place.x - (fo76 || fo4 ? 0.0F : 10.0F), top = place.top - (fo76 || fo4 ? 0.0F : 8.0F);
        const float right = place.x + (fo76 ? 408.0F : fo4 ? 358.0F : 438.0F), bottom = place.top + page + (fo76 ? 111.0F : fo4 ? 112.0F : 93.0F);
        const auto fit = hl::StyleFit(family, hl::Id::Loot);
        const auto fitX = [&](float v) { return fit.X(v * unit, kStage.w / 2); };
        const auto fitY = [&](float v) { return fit.Y(v * unit); };
        const hl::Rect box{fitX(x), fitY(top), fitX(right), fitY(bottom)};
        const auto& display = ImGui::GetIO().DisplaySize;
        const float base = hl::StageScale(display.x, display.y, kStage.w, kStage.h);
        const auto pivot = hl::PartPivot(hl::Id::Loot, box, 0, kStage.w, kStage.h);
        const auto placed = hl::Place(hl::EdgeX(0, display.x, kStage.w * base), hl::EdgeY(display.y - kStage.h * base, pivot[1], kStage.h), base,
                                      layout::Saved(family)[hl::Id::Loot], pivot[0], pivot[1]);
        return {placed.x + placed.scale * box.x0, placed.y + placed.scale * box.y0};
    }
}
