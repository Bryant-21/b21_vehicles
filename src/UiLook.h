#pragma once

#include <cstdint>
#include <string_view>

// The shared game style, for this mod's Fusion UI clients (no ImGui here: tested on the host). The family is
// fusionui::gamestyle::Current()'s, the scheme and highlight FusionUI.toml [Style] sColorScheme and sHighlightColor,
// read as fusionui/GameStyle.h reads them.
namespace vehicles::ui {

// The style family (appearance::FamilyName): the driving HUD has a look for each. Modern draws as Fallout 4.
enum class Game : std::uint8_t { kFallout4, kFallout76, kNewVegas, kSkyrim, kStarfield };

// fusionui::modern::theme::Families' names; "fo3" is New Vegas' family as there.
constexpr Game GameOf(std::string_view family)
{
    return family == "fo76" ? Game::kFallout76 : family == "fnv" || family == "fo3" ? Game::kNewVegas : family == "skyrim" ? Game::kSkyrim
         : family == "starfield"                                                    ? Game::kStarfield
                                                                                    : Game::kFallout4;
}

struct Look {
    Game game = Game::kFallout4;
    // The Fallout 76 family.
    bool fo76 = false;
    // fusionui::fo76::theme::ColorScheme's order: Hud, Dark, Fo76.
    std::uint8_t scheme = 0;
    // The player's highlight colour as ImGui packs IM_COL32 (opaque), 0 for automatic.
    std::uint32_t highlight = 0;
    // sColorScheme starfield: Starfield's white replaces the HUD colour in every style (Fusion HUD's Client does it).
    bool white = false;
};

// gamestyle::ParseColorScheme's: Starfield draws as Dark.
constexpr std::uint8_t ParseScheme(std::string_view value) { return value == "fo76" ? 2 : value == "dark" || value == "starfield" ? 1 : 0; }

// Six hex digits RRGGBB, else 0.
constexpr std::uint32_t ParseHighlight(std::string_view value)
{
    if (value.size() != 6) return 0;
    std::uint32_t rgb = 0;
    for (const char c : value) {
        const int digit = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (digit < 0) return 0;
        rgb = rgb << 4 | static_cast<std::uint32_t>(digit);
    }
    return 0xFF000000U | (rgb & 0xFF) << 16 | (rgb & 0xFF00) | (rgb >> 16 & 0xFF);
}

// Only the Fallout 76 family follows sColorScheme (Fusion HUD's style::Scheme).
constexpr Look LookOf(Game game, std::uint8_t scheme, std::uint32_t highlight)
{
    const bool fo76 = game == Game::kFallout76;
    return {game, fo76, fo76 ? scheme : std::uint8_t{0}, highlight};
}

}
