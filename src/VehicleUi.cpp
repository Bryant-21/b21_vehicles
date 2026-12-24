// Engine-free (no pch): only Fusion UI and the view struct.
#include "VehicleUi.h"
#include "UiText.h"

#include "AmmoRules.h"
#include "FuelRules.h"
#include "VehicleRules.h"

#include "fusionui/Common.h"
#include "fusionui/Icons.h"
#include "fusionui/Texture.h"
#include "fusionui/FusionUI.h"
#include "fusionui/HudElements.h"
#include "fusionui/fo4/HudGame.h"
#include "fusionui/fo76/Style.h"
#include "fusionui/fo76/Theme.h"
#include "fusionui/modern/Theme.h"
#include "styles/Frames.h"

#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <format>
#include <map>
#include <mutex>
#include <numbers>
#include <utility>

namespace vehicles::ui {
namespace {
namespace fo4 = fusionui::fo4;
namespace fo76 = fusionui::fo76;
namespace theme = fusionui::fo76::theme;
namespace frames = fusionui::styles::frames;
namespace draw = fusionui::styles::hudDraw;

// The gauge cluster is laid out in its own units (kScale stage units each) round the speedometer's pivot, in the
// screen's bottom-right corner (Cluster places the pivot each frame). Angles: degrees clockwise from up.
constexpr float kScale = 1.25F;
// Stage units from the screen's edges to the cluster and the controls panel above it.
constexpr float kMargin = 40.0F;
// The cluster's extent above and below the pivot: the vehicle's name; the wrench under the health arc.
constexpr float kTop = 160.0F, kBottom = 134.0F;
float pivotX = 0.0F, pivotY = 0.0F;
// The cluster's extent left of the pivot: the health arc's outer edge.
constexpr float kLeftOfPivot = 140.0F;
// The speed scale's sweep; the fuel gauge sits in the face past its end.
constexpr float kSweepFrom = -125.0F, kSweepTo = 92.0F;
constexpr float kFace = 118.0F, kRpmRing = 108.0F, kTicks = 98.0F, kOuter = 132.0F;
// Each outer arc's span: health and boost on the left, the magazine on the right.
constexpr float kHealthFrom = -150.0F, kHealthTo = -96.0F, kBoostFrom = -84.0F, kBoostTo = -30.0F, kMagFrom = 30.0F, kMagTo = 84.0F;
// Each arc's icon, degrees past its end.
constexpr float kArcIcon = 8.0F;
// More rounds than this read as one bar instead of a pip each.
constexpr int kMaxPips = 12;
// The layouts but the dial keep one gap between every element: stage units, and in the cluster's.
constexpr float kSpacing = 9.0F;
constexpr float kGapU = kSpacing / kScale;
// A row of text is as tall as its capitals: this share of its size.
constexpr float kCap = 0.7F;
// A submarine's depth tape and its scale, left of the dial (DepthTape).
constexpr float kTapeW = 12.0F, kDepthRoom = kGapU + kTapeW + 7.0F + 3.0F + 18.0F;

constexpr ImU32 kBlack = IM_COL32(0x0C, 0x0E, 0x0D, 0xFF);

ImU32 Alpha(ImU32 color, int alpha) { return (color & ~IM_COL32_A_MASK) | (static_cast<ImU32>(alpha) << IM_COL32_A_SHIFT); }

// One game's look of the cluster (Fusion HUD's style family): its inks, line weights and ornaments.
struct Style {
    ImU32 face, rim, rim2, track, redTrack, accent, light, ink, muted, needle, health, boost, ammo;
    float ring = 10.0F, bar = 8.0F;
    // FO4 and FO76: the RPM ring in segments; FO4: health and boost too, as its AP bar.
    bool segmentedRing = true, segmentedBars = false, roundBars = true;
    // New Vegas' phosphor glow; Skyrim's diamonds; New Vegas' bracket ticks; Starfield's fine outer scale.
    bool glow = false, diamonds = false, brackets = false, fineScale = false;
    bool lowerUnit = false;
};

Style StyleFor(const Look& look)
{
    switch (look.game) {
    case Game::kFallout4: {
        const ImU32 fg = fo4::Fg();
        return {.face = IM_COL32(0, 0, 0, 90), .rim = fo4::Fg(0.55F), .rim2 = 0, .track = fo4::Fg(0.18F), .redTrack = Alpha(theme::Warning, 100),
                .accent = fg, .light = fg, .ink = fg, .muted = fo4::Fg(0.6F), .needle = fg, .health = fg, .boost = fg, .ammo = fg,
                .segmentedBars = true, .roundBars = false};
    }
    case Game::kNewVegas: {
        const ImU32 amber = fo4::Fg();
        return {.face = IM_COL32(0x12, 0x0B, 0x04, 140), .rim = amber, .rim2 = 0, .track = fo4::Fg(0.18F), .redTrack = Alpha(theme::Warning, 115),
                .accent = amber, .light = amber, .ink = amber, .muted = fo4::Fg(0.6F), .needle = amber, .health = amber, .boost = amber, .ammo = amber,
                .ring = 6.0F, .bar = 7.0F, .segmentedRing = false, .glow = true, .brackets = true};
    }
    case Game::kSkyrim: {
        const ImU32 bone = IM_COL32(0xDC, 0xD6, 0xC8, 0xFF);
        return {.face = IM_COL32(10, 10, 12, 158), .rim = Alpha(bone, 190), .rim2 = Alpha(bone, 90), .track = Alpha(bone, 38),
                .redTrack = IM_COL32(160, 40, 30, 128), .accent = IM_COL32(0xE9, 0xE4, 0xD6, 0xFF), .light = IM_COL32(0xE9, 0xE4, 0xD6, 0xFF), .ink = bone,
                .muted = Alpha(bone, 140), .needle = IM_COL32(0xE9, 0xE4, 0xD6, 0xFF), .health = IM_COL32(0xB5, 0x35, 0x2A, 0xFF),
                .boost = IM_COL32(0x3E, 0x9E, 0x4A, 0xFF), .ammo = IM_COL32(0x3D, 0x6F, 0xC2, 0xFF), .ring = 6.0F, .bar = 7.0F, .segmentedRing = false,
                .diamonds = true, .lowerUnit = true};
    }
    case Game::kStarfield: {
        const ImU32 white = IM_COL32(0xE6, 0xEA, 0xEE, 0xFF), amber = IM_COL32(0xF2, 0xB5, 0x44, 0xFF);
        return {.face = IM_COL32(14, 22, 40, 184), .rim = Alpha(white, 204), .rim2 = Alpha(white, 64), .track = Alpha(white, 38),
                .redTrack = IM_COL32(230, 90, 60, 128), .accent = IM_COL32(0xF4, 0xF6, 0xF8, 0xFF), .light = amber, .ink = white, .muted = Alpha(white, 140),
                .needle = amber, .health = white, .boost = amber, .ammo = white, .ring = 4.0F, .bar = 3.0F, .segmentedRing = false, .roundBars = false,
                .fineScale = true};
    }
    case Game::kFallout76: break;
    }
    // Fusion HUD's colour scheme: Fallout 76 keeps FO76's literal look (brass rim, red needle); HUD Colour and Dark draw
    // every ink in the HUD colour, HUD Colour over a lighter backing.
    const auto scheme = theme::Scheme();
    const bool literal = scheme == theme::ColorScheme::Fo76;
    const ImU32 ink = theme::Hud(theme::Ink);
    return {.face = theme::DarkBackers(scheme) ? kBlack : IM_COL32(0x0D, 0x12, 0x10, 115), .rim = literal ? IM_COL32(0x6B, 0x5A, 0x35, 0xFF) : Alpha(ink, 120),
            .rim2 = 0, .track = IM_COL32(0x3A, 0x3F, 0x3C, 0xFF), .redTrack = IM_COL32(0x4A, 0x25, 0x20, 0xFF), .accent = theme::Hud(theme::Gold),
            .light = theme::Hud(theme::GoldLight), .ink = ink, .muted = literal ? IM_COL32(0x8A, 0x8F, 0x8B, 0xFF) : Alpha(ink, 150),
            .needle = literal ? IM_COL32(0xE8, 0x55, 0x3C, 0xFF) : ink, .health = ink, .boost = theme::Hud(theme::Gold), .ammo = ink};
}

// The look being drawn this frame (Draw only).
Style style;

std::mutex lock;
View shared;
// Bumped each time the overlay opens (Show): a drive begins.
unsigned openings = 0;


struct Pt {
    float x = 0, y = 0;
};

Pt Polar(Pt c, float r, float deg)
{
    const float a = (deg - 90.0F) * std::numbers::pi_v<float> / 180.0F;
    return {c.x + r * std::cos(a), c.y + r * std::sin(a)};
}

// New Vegas' phosphor glows round what is lit; the dim tracks and rules stay flat.
bool Glows(ImU32 color) { return style.glow && (color >> IM_COL32_A_SHIFT & 0xFF) == 0xFF; }

ImVec2 Screen(Pt p) { return fo4::Stage(pivotX + p.x * kScale, pivotY + p.y * kScale); }
float Len(float units) { return fo4::Px(units * kScale); }

void Arc(Pt c, float r, float from, float to, ImU32 color, float width, bool roundEnds = false)
{
    if (std::abs(to - from) < 0.01F) return;
    constexpr float kRad = std::numbers::pi_v<float> / 180.0F;
    auto* canvas = fo4::Canvas();
    const int segments = std::max(4, static_cast<int>(std::abs(to - from) / 3.0F));
    for (const bool halo : {true, false}) {
        if (halo && !Glows(color)) continue;
        canvas->PathArcTo(Screen(c), Len(r), (from - 90.0F) * kRad, (to - 90.0F) * kRad, segments);
        canvas->PathStroke(halo ? Alpha(color, 50) : color, 0, Len(halo ? width + 4.0F : width));
    }
    if (roundEnds)
        for (const float end : {from, to}) canvas->AddCircleFilled(Screen(Polar(c, r, end)), Len(width) / 2.0F, color);
}

void Spoke(Pt c, float r0, float r1, float deg, ImU32 color, float width)
{
    auto* canvas = fo4::Canvas();
    if (Glows(color)) canvas->AddLine(Screen(Polar(c, r0, deg)), Screen(Polar(c, r1, deg)), Alpha(color, 50), Len(width + 3.0F));
    canvas->AddLine(Screen(Polar(c, r0, deg)), Screen(Polar(c, r1, deg)), color, Len(width));
}

void Disc(Pt c, float r, ImU32 fill) { fo4::Canvas()->AddCircleFilled(Screen(c), Len(r), fill, 64); }

void Diamond(Pt c, float size, ImU32 color)
{
    const ImVec2 at = Screen(c);
    const float h = Len(size), w = h * 0.7F;
    fo4::Canvas()->AddQuadFilled({at.x, at.y - h}, {at.x + w, at.y}, {at.x, at.y + h}, {at.x - w, at.y}, color);
}

// Text at stage (x, y), the glyph box's top (centre or left edge by `align`): the kit draws it in the style's font and
// shadow (fo4::BeginMenu sets the screen's), taking units of the 720-line stage.
void StageText(float x, float y, float px, std::string_view text, ImU32 color, fo4::Align align = fo4::Align::Left, bool bold = false)
{
    const float s = draw::Scale();
    draw::Text(x / s, y / s, px / s, text, color, align, bold);
}

float StageTextWidth(float px, std::string_view text, bool bold = false)
{
    const float s = draw::Scale();
    return draw::TextWidth(px / s, text, bold) * s;
}

// StageText in the cluster's own units round the pivot.
void Label(Pt top, float size, std::string_view text, ImU32 color, fo4::Align align = fo4::Align::Center, bool bold = false)
{
    StageText(pivotX + top.x * kScale, pivotY + top.y * kScale, size * kScale, text, color, align, bold);
}

float LabelWidth(float size, std::string_view text, bool bold) { return StageTextWidth(size * kScale, text, bold) / kScale; }

void Icon(std::string_view key, Pt centre, float size, ImU32 tint)
{
    fo76::ShadowIcon(key, pivotX + centre.x * kScale, pivotY + centre.y * kScale, size * kScale, tint);
}

// An outer arc lit from `from` toward `to` by `fill`, its icon at `iconAt`.
void Bar(float from, float to, float fill, ImU32 color, std::string_view icon, float iconAt)
{
    fill = std::clamp(fill, 0.0F, 1.0F);
    if (style.segmentedBars) {
        constexpr int kSegments = 10;
        const float step = (to - from) / kSegments;
        for (int i = 0; i < kSegments; ++i) {
            const float a = from + step * static_cast<float>(i);
            Arc({}, kOuter, a + std::copysign(1.0F, step), a + step - std::copysign(1.0F, step), static_cast<float>(i) < fill * kSegments ? color : style.track, style.bar);
        }
    } else {
        Arc({}, kOuter, from, to, style.track, style.bar, style.roundBars);
        Arc({}, kOuter, from, from + (to - from) * fill, color, style.bar, style.roundBars);
    }
    if (style.brackets)
        for (const float end : {from, to}) Spoke({}, kOuter - 6.0F, kOuter + 6.0F, end, color, 1.5F);
    if (style.diamonds) Diamond(Polar({}, kOuter, to), 3.5F, style.rim);
    Icon(icon, Polar({}, kOuter, iconAt), 16.0F, color);
}

// RELOADING, with the seconds the next shot is still out.
std::string ReloadText(const View& v)
{
    const auto word = i18n::Text("RELOADING");
    return v.reloadSeconds ? std::format("{} {:.1f}s", word, *v.reloadSeconds) : word;
}

// Right of the dial: a pip per round down from the top (the one reloading filling grey), the weapon's name, the rounds
// loaded of the magazine's and the reserve beside the rim, the ammo it takes, RELOADING while it refills.
void Magazine(const View& v)
{
    constexpr float kLeft = 126.0F;
    if (v.hook) {
        Label({kLeft, 11.0F}, 16.0F, v.weapon, style.accent, fo4::Align::Left, true);
        return;
    }
    const int capacity = std::max(1, v.capacity), loaded = ammo::Loaded(v.power, capacity);
    const ImU32 lit = loaded == 0 ? theme::Warning : style.ammo;
    if (capacity <= kMaxPips) {
        const float step = (kMagTo - kMagFrom) / static_cast<float>(capacity), gap = capacity > 1 ? std::min(1.6F, step * 0.15F) : 0.0F;
        const float part = v.power * static_cast<float>(capacity) - static_cast<float>(loaded);
        for (int i = 0; i < capacity; ++i) {
            const float from = kMagFrom + step * static_cast<float>(i) + gap, to = from + step - 2.0F * gap;
            Arc({}, kOuter, from, to, style.track, style.bar);
            if (i < loaded) Arc({}, kOuter, from, to, style.ammo, style.bar);
            else if (i == loaded && part > 0.0F) Arc({}, kOuter, from, from + (to - from) * part, style.muted, style.bar);
        }
    } else {
        Arc({}, kOuter, kMagFrom, kMagTo, style.track, style.bar);
        Arc({}, kOuter, kMagFrom, kMagFrom + (kMagTo - kMagFrom) * std::clamp(v.power, 0.0F, 1.0F), lit, style.bar);
    }
    if (style.brackets)
        for (const float end : {kMagFrom, kMagTo}) Spoke({}, kOuter - 6.0F, kOuter + 6.0F, end, style.ammo, 1.5F);
    Icon(v.bombs ? "hud.explosive.grenade" : "stat.ammo", Polar({}, kOuter, kMagFrom - kArcIcon), 16.0F, lit);
    Label({kLeft, -2.0F}, 10.0F, v.weapon, style.muted, fo4::Align::Left);
    const auto count = std::to_string(loaded);
    Label({kLeft, 11.0F}, 22.0F, count, loaded == 0 ? theme::Warning : style.accent, fo4::Align::Left, true);
    auto rest = std::format("/{}", capacity);
    if (v.reserve) rest += std::format("  \xC2\xB7 {}", *v.reserve);
    Label({kLeft + LabelWidth(22.0F, count, true) + 2.0F, 19.0F}, 12.0F, rest, style.ink, fo4::Align::Left);
    if (!v.ammo.empty()) Label({kLeft, 35.0F}, 10.0F, v.ammo, v.reserve == 0 ? theme::Warning : style.muted, fo4::Align::Left);
    if (v.reloading || v.reloadSeconds) Label({kLeft, v.ammo.empty() ? 35.0F : 48.0F}, 9.0F, ReloadText(v), style.light, fo4::Align::Left);
}

// The dial's rim and its ornaments: Skyrim's double rule and quarter diamonds, New Vegas' bracket arcs, Starfield's
// fine scale every 10 degrees.
void Housing()
{
    auto* canvas = fo4::Canvas();
    Disc({}, kFace, style.face);
    if (style.glow) canvas->AddCircle(Screen({}), Len(kFace), Alpha(style.rim, 50), 64, Len(4.0F));
    canvas->AddCircle(Screen({}), Len(kFace), style.rim, 64, Len(1.5F));
    if (style.rim2) canvas->AddCircle(Screen({}), Len(kFace - 5.0F), style.rim2, 64, Len(0.8F));
    if (style.diamonds)
        for (const float deg : {0.0F, 90.0F, 180.0F, 270.0F}) Diamond(Polar({}, kFace, deg), 5.0F, style.rim);
    if (style.brackets)
        for (const float deg : {-45.0F, 45.0F, 135.0F, 225.0F}) Arc({}, kFace + 6.0F, deg - 10.0F, deg + 10.0F, style.rim, 1.5F);
    if (style.fineScale)
        for (int deg = 0; deg < 360; deg += 10) Spoke({}, kFace, kFace + (deg % 30 ? 3.0F : 7.0F), static_cast<float>(deg), style.rim2, 0.8F);
}

// The gear's frame: FO76's filled box, FO4's and Starfield's outline, New Vegas' corner brackets, Skyrim's rule.
void GearFrame()
{
    constexpr Pt kTopLeft{-20.0F, -51.0F}, kBottomRight{20.0F, -31.0F};
    auto* canvas = fo4::Canvas();
    if (style.brackets) {
        for (const float sx : {-1.0F, 1.0F})
            for (const float sy : {-1.0F, 1.0F}) {
                const Pt corner{24.0F * sx, -41.0F + 9.0F * sy};
                canvas->AddLine(Screen(corner), Screen({corner.x - 6.0F * sx, corner.y}), style.rim, Len(1.5F));
                canvas->AddLine(Screen(corner), Screen({corner.x, corner.y - 6.0F * sy}), style.rim, Len(1.5F));
            }
    } else if (style.diamonds) {
        canvas->AddLine(Screen({-26.0F, -31.0F}), Screen({26.0F, -31.0F}), style.rim2, Len(1.0F));
        for (const float x : {-28.0F, 28.0F}) Diamond({x, -31.0F}, 2.5F, style.rim);
    } else {
        if (!style.rim2 && style.face == kBlack) canvas->AddRectFilled(Screen(kTopLeft), Screen(kBottomRight), style.face, Len(2.0F));
        canvas->AddRect(Screen(kTopLeft), Screen(kBottomRight), style.fineScale ? style.rim2 : style.rim, style.fineScale ? 0.0F : Len(2.0F), 0, Len(1.0F));
    }
}

std::string TimeLeft(float seconds);
void HeadingTape(const View& v);
void DepthTape(const View& v);

// A small dial on the speedometer's face at `c`: `share` of the way from `from` to `to`, its red zone at the `from` end
// (fuel) or the `to` end (heat); `name` under it, then `detail`.
void SmallDial(Pt c, float share, const char* from, const char* to, bool redAtTo, bool warn, const std::string& name, const std::string& detail)
{
    constexpr float kR = 28.0F, kE = -60.0F, kF = 60.0F;
    Arc(c, kR, kE, kF, style.ink, 1.5F);
    for (int i = 0; i <= 4; ++i) Spoke(c, kR - (i % 2 ? 3.0F : 6.0F), kR, kE + (kF - kE) * static_cast<float>(i) / 4.0F, style.ink, 1.5F);
    if (redAtTo) Arc(c, kR, kF - 17.0F, kF, theme::Warning, 3.0F);
    else Arc(c, kR, kE, kE + 17.0F, theme::Warning, 3.0F);
    const Pt e = Polar(c, kR - 12.0F, kE + 8.0F), f = Polar(c, kR - 12.0F, kF - 8.0F);
    Label({e.x, e.y - 5.0F}, 9.0F, from, warn && !redAtTo ? theme::Warning : style.ink);
    Label({f.x, f.y - 5.0F}, 9.0F, to, warn && redAtTo ? theme::Warning : style.ink);
    Label({c.x, c.y + 9.0F}, 8.0F, name, style.muted);
    if (!detail.empty()) Label({c.x, c.y + 19.0F}, 8.0F, detail, warn ? theme::Warning : style.muted);
    Spoke(c, -4.0F, kR - 3.0F, kE + (kF - kE) * std::clamp(share, 0.0F, 1.0F), style.needle, 2.0F);
    Disc(c, 3.0F, style.ink);
}

// On the speedometer's face, in the quarter past the speed scale's end, right of the speed readout. Its label is the
// vehicle's fuel (fuel::MeterName), whatever the style.
void FuelDial(float charge, const char* name, std::optional<float> secondsLeft)
{
    // Time left as h:mm:ss or m:ss, digits only, so no language needs a word for it.
    SmallDial({56.0F, 52.0F}, charge, "E", "F", false, charge <= fuel::kLowCharge, i18n::Text(name), secondsLeft ? TimeLeft(*secondsLeft) : std::string());
}

// Nuclear Winter's engine temperature, mirroring the fuel dial left of the speed readout: cold to hot, the anti-freeze
// level under it.
void TempDial(float heat, float antifreeze)
{
    SmallDial({-56.0F, 52.0F}, heat, "C", "H", true, heat >= fuel::kHotHeat || antifreeze <= fuel::kLowCharge, i18n::Text("TEMP"),
        std::format("{:.0f}%", std::clamp(antifreeze, 0.0F, 1.0F) * 100.0F));
}

// The screen's bottom-right corner in stage units: past the stage's own 1920 x 1080 on a wider screen, as BeginMenu
// fits and centres it.
ImVec2 ScreenCorner()
{
    const ImVec2 origin = fo4::Stage(0.0F, 0.0F), display = ImGui::GetIO().DisplaySize;
    return {(display.x - origin.x) / fo4::Px(1.0F), (display.y - origin.y) / fo4::Px(1.0F)};
}

// Cluster units left of the pivot: a submarine's depth tape is past the health arc.
float ClusterLeft(const View& v) { return kLeftOfPivot + (v.depth ? kDepthRoom : 0.0F); }

// Stage units: right of the pivot reaches the magazine's readout, else the dial.
ImVec2 ClusterSize(const View& v)
{
    const float right = v.hasWeapon ? 126.0F + std::max(90.0F, LabelWidth(10.0F, v.weapon, false)) : kFace;
    return {(ClusterLeft(v) + right) * kScale, (kTop + kBottom) * kScale};
}

// Its box's top-left at stage (x, y).
// The meter beside the health: the boost's, or a ship's shield.
struct SideMeter {
    float fill;
    ImU32 color;
};

std::optional<SideMeter> SideMeterOf(const View& v)
{
    if (v.shield) return SideMeter{*v.shield, *v.shield < 0.15F ? theme::Warning : style.boost};
    if (v.hasBoost) return SideMeter{v.boost, v.boosting ? style.light : v.boost < 0.15F ? theme::Warning : style.boost};
    return std::nullopt;
}

void Cluster(const View& v, float x, float y)
{
    pivotX = x + ClusterLeft(v) * kScale;
    pivotY = y + kTop * kScale;
    const Pt pivot{};
    if (!v.name.empty()) Label({0.0F, -158.0F}, 14.0F, v.name, style.ink, fo4::Align::Center, true);
    if (v.health) {
        const ImU32 color = *v.health * 100.0F <= kFirePercent ? theme::Warning : style.health;
        const float wrenchAt = kHealthFrom - kArcIcon;
        Bar(kHealthFrom, kHealthTo, *v.health, color, "hud.condition", wrenchAt);
        const Pt wrench = Polar({}, kOuter, wrenchAt);
        if (v.healthMax) Label({wrench.x + 8.0F + kSpacing, wrench.y + 1.0F}, 10.0F, HealthText(*v.health, v.healthMax), color, fo4::Align::Left, true);
    }
    if (const auto side = SideMeterOf(v)) Bar(kBoostFrom, kBoostTo, side->fill, side->color, "damage.energy", kBoostTo + kArcIcon);
    if (v.hasWeapon) Magazine(v);
    Housing();

    // No engine or gearbox (maxRpm 0): no RPM ring or gear. A boat's dial reads knots, with its heading in place of the gear.
    const bool marine = v.kind == HudKind::kMarine;
    const bool gearbox = !marine && v.maxRpm > 0.0F;
    if (gearbox) {
        const float lit = std::clamp(v.rpm / v.maxRpm, 0.0F, 1.0F), red = v.redlineRpm > 0.0F ? std::min(1.0F, v.redlineRpm / v.maxRpm) : 1.0F;
        const auto at = [](float share) { return kSweepFrom + (kSweepTo - kSweepFrom) * share; };
        if (style.segmentedRing) {
            constexpr int kSegments = 32;
            for (int i = 0; i < kSegments; ++i) {
                const float share = static_cast<float>(i) / kSegments, from = at(share);
                const bool redZone = share >= red;
                Arc(pivot, kRpmRing, from + 1.0F, at(share + 1.0F / kSegments) - 1.0F,
                    share < lit ? (redZone ? theme::Warning : style.accent) : (redZone ? style.redTrack : style.track), style.ring);
            }
        } else {
            Arc(pivot, kRpmRing, at(0.0F), at(1.0F), style.track, style.ring);
            Arc(pivot, kRpmRing, at(red), at(1.0F), style.redTrack, style.ring);
            Arc(pivot, kRpmRing, at(0.0F), at(std::min(lit, red)), style.accent, style.ring);
            if (lit > red) Arc(pivot, kRpmRing, at(red), at(lit), theme::Warning, style.ring);
        }
    }

    constexpr float kKmhPerKnot = 1.852F;
    const auto speed = marine ? SpeedReading{v.speedKmh / kKmhPerKnot, "KN"} : SpeedShown(v.speedKmh, v.imperial);
    const auto scale = SpeedScaleFor(marine ? v.topSpeedKmh / kKmhPerKnot : SpeedShown(v.topSpeedKmh, v.imperial).value);
    const auto angleOf = [&](float value) { return kSweepFrom + (kSweepTo - kSweepFrom) * std::clamp(value / scale.max, 0.0F, 1.0F); };
    const int quarters = static_cast<int>(std::lround(scale.max / scale.step * 4.0F));
    for (int q = 0; q <= quarters; ++q) {
        const float value = scale.step * static_cast<float>(q) / 4.0F, deg = angleOf(value);
        const bool major = q % 4 == 0;
        Spoke(pivot, kTicks - (major ? 11.0F : q % 2 ? 3.0F : 6.0F), kTicks, deg, style.ink, major ? (style.fineScale ? 1.2F : 2.0F) : 1.0F);
        if (major) {
            const Pt at = Polar(pivot, 76.0F, deg);
            Label({at.x, at.y - 6.0F}, 12.0F, std::format("{:.0f}", value), style.ink);
        }
    }
    if (gearbox) {
        GearFrame();
        Label({0.0F, -49.0F}, 15.0F, v.selector == 'D' ? std::format("D{}", v.gear) : std::string(1, v.selector), style.accent, fo4::Align::Center, true);
    }
    if (v.headlights) Label({0.0F, marine ? 58.0F : -22.0F}, 9.0F, style.lowerUnit ? i18n::Text("lights") : i18n::Text("LIGHTS"), style.ink);
    Label({0.0F, 21.0F}, 22.0F, std::format("{:.0f}", std::abs(speed.value)), style.accent, fo4::Align::Center, true);
    Label({0.0F, 43.0F}, 9.0F, style.lowerUnit ? (marine ? "kn" : v.imperial ? "mph" : "km/h") : speed.unit, style.ink);
    if (v.fuel) FuelDial(*v.fuel, v.pedalling ? "PEDAL" : v.fuelName.c_str(), v.fuelSeconds);
    if (v.engineHeat && v.antifreeze) TempDial(*v.engineHeat, *v.antifreeze);
    if (marine) HeadingTape(v);

    const float needleWidth = style.fineScale ? 2.0F : 3.0F;
    Spoke(pivot, -14.0F, 92.0F, angleOf(std::abs(speed.value)), style.needle, needleWidth);
    Disc(pivot, style.fineScale ? 4.0F : 6.0F, style.needle);
    Disc(pivot, style.fineScale ? 1.5F : 2.5F, kBlack);
    if (v.depth) DepthTape(v);
}

// Red, flashing (0.6 s lit a second) just above the speedometer (`top`, its stage top), while the engine is dead for want
// of fuel.
constexpr float kFuelEmptySize = 16.0F, kFuelEmptyRoom = 24.0F;
// theme::Warning is amber; power armor's empty-core warning is red.
constexpr ImU32 kFuelEmptyRed = IM_COL32(0xE8, 0x2A, 0x2A, 0xFF);
void FuelEmpty(std::string_view fuelName, const char* icon, float centre, float top)
{
    if (std::fmod(ImGui::GetTime(), 1.0) >= 0.6) return;
    const auto text = fuelName == "OIL" ? i18n::Text("OUT OF OIL") : fuelName == "COOLANT" ? i18n::Text("OUT OF COOLANT")
                    : fuelName == "FUSION CORE" ? i18n::Text("FUSION CORE EMPTY")
                                                : std::string(fuelName) + " EMPTY";
    if (!icon) return StageText(centre, top - kFuelEmptyRoom, kFuelEmptySize, text, kFuelEmptyRed, fo4::Align::Center, true);
    // The fuel's icon left of the words, the pair centred.
    constexpr float kIcon = 20.0F, kIconGap = 6.0F;
    const float width = StageTextWidth(kFuelEmptySize, text, true), left = centre - (width + kIcon + kIconGap) / 2;
    // DrawGame: the style's own art for the key (fuel.core is power armor's core), which ShadowIcon's plain lookup misses.
    fusionui::icons::DrawGame(fo4::Canvas(), icon, fo4::Stage(left + kIcon / 2, top - kFuelEmptyRoom + kFuelEmptySize / 2 + 1.0F), fo4::Px(kIcon), kFuelEmptyRed);
    StageText(left + kIcon + kIconGap, top - kFuelEmptyRoom, kFuelEmptySize, text, kFuelEmptyRed, fo4::Align::Left, true);
}

// A sight's reticle file, loaded once; one that does not load draws the drawn one (the catalog load logs a missing file).
const fusionui::Texture* SightTexture(ID3D11Device* device, const std::filesystem::path& file)
{
    static std::map<std::filesystem::path, std::optional<fusionui::Texture>> loaded;
    if (!device || file.empty()) return nullptr;
    auto [it, fresh] = loaded.try_emplace(file);
    if (fresh) {
        const bool dds = file.extension() == ".dds" || file.extension() == ".DDS";
        it->second = dds ? fusionui::LoadDds(device, file) : fusionui::LoadImageFile(device, file);
    }
    return it->second ? &*it->second : nullptr;
}

// The weapon's reticle at the aim point, opened to the bloom's edge (never under its rest size), projected for the
// frame being drawn; nothing when the point is behind the camera or off screen.
void Reticle(const View& view, ID3D11Device* device)
{
    const auto& at = *view.aimPoint;
    const auto projected = fo4::hud::Project(at[0], at[1], at[2]);
    if (!projected) return;
    const ImVec2 c = *projected;
    const auto edge = view.reticleEdge ? fo4::hud::Project((*view.reticleEdge)[0], (*view.reticleEdge)[1], (*view.reticleEdge)[2]) : std::nullopt;
    const float rest = fo4::Px(view.aiming ? 10.0F : 18.0F), cap = ImGui::GetIO().DisplaySize.y * 0.25F;
    const float r = std::clamp(edge ? std::hypot(edge->x - c.x, edge->y - c.y) : 0.0F, rest, std::max(rest, cap));
    auto* canvas = fo4::Canvas();
    if (const auto* texture = SightTexture(device, view.crosshairFile)) {
        canvas->AddImage(texture->Id(), {c.x - r, c.y - r}, {c.x + r, c.y + r});
        return;
    }
    const auto ink = theme::Hud(theme::Ink);
    const float line = fo4::Px(2.0F), tick = fo4::Px(9.0F), dot = fo4::Px(2.0F);
    using reticle::Style;
    switch (view.crosshair) {
    case Style::kCross:
        // Four ticks round a gap that is the cone.
        for (const auto& [x, y] : {std::pair{1.0F, 0.0F}, {-1.0F, 0.0F}, {0.0F, 1.0F}, {0.0F, -1.0F}})
            canvas->AddLine({c.x + x * r * 0.6F, c.y + y * r * 0.6F}, {c.x + x * (r * 0.6F + tick), c.y + y * (r * 0.6F + tick)}, ink, line);
        canvas->AddCircleFilled(c, dot, ink);
        break;
    case Style::kCannon:
        // Wings either side of the cone, a chevron on the line and a short range ladder under it.
        canvas->AddLine({c.x - r - tick * 1.6F, c.y}, {c.x - r, c.y}, ink, line);
        canvas->AddLine({c.x + r, c.y}, {c.x + r + tick * 1.6F, c.y}, ink, line);
        canvas->AddLine({c.x - tick * 0.6F, c.y + tick * 0.6F}, c, ink, line);
        canvas->AddLine(c, {c.x + tick * 0.6F, c.y + tick * 0.6F}, ink, line);
        for (int rung = 1; rung <= 3; ++rung) {
            const float y = c.y + r + static_cast<float>(rung) * tick * 0.7F, w = tick * (rung % 2 ? 0.5F : 0.8F);
            canvas->AddLine({c.x - w, y}, {c.x + w, y}, ink, fo4::Px(1.5F));
        }
        break;
    case Style::kMissile:
        // A lock box: four corner brackets.
        for (const float sx : {-1.0F, 1.0F})
            for (const float sy : {-1.0F, 1.0F}) {
                const ImVec2 corner{c.x + sx * r, c.y + sy * r};
                canvas->AddLine(corner, {corner.x - sx * tick, corner.y}, ink, line);
                canvas->AddLine(corner, {corner.x, corner.y - sy * tick}, ink, line);
            }
        canvas->AddCircleFilled(c, dot, ink);
        break;
    case Style::kFlame:
        // A wide broken ring.
        for (int arc = 0; arc < 8; ++arc) {
            const float from = static_cast<float>(arc) * kPi / 4.0F + 0.12F;
            canvas->PathArcTo(c, r, from, from + kPi / 4.0F - 0.24F, 6);
            canvas->PathStroke(ink, 0, line);
        }
        break;
    case Style::kBomb:
        canvas->AddQuad({c.x, c.y - r}, {c.x + r, c.y}, {c.x, c.y + r}, {c.x - r, c.y}, ink, line);
        canvas->AddCircleFilled(c, dot, ink);
        break;
    case Style::kDot:
        canvas->AddCircleFilled(c, dot * 1.5F, ink);
        break;
    default:
        canvas->AddCircle(c, r, ink, 32, line);
        canvas->AddCircleFilled(c, dot, ink);
    }
}

// A gun sight: its reticle as tall as the screen, on the gun's line (the screen's middle off screen), and the zoom
// under it. Without a file of its own: a drawn telescope reticle.
void Sight(const View::Sight& sight, const std::optional<std::array<float, 3>>& aimPoint, ID3D11Device* device)
{
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    const auto projected = aimPoint ? fo4::hud::Project((*aimPoint)[0], (*aimPoint)[1], (*aimPoint)[2]) : std::nullopt;
    const ImVec2 c = projected.value_or(ImVec2{display.x / 2, display.y / 2});
    const float half = display.y / 2;
    auto* canvas = fo4::Canvas();
    if (const auto* texture = SightTexture(device, sight.reticle)) {
        canvas->AddImage(texture->Id(), {c.x - half, c.y - half}, {c.x + half, c.y + half});
    } else {
        // A gunner's telescope: dark edges, thin dark lines across the whole view, a mil scale along the horizontal
        // (a long numbered tick each 8, a short one between), a ring on the line and a range ladder under it.
        constexpr ImU32 kShade = IM_COL32(0, 0, 0, 150), kClear = IM_COL32(0, 0, 0, 0), kInk = IM_COL32(12, 12, 12, 235);
        const float band = display.y * 0.22F;
        canvas->AddRectFilledMultiColor({0, 0}, {display.x, band}, kShade, kShade, kClear, kClear);
        canvas->AddRectFilledMultiColor({0, display.y - band}, display, kClear, kClear, kShade, kShade);
        canvas->AddRectFilledMultiColor({0, 0}, {band, display.y}, kShade, kClear, kClear, kShade);
        canvas->AddRectFilledMultiColor({display.x - band, 0}, display, kClear, kShade, kShade, kClear);
        const float line = fo4::Px(1.5F), mil4 = half * 0.11F, ring = half * 0.045F;
        canvas->AddLine({0, c.y}, {display.x, c.y}, kInk, line);
        canvas->AddLine({c.x, 0}, {c.x, display.y}, kInk, line);
        canvas->AddCircle(c, ring, kInk, 40, line);
        const float textSize = fo4::Px(26.0F);
        for (int step = 1; step <= 8; ++step) {
            const bool numbered = step % 2 == 0;
            const float reach = half * (numbered ? 0.085F : 0.045F);
            for (const float side : {-1.0F, 1.0F}) {
                const float x = c.x + side * mil4 * static_cast<float>(step);
                canvas->AddLine({x, c.y - reach}, {x, c.y + reach}, kInk, line);
                if (!numbered) continue;
                const auto label = std::to_string(step * 4);
                const ImVec2 size = ImGui::GetFont()->CalcTextSizeA(textSize, FLT_MAX, 0, label.c_str());
                canvas->AddText(ImGui::GetFont(), textSize, {x - size.x / 2, c.y - reach - size.y - fo4::Px(4.0F)}, kInk, label.c_str());
            }
        }
        for (int rung = 0; rung < 8; ++rung) {
            const float y = c.y + ring + half * 0.012F + static_cast<float>(rung) * half * 0.022F, w = ring * (rung % 2 ? 0.45F : 0.65F);
            canvas->AddLine({c.x - w, y}, {c.x + w, y}, kInk, fo4::Px(2.5F));
        }
    }
    StageText(960.0F, 900.0F, 22.0F, std::format("{:.1f}x", sight.zoom), theme::Hud(theme::Ink), fo4::Align::Center, true);
}

// A key at (x, y), the row's top, in bold: a gamepad's as its words and button glyphs. Returns its width; `draw` false
// only measures. `key` stays English, which PadKeyOf reads; its words are translated as drawn.
float Key(float x, float y, float size, const std::string& key, ImU32 ink, bool draw, bool gamepad)
{
    const auto pad = gamepad ? PadKeyOf(key) : std::nullopt;
    if (!pad) {
        const auto shown = i18n::Text(key);
        if (draw) StageText(x, y, size, shown, ink, fo4::Align::Left, true);
        return StageTextWidth(size, shown, true);
    }
    const float glyph = size * 0.55F, gap = size * 0.28F, start = x;
    const auto words = [&](std::string_view text) {
        if (text.empty()) return;
        const auto shown = i18n::Text(text);
        if (draw) StageText(x, y, size, shown, ink, fo4::Align::Left, true);
        x += StageTextWidth(size, shown, true) + gap;
    };
    words(pad->before);
    for (const auto button : pad->buttons) {
        if (pad->chord && button != pad->buttons.front()) words("+");
        const float width = fusionui::common::PadGlyphWidth(fo4::Px(glyph), button) / fo4::Px(1.0F);
        if (draw) fusionui::common::PadGlyph(fo4::Canvas(), fo4::Stage(x + width / 2, y + size * 0.6F), fo4::Px(glyph), button, ink);
        x += width + gap;
    }
    words(pad->after);
    return x - gap - start;
}

// The kit's panel in the style (backing and frame), over stage units. FO4's has the shaded background its boxed HUD
// widgets (the quick-loot box) draw: the keys sit over the world.
void Panel(float x0, float y0, float x1, float y1)
{
    const float s = draw::Scale();
    frames::Panel(x0 / s, y0 / s, (x1 - x0) / s, (y1 - y0) / s, style.ink, true);
}

using Controls = std::vector<std::pair<std::string, std::string>>;
constexpr float kControlSize = 17.0F, kControlLine = 26.0F, kControlPad = 14.0F, kControlGap = 22.0F;

float KeysWidth(const Controls& controls, bool gamepad)
{
    float keys = 0.0F;
    for (const auto& [key, action] : controls) keys = std::max(keys, Key(0.0F, 0.0F, kControlSize, key, 0, false, gamepad));
    return keys;
}

// Stage units.
ImVec2 ControlsSize(const Controls& controls, bool gamepad)
{
    float actions = 0.0F;
    for (const auto& [key, action] : controls) actions = std::max(actions, StageTextWidth(kControlSize, action));
    const float rows = static_cast<float>(controls.size());
    return {kControlPad * 2.0F + KeysWidth(controls, gamepad) + kControlGap + actions, kControlPad * 2.0F + kControlLine * rows - (kControlLine - kControlSize)};
}

// The panel's top-left at stage (x0, y0), in the cluster's style: the keys in bold in one column, what each does in the
// next, a rule between them.
void DrawControls(const Controls& controls, float x0, float y0, bool gamepad)
{
    constexpr float kSize = kControlSize, kLine = kControlLine, kPad = kControlPad, kGap = kControlGap;
    const float keys = KeysWidth(controls, gamepad);
    const ImVec2 size = ControlsSize(controls, gamepad);
    const float right = x0 + size.x, bottom = y0 + size.y;
    Panel(x0, y0, right, bottom);
    const float rule = x0 + kPad + keys + kGap / 2.0F;
    fo4::Canvas()->AddLine(fo4::Stage(rule, y0 + kPad), fo4::Stage(rule, bottom - kPad), style.rim2 ? style.rim2 : style.track, fo4::Px(1.0F));
    float y = y0 + kPad;
    for (const auto& [key, action] : controls) {
        Key(x0 + kPad, y, kSize, key, style.accent, true, gamepad);
        StageText(rule + kGap / 2.0F, y, kSize, action, style.ink);
        y += kLine;
    }
}

// The kit's bottom hint bar, raised over the compass.
void LandHint(const View& view)
{
    const std::array<fo4::Hint, 1> hints{{{FUSIONUI_PAD_A, "L", view.landHint.c_str()}}};
    fo4::BeginMenu("##b21-vehicle-hint", 0.0F, fo4::kFo4Stage);
    if (view.look.game == Game::kFallout76) fo76::HintBar(hints, 600.0F, fo4::kFo4Stage.w / 2, fo76::theme::Hud(fo76::theme::Ink), fo4::kFo4Stage.h / 1080.0F, true, false);
    else fusionui::styles::controls::Hints(hints, 600.0F, style.ink, false, -1, fo4::Align::Center, view.gamepad);
    fo4::EndMenu();
}

// --- The other layouts: one gap (kSpacing) between every element, text centred on its capitals in its row ---------


// Text at stage x whose capitals fill the row from `top`.
void RowText(float x, float top, float px, std::string_view text, ImU32 color, fo4::Align align = fo4::Align::Left, bool bold = false)
{
    const float s = draw::Scale();
    StageText(x, draw::TextTop(top / s, px * kCap / s, px / s, bold) * s, px, text, color, align, bold);
}

// RowText in the cluster's units round the pivot.
void RowLabel(Pt at, float size, std::string_view text, ImU32 color, fo4::Align align = fo4::Align::Center, bool bold = false)
{
    RowText(pivotX + at.x * kScale, pivotY + at.y * kScale, size * kScale, text, color, align, bold);
}

void StageIcon(std::string_view key, float x, float y, float size, ImU32 tint)
{
    fusionui::icons::DrawGame(fo4::Canvas(), key, fo4::Stage(x, y), fo4::Px(size), tint);
}

// shortcut: Fusion UI has no icon key for food, so the carrot is its icon font's own glyph; use the key once it has one.
void Carrot(float x, float y, float size, ImU32 tint)
{
    auto* font = fusionui::common::CurrentFonts().icons;
    if (!font) return;
    constexpr const char* kCarrot = "\xEF\x9E\x87";
    const float px = fo4::Px(size);
    const ImVec2 extent = font->CalcTextSizeA(px, FLT_MAX, 0.0F, kCarrot), at = fo4::Stage(x, y);
    fo4::Canvas()->AddText(font, px, {at.x - extent.x / 2, at.y - extent.y / 2}, tint, kCarrot);
}

// What the vehicle burns, as an icon.
void FuelIcon(const View& v, float x, float y, float size, ImU32 tint)
{
    if (v.fuelName == "FOOD") Carrot(x, y, size, tint);
    else StageIcon(v.fuelIcon ? v.fuelIcon : "item.type.misc", x, y, size, tint);
}

// A slanted segment, its top-left corner at (x, y) in stage units.
void Segment(float x, float y, float w, float h, ImU32 color)
{
    const float skew = std::min(4.0F, h * 0.35F);
    fo4::Canvas()->AddQuadFilled(fo4::Stage(x + skew, y), fo4::Stage(x + w + skew, y), fo4::Stage(x + w, y + h), fo4::Stage(x, y + h), color);
}

// `count` segments from x0 to x1, lit up to `fill`; from `red` on lit in the warning colour, unlit in the red track. Rising: each
// taller than the last, on one baseline.
void Segments(float x0, float x1, float y, float h, float fill, ImU32 color, int count, float red = 2.0F, bool rising = false)
{
    constexpr float kSplit = 3.0F;
    const float pitch = (x1 - x0 + kSplit) / static_cast<float>(count);
    for (int i = 0; i < count; ++i) {
        const float share = static_cast<float>(i) / static_cast<float>(count);
        const bool lit = share < fill, hot = share >= red;
        const ImU32 ink = lit ? (hot ? theme::Warning : color) : (hot ? style.redTrack : style.track);
        const float height = rising ? h * (0.27F + 0.73F * static_cast<float>(i) / static_cast<float>(count - 1)) : h;
        Segment(x0 + pitch * static_cast<float>(i), y + h - height, pitch - kSplit, height, ink);
    }
}

std::string TimeLeft(float seconds)
{
    const auto s = static_cast<long long>(std::min(seconds, 99.0F * 3600.0F));
    return s >= 3600 ? std::format("{}:{:02}:{:02}", s / 3600, s / 60 % 60, s % 60) : std::format("{}:{:02}", s / 60, s % 60);
}

// One of the health, boost and fuel rows.
struct Meter {
    enum class Icon : std::uint8_t { kHealth, kBoost, kFuel, kTemp } icon;
    float fill;
    ImU32 color;
    std::string value;
};

std::vector<Meter> Meters(const View& v)
{
    std::vector<Meter> meters;
    if (v.health)
        meters.push_back({Meter::Icon::kHealth, *v.health, *v.health * 100.0F <= kFirePercent ? theme::Warning : style.health,
                          HealthText(*v.health, v.healthMax)});
    if (const auto side = SideMeterOf(v))
        meters.push_back({Meter::Icon::kBoost, side->fill, side->color, std::format("{:.0f}%", std::clamp(side->fill, 0.0F, 1.0F) * 100.0F)});
    if (v.fuel)
        meters.push_back({Meter::Icon::kFuel, *v.fuel, *v.fuel <= fuel::kLowCharge ? theme::Warning : style.ink,
                          v.pedalling ? i18n::Text("PEDAL") : v.fuelSeconds ? TimeLeft(*v.fuelSeconds) : std::format("{:.0f}%", std::clamp(*v.fuel, 0.0F, 1.0F) * 100.0F)});
    // The bar is the engine's heat; the number its anti-freeze.
    if (v.engineHeat && v.antifreeze)
        meters.push_back({Meter::Icon::kTemp, *v.engineHeat, *v.engineHeat >= fuel::kHotHeat || *v.antifreeze <= fuel::kLowCharge ? theme::Warning : style.ink,
                          std::format("{:.0f}%", std::clamp(*v.antifreeze, 0.0F, 1.0F) * 100.0F)});
    return meters;
}

constexpr float kMeterH = 12.0F, kMeterIcon = 15.0F, kValuePx = 11.0F;

float ValuesWidth(const std::vector<Meter>& meters, float least = 0.0F)
{
    for (const auto& m : meters) least = std::max(least, StageTextWidth(kValuePx, m.value));
    return least;
}

// The meters one under another from `top`, their bars from x0 to x1 (icons a gap left of x0, values right-aligned at `right`).
// Returns the bottom of the last.
float MeterRows(const View& v, const std::vector<Meter>& meters, float x0, float x1, float right, float top, int segments)
{
    for (const auto& m : meters) {
        Segments(x0, x1, top, kMeterH, std::clamp(m.fill, 0.0F, 1.0F), m.color, segments);
        const float ix = x0 - kSpacing - kMeterIcon / 2, iy = top + kMeterH / 2;
        if (m.icon == Meter::Icon::kFuel) FuelIcon(v, ix, iy, kMeterIcon, m.color);
        else StageIcon(m.icon == Meter::Icon::kHealth ? "hud.condition" : m.icon == Meter::Icon::kTemp ? "fuel.coolant" : "damage.energy", ix, iy, kMeterIcon, m.color);
        RowText(right, top + (kMeterH - kValuePx * kCap) / 2, kValuePx, m.value, style.muted, fo4::Align::Right);
        top += kMeterH + kSpacing;
    }
    return top - kSpacing;
}

constexpr float kWeaponPx = 13.0F;

// The weapon and its rounds on one line, right-aligned at `right` from `top`: the name (RELOADING while it refills), then the
// rounds loaded of the magazine and the reserve. Returns its width.
float WeaponLine(const View& v, float right, float top, bool draw)
{
    if (v.hook) {
        if (draw) RowText(right, top, kWeaponPx, v.weapon, style.accent, fo4::Align::Right, true);
        return StageTextWidth(kWeaponPx, v.weapon, true);
    }
    const int capacity = std::max(1, v.capacity), loaded = ammo::Loaded(v.power, capacity);
    auto count = std::format("{}/{}", loaded, capacity);
    if (v.reserve) count += std::format(" \xC2\xB7 {}", *v.reserve);
    const bool reloading = v.reloading || v.reloadSeconds;
    const std::string name = reloading ? ReloadText(v) : v.weapon;
    const float countWidth = StageTextWidth(kWeaponPx, count, true);
    if (draw) {
        RowText(right, top, kWeaponPx, count, loaded == 0 ? theme::Warning : style.accent, fo4::Align::Right, true);
        RowText(right - countWidth - kSpacing, top + (kWeaponPx - kValuePx) * kCap, kValuePx, name, reloading ? style.light : style.muted, fo4::Align::Right);
    }
    return countWidth + kSpacing + StageTextWidth(kValuePx, name);
}

// Bars: the speed digits beside a column of bars (the rising speed bar, the RPM bar, health, boost and fuel), the gear, unit
// and lights over the digits and the name under them; the weapon on a line under it all. Stage units, its top-left at (x, y).
ImVec2 Bars(const View& v, float x, float y, bool draw)
{
    constexpr float kSpeedH = 33.0F, kRpmH = 9.0F, kBarW = 216.0F, kGearH = 24.0F, kGearPx = 15.0F, kUnitPx = 11.0F, kLightsPx = 9.0F, kNamePx = 16.0F;
    const bool gearbox = v.maxRpm > 0.0F;
    const auto meters = Meters(v);
    const auto speed = SpeedShown(v.speedKmh, v.imperial);
    const auto scale = SpeedScaleFor(SpeedShown(v.topSpeedKmh, v.imperial).value);
    const auto top = std::format("{:.0f}", scale.max);
    const float valuesW = ValuesWidth(meters, std::max(StageTextWidth(kValuePx, top), gearbox ? StageTextWidth(kValuePx, "RPM") : 0.0F));
    const float rows = kSpeedH + (gearbox ? kSpacing + kRpmH : 0.0F) + static_cast<float>(meters.size()) * (kSpacing + kMeterH);
    const char* unit = style.lowerUnit ? (v.imperial ? "mph" : "km/h") : speed.unit;
    const std::string lights = style.lowerUnit ? i18n::Text("lights") : i18n::Text("LIGHTS");
    const std::string gear = v.selector == 'D' ? std::format("D{}", v.gear) : std::string(1, v.selector);
    const float boxW = StageTextWidth(kGearPx, "D8", true) + kSpacing * 2;
    const float gearRowW = (gearbox ? boxW + kSpacing : 0.0F) + StageTextWidth(kUnitPx, unit) + (v.headlights ? kSpacing + StageTextWidth(kLightsPx, lights) : 0.0F);
    const float nameH = v.name.empty() ? 0.0F : kNamePx * kCap + kSpacing;
    const float digitsPx = std::max(30.0F, (rows - kGearH - kSpacing - nameH) / kCap);
    const auto digits = std::format("{:03.0f}", std::min(std::abs(speed.value), 999.0F));
    const float leftW = std::max({StageTextWidth(digitsPx, digits, true), gearRowW, v.name.empty() ? 0.0F : StageTextWidth(kNamePx, v.name, true)});
    const float width = leftW + kSpacing + kMeterIcon + kSpacing + kBarW + kSpacing + valuesW;
    const float weaponH = v.hasWeapon ? kSpacing + kWeaponPx * kCap : 0.0F;
    const float weaponW = v.hasWeapon ? WeaponLine(v, 0, 0, false) : 0.0F;
    if (!draw) return {std::max(width, weaponW), rows + weaponH};

    const float right = x + std::max(width, weaponW), bx1 = right - valuesW - kSpacing, bx0 = bx1 - kBarW;
    float row = y;
    Segments(bx0, bx1, row, kSpeedH, std::abs(speed.value) / scale.max, style.ink, 30, 2.0F, true);
    RowText(right, row + kSpeedH - kValuePx * kCap, kValuePx, top, style.muted, fo4::Align::Right);
    row += kSpeedH + kSpacing;
    if (gearbox) {
        const float red = v.redlineRpm > 0.0F ? std::min(1.0F, v.redlineRpm / v.maxRpm) : 2.0F;
        Segments(bx0, bx1, row, kRpmH, std::clamp(v.rpm / v.maxRpm, 0.0F, 1.0F), style.accent, 30, red);
        RowText(right, row + (kRpmH - kValuePx * kCap) / 2, kValuePx, "RPM", style.muted, fo4::Align::Right);
        row += kRpmH + kSpacing;
    }
    MeterRows(v, meters, bx0, bx1, right, row, 20);

    const float dx = bx0 - kSpacing - kMeterIcon - kSpacing;
    float gx = dx;
    if (gearbox) {
        fo4::Canvas()->AddRect(fo4::Stage(dx - boxW, y), fo4::Stage(dx, y + kGearH), style.fineScale ? style.rim2 : style.rim, fo4::Px(2.0F), 0, fo4::Px(1.5F));
        RowText(dx - boxW / 2, y + (kGearH - kGearPx * kCap) / 2, kGearPx, gear, style.accent, fo4::Align::Center, true);
        gx -= boxW + kSpacing;
    }
    RowText(gx, y + (kGearH - kUnitPx * kCap) / 2, kUnitPx, unit, style.ink, fo4::Align::Right);
    if (v.headlights)
        RowText(gx - StageTextWidth(kUnitPx, unit) - kSpacing, y + (kGearH - kLightsPx * kCap) / 2, kLightsPx, lights, style.ink, fo4::Align::Right);
    RowText(dx, y + kGearH + kSpacing, digitsPx, digits, style.accent, fo4::Align::Right, true);
    if (!v.name.empty()) RowText(dx, y + rows - kNamePx * kCap, kNamePx, v.name, style.ink, fo4::Align::Right, true);
    if (v.hasWeapon) WeaponLine(v, right, y + rows + kSpacing, true);
    return {};
}

// The horizon disc round the pivot (cluster units, radius `r`): the ground tilts with the bank and moves with the pitch, a
// pitch line every 10 degrees, the bank scale on the rim with the sky pointer, the aircraft fixed in the middle.
void Horizon(const View& v, float r)
{
    constexpr float kRad = std::numbers::pi_v<float> / 180.0F;
    auto* canvas = fo4::Canvas();
    Disc({}, r, style.face);
    const float bank = v.bankDeg * kRad, perDeg = r / 30.0F;
    // The horizon's normal toward the ground (screen y is down) and its line's direction.
    const Pt n{std::sin(bank), std::cos(bank)}, t{std::cos(bank), -std::sin(bank)};
    const float d = std::clamp(v.pitchDeg, -90.0F, 90.0F) * perDeg;
    const auto side = [&](Pt p) { return p.x * n.x + p.y * n.y - d; };
    constexpr int kSides = 48;
    std::vector<ImVec2> ground;
    for (int i = 0; i < kSides; ++i) {
        const float a0 = 2.0F * std::numbers::pi_v<float> * static_cast<float>(i) / kSides, a1 = 2.0F * std::numbers::pi_v<float> * static_cast<float>(i + 1) / kSides;
        const Pt p{r * std::cos(a0), r * std::sin(a0)}, q{r * std::cos(a1), r * std::sin(a1)};
        const float sp = side(p), sq = side(q);
        if (sp >= 0.0F) ground.push_back(Screen(p));
        if ((sp >= 0.0F) != (sq >= 0.0F)) {
            const float k = sp / (sp - sq);
            ground.push_back(Screen({p.x + (q.x - p.x) * k, p.y + (q.y - p.y) * k}));
        }
    }
    if (ground.size() >= 3) canvas->AddConvexPolyFilled(ground.data(), static_cast<int>(ground.size()), Alpha(style.accent, 80));
    const Pt h{n.x * d, n.y * d};
    if (std::abs(d) < r) {
        const float reach = std::sqrt(r * r - d * d);
        canvas->AddLine(Screen({h.x - t.x * reach, h.y - t.y * reach}), Screen({h.x + t.x * reach, h.y + t.y * reach}), style.accent, Len(1.5F));
    }
    for (const int deg : {-20, -10, 10, 20}) {
        const Pt c{h.x - n.x * perDeg * static_cast<float>(deg), h.y - n.y * perDeg * static_cast<float>(deg)};
        const float half = deg % 20 == 0 ? 20.0F : 13.0F;
        if (std::hypot(c.x, c.y) + half > r * 0.95F) continue;
        canvas->AddLine(Screen({c.x - t.x * half, c.y - t.y * half}), Screen({c.x + t.x * half, c.y + t.y * half}), style.ink, Len(1.2F));
        if (deg % 20 == 0) RowLabel({c.x + t.x * (half + 8.0F), c.y + t.y * (half + 8.0F) - 3.5F}, 7.0F, std::to_string(std::abs(deg)), style.ink);
    }
    for (const float b : {-60.0F, -45.0F, -30.0F, -20.0F, -10.0F, 0.0F, 10.0F, 20.0F, 30.0F, 45.0F, 60.0F}) {
        const bool major = static_cast<int>(b) % 30 == 0;
        Spoke({}, r - (major ? 8.0F : 4.0F), r, b, style.ink, major ? 1.5F : 1.0F);
    }
    canvas->AddCircle(Screen({}), Len(r), style.rim, 64, Len(1.5F));
    const ImVec2 tip = Screen(Polar({}, r - 9.0F, -v.bankDeg)), l = Screen(Polar({}, r - 16.0F, -v.bankDeg - 4.0F)), rr = Screen(Polar({}, r - 16.0F, -v.bankDeg + 4.0F));
    canvas->AddTriangleFilled(tip, l, rr, style.needle);
    for (const float s : {-1.0F, 1.0F}) {
        canvas->AddLine(Screen({s * 34.0F, 0.0F}), Screen({s * 11.0F, 0.0F}), style.needle, Len(3.0F));
        canvas->AddLine(Screen({s * 11.0F, 0.0F}), Screen({s * 11.0F, 6.0F}), style.needle, Len(3.0F));
    }
    Disc({}, 3.0F, style.needle);
}

// A round instrument's case at `c`.
void Case(Pt c, float r)
{
    Disc(c, r, style.face);
    fo4::Canvas()->AddCircle(Screen(c), Len(r), style.rim, 48, Len(1.5F));
}

void Airspeed(const View& v, Pt c, float r)
{
    Case(c, r);
    const auto speed = SpeedShown(v.speedKmh, v.imperial);
    const auto scale = SpeedScaleFor(SpeedShown(v.topSpeedKmh, v.imperial).value);
    const auto angleOf = [&](float value) { return -135.0F + 270.0F * std::clamp(value / scale.max, 0.0F, 1.0F); };
    const int steps = static_cast<int>(std::lround(scale.max / scale.step));
    for (int i = 0; i <= steps * 2; ++i) {
        const bool major = i % 2 == 0;
        Spoke(c, r - (major ? 6.0F : 3.0F), r, angleOf(scale.step * static_cast<float>(i) / 2.0F), style.ink, major ? 1.2F : 0.8F);
    }
    Spoke(c, -4.0F, r - 4.0F, angleOf(std::abs(speed.value)), style.needle, 2.0F);
    Disc(c, 2.5F, style.needle);
    RowLabel({c.x, c.y + r * 0.3F}, 10.0F, std::format("{:.0f}", std::abs(speed.value)), style.accent, fo4::Align::Center, true);
    RowLabel({c.x, c.y + r * 0.3F + 7.0F + kGapU / 2}, 6.0F, style.lowerUnit ? (v.imperial ? "mph" : "km/h") : speed.unit, style.ink);
}

// Ten numerals round the face: the long hand turns once a thousand, the short once ten thousand; the height in a window.
void Altimeter(const View& v, Pt c, float r)
{
    Case(c, r);
    const float height = v.altitude.value_or(0.0F) * (v.imperial ? 3.28084F : 1.0F);
    for (int k = 0; k < 50; ++k) {
        const bool major = k % 5 == 0;
        Spoke(c, r - (major ? 5.0F : 2.5F), r, static_cast<float>(k) * 7.2F, style.ink, major ? 1.2F : 0.7F);
        if (major) {
            const Pt at = Polar(c, r - 11.0F, static_cast<float>(k) * 7.2F);
            RowLabel({at.x, at.y - 2.5F}, 6.0F, std::to_string(k / 5), style.ink);
        }
    }
    const auto shown = std::format("{:04.0f} {}", std::min(height, 99999.0F), v.imperial ? "ft" : "m");
    const float half = LabelWidth(7.0F, shown, true) / 2 + 3.0F;
    auto* canvas = fo4::Canvas();
    canvas->AddRectFilled(Screen({c.x - half, c.y + r * 0.3F - 2.0F}), Screen({c.x + half, c.y + r * 0.3F + 8.0F}), IM_COL32(0, 0, 0, 190), Len(1.5F));
    canvas->AddRect(Screen({c.x - half, c.y + r * 0.3F - 2.0F}), Screen({c.x + half, c.y + r * 0.3F + 8.0F}), style.rim, Len(1.5F), 0, Len(1.0F));
    RowLabel({c.x, c.y + r * 0.3F + 3.0F - 7.0F * kCap / 2}, 7.0F, shown, style.accent, fo4::Align::Center, true);
    Spoke(c, -3.0F, r * 0.45F, height / 10000.0F * 360.0F, style.ink, 3.0F);
    Spoke(c, -4.0F, r - 4.0F, std::fmod(height, 1000.0F) / 1000.0F * 360.0F, style.needle, 2.0F);
    Disc(c, 2.5F, style.needle);
}

// Flight: the horizon in the corner, the airspeed dial over the altimeter beside it (the pair as tall as the horizon), the meters
// under both and the weapon under them, the name over it all. Stage units, its top-left at (x, y).
ImVec2 FlightPanel(const View& v, float x, float y, bool draw)
{
    constexpr float kR = 66.0F, kNamePx = 16.0F;
    const float dr = (2.0F * kR - kGapU) / 4.0F;
    const auto meters = Meters(v);
    const float valuesW = ValuesWidth(meters);
    const float width = (2.0F * dr + kGapU + 2.0F * kR) * kScale;
    const float nameH = v.name.empty() ? 0.0F : kNamePx * kCap + kSpacing;
    const float metersH = static_cast<float>(meters.size()) * (kSpacing + kMeterH);
    const float weaponH = v.hasWeapon ? kSpacing + kWeaponPx * kCap : 0.0F;
    if (!draw) return {std::max(width, v.hasWeapon ? WeaponLine(v, 0, 0, false) : 0.0F), nameH + 2.0F * kR * kScale + metersH + weaponH};

    const float right = x + std::max(width, v.hasWeapon ? WeaponLine(v, 0, 0, false) : 0.0F);
    if (!v.name.empty()) RowText(right, y, kNamePx, v.name, style.ink, fo4::Align::Right, true);
    pivotX = right - kR * kScale;
    pivotY = y + nameH + kR * kScale;
    Horizon(v, kR);
    const float ax = -kR - kGapU - dr;
    Airspeed(v, {ax, -kR + dr}, dr);
    Altimeter(v, {ax, kR - dr}, dr);
    if (v.headlights) RowLabel({ax - dr, -kR - kGapU - 6.0F}, 6.0F, style.lowerUnit ? i18n::Text("lights") : i18n::Text("LIGHTS"), style.ink, fo4::Align::Left);
    const float left = pivotX + (ax - dr) * kScale;
    float row = pivotY + kR * kScale + kSpacing;
    if (!meters.empty()) row = MeterRows(v, meters, left + kMeterIcon + kSpacing, right - valuesW - kSpacing, right, row, 22) + kSpacing;
    if (v.hasWeapon) WeaponLine(v, right, row, true);
    return {};
}

// A walker: its reactor (the fuel) a hexagon whose six wedges light with the charge, the time left inside; its integrity (health) a
// ring of plates round it, lost clockwise from the end; the outer ring the boost (left) and the weapon's charge (right), each
// filling from the bottom; the nukes and their state under it. Cluster units round the pivot; stage size.
ImVec2 Walker(const View& v, float x, float y, bool draw)
{
    constexpr float kHex = 76.0F, kRing = 14.0F, kOuterW = 10.0F, kNameSize = 14.0F, kNuke = 11.0F, kStateSize = 9.0F;
    constexpr float kInteg = kHex + kGapU + kRing / 2, kBoostRing = kInteg + kRing / 2 + kGapU + kOuterW / 2, kExtent = kBoostRing + kOuterW / 2;
    const float nameH = v.name.empty() ? 0.0F : kNameSize * kCap + kGapU;
    const float nukeH = v.nuke == View::Nuke::kNone ? 0.0F : kGapU + kNuke + kGapU + kStateSize * kCap;
    if (!draw) return {2.0F * kExtent * kScale, (nameH + 2.0F * kExtent + nukeH) * kScale};

    pivotX = x + kExtent * kScale;
    pivotY = y + (nameH + kExtent) * kScale;
    auto* canvas = fo4::Canvas();
    if (!v.name.empty()) RowLabel({0.0F, -kExtent - nameH}, kNameSize, v.name, style.ink, fo4::Align::Center, true);
    // Plates `count` to a side from `from` toward `to`, the first `lit` lit.
    const auto plates = [&](float radius, float width, float from, float to, int count, float lit, ImU32 color) {
        const float step = (to - from) / static_cast<float>(count), split = std::copysign(1.5F, step);
        for (int i = 0; i < count; ++i) {
            const float a = from + step * static_cast<float>(i);
            Arc({}, radius, std::min(a + split, a + step - split), std::max(a + split, a + step - split), static_cast<float>(i) < lit * static_cast<float>(count) ? color : style.track, width);
        }
    };
    if (const auto side = SideMeterOf(v)) {
        plates(kBoostRing, kOuterW, -150.0F, -30.0F, 12, std::clamp(side->fill, 0.0F, 1.0F), side->color);
        Icon("hud.ap", Polar({}, kBoostRing, -19.0F), 12.0F, style.boost);
    }
    if (v.hasWeapon && !v.hook) {
        const bool empty = ammo::Loaded(v.power, std::max(1, v.capacity)) == 0;
        plates(kBoostRing, kOuterW, 150.0F, 30.0F, 12, std::clamp(v.power, 0.0F, 1.0F), empty ? theme::Warning : style.ammo);
        Icon("damage.energy", Polar({}, kBoostRing, 19.0F), 12.0F, style.ammo);
        if (v.reloadSeconds) RowLabel(Polar({}, kBoostRing - 14.0F, 90.0F), 9.0F, std::format("{:.1f}s", *v.reloadSeconds), style.light, fo4::Align::Center, true);
    }
    if (v.health) {
        const ImU32 color = *v.health * 100.0F <= kFirePercent ? theme::Warning : style.health;
        plates(kInteg, kRing, -150.0F, 150.0F, 24, std::clamp(*v.health, 0.0F, 1.0F), color);
        Icon("hud.condition", {0.0F, kInteg - 9.0F}, 10.0F, color);
        RowLabel({0.0F, kInteg + 2.0F}, 9.0F, HealthText(*v.health, v.healthMax), style.accent, fo4::Align::Center, true);
    }
    // The reactor.
    std::array<ImVec2, 6> corners{}, inner{};
    const float innerR = kHex - kGapU - 14.0F;
    for (int i = 0; i < 6; ++i) {
        corners[static_cast<std::size_t>(i)] = Screen(Polar({}, kHex, 30.0F + 60.0F * static_cast<float>(i)));
        inner[static_cast<std::size_t>(i)] = Screen(Polar({}, innerR, 30.0F + 60.0F * static_cast<float>(i)));
    }
    const bool low = v.fuel && *v.fuel <= fuel::kLowCharge;
    const int lit = v.fuel ? static_cast<int>(std::ceil(std::clamp(*v.fuel, 0.0F, 1.0F) * 6.0F - 0.01F)) : 0;
    for (int i = 0; i < 6; ++i)
        canvas->AddTriangleFilled(Screen({}), corners[static_cast<std::size_t>((3 + i) % 6)], corners[static_cast<std::size_t>((4 + i) % 6)],
                                  i < lit ? Alpha(low ? theme::Warning : style.accent, 90) : IM_COL32(0, 0, 0, 136));
    canvas->AddPolyline(corners.data(), 6, style.rim, ImDrawFlags_Closed, Len(1.5F));
    canvas->AddConvexPolyFilled(inner.data(), 6, IM_COL32(0, 0, 0, 192));
    canvas->AddPolyline(inner.data(), 6, low ? theme::Warning : style.accent, ImDrawFlags_Closed, Len(1.2F));
    if (v.fuel) {
        FuelIcon(v, pivotX, pivotY - 13.0F * kScale, 13.0F * kScale, low ? theme::Warning : style.accent);
        const auto left = v.pedalling ? i18n::Text("PEDAL") : v.fuelSeconds ? TimeLeft(*v.fuelSeconds) : std::format("{:.0f}%", std::clamp(*v.fuel, 0.0F, 1.0F) * 100.0F);
        RowLabel({0.0F, -3.0F}, 12.0F, left, low ? theme::Warning : style.accent, fo4::Align::Center, true);
    }
    if (v.headlights) RowLabel({0.0F, 12.0F}, 6.0F, style.lowerUnit ? i18n::Text("lights") : i18n::Text("LIGHTS"), style.ink);
    if (v.nuke == View::Nuke::kNone) return {};
    // The loaded nuke first, then a pip a spare up to four, then how many more.
    const float top = kExtent + kGapU;
    const int spares = std::min(v.nukeSpares, 4);
    const auto more = v.nukeSpares > spares ? std::format("+{}", v.nukeSpares - spares) : std::string{};
    const float rowW = static_cast<float>(1 + spares) * (kNuke + kGapU) - kGapU + (more.empty() ? 0.0F : kGapU + LabelWidth(9.0F, more, true));
    float nx = -rowW / 2 + kNuke / 2;
    for (int i = 0; i <= spares; ++i, nx += kNuke + kGapU)
        Icon("hud.explosive.grenade", {nx, top + kNuke / 2}, kNuke, i == 0 ? (v.nuke == View::Nuke::kReady ? style.accent : style.track) : style.ink);
    if (!more.empty()) RowLabel({nx - kNuke / 2, top + (kNuke - 9.0F * kCap) / 2}, 9.0F, more, style.ink, fo4::Align::Left, true);
    const auto state = v.nuke == View::Nuke::kReady ? i18n::Text("READY") : v.nuke == View::Nuke::kOut ? i18n::Text("NONE LEFT") : i18n::Text("RELOADING");
    RowLabel({0.0F, top + kNuke + kGapU}, kStateSize, state, v.nuke == View::Nuke::kOut ? theme::Warning : style.accent, fo4::Align::Center, true);
    return {};
}

// A creature's card: its name and its gait (a chevron lit for each of walk, trot and run), then a row each for health, boost and
// its food, padded two gaps round. Stage units, its top-left at (x, y).
ImVec2 Creature(const View& v, float x, float y, bool draw)
{
    constexpr float kPad = 2.0F * kSpacing, kNamePx = 17.0F, kRowH = 15.0F, kBarW = 220.0F, kRowPx = 13.0F;
    const auto meters = Meters(v);
    float valuesW = 0.0F;
    for (const auto& m : meters) valuesW = std::max(valuesW, StageTextWidth(kRowPx, m.value, true));
    const float chevronH = kNamePx * kCap, chevronW = chevronH * 0.6F, gaitW = 3.0F * chevronW + 2.0F * kSpacing;
    const float rowW = kMeterIcon + kSpacing + kBarW + kSpacing + valuesW;
    const float innerW = std::max(StageTextWidth(kNamePx, v.name, true) + kSpacing + gaitW, rowW);
    const float innerH = kNamePx * kCap + static_cast<float>(meters.size()) * (kSpacing + kRowH) + (v.hasWeapon ? kSpacing + kWeaponPx * kCap : 0.0F);
    const ImVec2 size{innerW + 2.0F * kPad, innerH + 2.0F * kPad};
    if (!draw) return size;

    Panel(x, y, x + size.x, y + size.y);
    const float left = x + kPad, right = x + size.x - kPad;
    float row = y + kPad;
    RowText(left, row, kNamePx, v.name, style.ink, fo4::Align::Left, true);
    const float share = v.topSpeedKmh > 0.0F ? std::abs(v.speedKmh) / v.topSpeedKmh : 0.0F;
    const int gait = share < 0.03F ? 0 : share < 0.45F ? 1 : share < 0.8F ? 2 : 3;
    for (int i = 0; i < 3; ++i) {
        const float cx = right - gaitW + static_cast<float>(i) * (chevronW + kSpacing);
        const std::array<ImVec2, 3> chevron{fo4::Stage(cx, row), fo4::Stage(cx + chevronW, row + chevronH / 2), fo4::Stage(cx, row + chevronH)};
        fo4::Canvas()->AddPolyline(chevron.data(), 3, i < gait ? style.accent : style.track, ImDrawFlags_None, fo4::Px(3.0F));
    }
    row += kNamePx * kCap;
    const float bx0 = left + kMeterIcon + kSpacing, bx1 = right - valuesW - kSpacing;
    for (const auto& m : meters) {
        row += kSpacing;
        const float iy = row + kRowH / 2;
        if (m.icon == Meter::Icon::kFuel) FuelIcon(v, left + kMeterIcon / 2, iy, kMeterIcon, m.color);
        else StageIcon(m.icon == Meter::Icon::kHealth ? "hud.condition" : m.icon == Meter::Icon::kTemp ? "fuel.coolant" : "damage.energy", left + kMeterIcon / 2, iy, kMeterIcon, m.color);
        if (style.segmentedBars) Segments(bx0, bx1, row + 2.0F, kRowH - 4.0F, std::clamp(m.fill, 0.0F, 1.0F), m.color, 20);
        else {
            const float rounding = style.roundBars ? fo4::Px((kRowH - 4.0F) / 2) : 0.0F;
            fo4::Canvas()->AddRectFilled(fo4::Stage(bx0, row + 2.0F), fo4::Stage(bx1, row + kRowH - 2.0F), style.track, rounding);
            fo4::Canvas()->AddRectFilled(fo4::Stage(bx0, row + 2.0F), fo4::Stage(bx0 + (bx1 - bx0) * std::clamp(m.fill, 0.0F, 1.0F), row + kRowH - 2.0F), m.color, rounding);
        }
        RowText(right, row + (kRowH - kRowPx * kCap) / 2, kRowPx, m.value, style.accent, fo4::Align::Right, true);
        row += kRowH;
    }
    if (v.hasWeapon) WeaponLine(v, right, row + kSpacing, true);
    return {};
}

// A boat's heading on a tape across the top of its dial's face, the heading in digits over it.
void HeadingTape(const View& v)
{
    constexpr float kHalf = 50.0F, kTop = -44.0F, kBottom = -24.0F, kPerDeg = 0.9F;
    auto* canvas = fo4::Canvas();
    canvas->AddRectFilled(Screen({-kHalf, kTop}), Screen({kHalf, kBottom}), IM_COL32(0, 0, 0, 170), Len(2.0F));
    canvas->AddRect(Screen({-kHalf, kTop}), Screen({kHalf, kBottom}), style.rim, Len(2.0F), 0, Len(1.0F));
    const int from = static_cast<int>(std::floor((v.headingDeg - kHalf / kPerDeg) / 5.0F)) * 5;
    for (int d = from; d <= static_cast<int>(v.headingDeg + kHalf / kPerDeg) + 5; d += 5) {
        const float x = (static_cast<float>(d) - v.headingDeg) * kPerDeg;
        if (std::abs(x) > kHalf - 2.0F) continue;
        const int heading = ((d % 360) + 360) % 360;
        canvas->AddLine(Screen({x, kBottom}), Screen({x, kBottom - (heading % 15 == 0 ? 6.0F : 3.0F)}), style.muted, Len(1.0F));
        if (heading % 30 == 0) {
            const std::string label = heading == 0 ? i18n::Text("N") : heading == 90 ? i18n::Text("E") : heading == 180 ? i18n::Text("S") : heading == 270 ? i18n::Text("W")
                                                                                                                                       : std::format("{:03}", heading);
            if (std::abs(x) + LabelWidth(7.0F, label, true) / 2 < kHalf - 2.0F) RowLabel({x, kTop + 3.0F}, 7.0F, label, style.ink, fo4::Align::Center, heading % 90 == 0);
        }
    }
    canvas->AddTriangleFilled(Screen({0.0F, kBottom - 5.0F}), Screen({-4.0F, kBottom}), Screen({4.0F, kBottom}), style.accent);
    RowLabel({0.0F, kTop - kGapU - 10.0F * kCap}, 10.0F, std::format("{:03.0f}", std::fmod(std::round(v.headingDeg), 360.0F)), style.accent, fo4::Align::Center, true);
}

// The deepest a submarine has been this drive (Overlay::Draw), which the depth meter's scale reaches past with no rated depth.
float deepestSeen = 0.0F;

// Left of the dial (a gap past its health arc): the depth tape filling down to the depth, red past the rated depth, its scale left of
// it, the depth in a window over it and its unit under it.
void DepthTape(const View& v)
{
    constexpr float kWindowH = 16.0F, kUnitSize = 8.0F;
    const float x1 = -kLeftOfPivot - kGapU, x0 = x1 - kTapeW;
    const float top = -kFace + kWindowH + kGapU, bottom = kFace - kGapU - kUnitSize * kCap;
    const float depth = v.depth.value_or(0.0F);
    const float reach = std::max({v.ratedDepth.value_or(0.0F) * 1.2F, deepestSeen * 1.1F, 50.0F});
    const float deepest = std::ceil(reach / 50.0F) * 50.0F;
    const auto yOf = [&](float metres) { return top + (bottom - top) * std::clamp(metres / deepest, 0.0F, 1.0F); };
    auto* canvas = fo4::Canvas();
    canvas->AddRectFilled(Screen({x0, top}), Screen({x1, bottom}), style.face, Len(1.5F));
    if (v.ratedDepth) canvas->AddRectFilled(Screen({x0 + 1.5F, yOf(*v.ratedDepth)}), Screen({x1 - 1.5F, bottom - 1.5F}), style.redTrack);
    canvas->AddRectFilled(Screen({x0 + 1.5F, top + 1.5F}), Screen({x1 - 1.5F, yOf(depth)}), v.ratedDepth && depth > *v.ratedDepth ? theme::Warning : style.ink);
    canvas->AddRect(Screen({x0, top}), Screen({x1, bottom}), style.rim, Len(1.5F), 0, Len(1.0F));
    for (float m = 0.0F; m <= deepest + 0.5F; m += 10.0F) {
        const bool major = std::fmod(m, 50.0F) < 0.5F;
        canvas->AddLine(Screen({x0 - (major ? 7.0F : 3.5F), yOf(m)}), Screen({x0, yOf(m)}), style.ink, Len(major ? 1.2F : 0.8F));
        if (major) RowLabel({x0 - 7.0F - 3.0F, yOf(m) - 7.0F * kCap / 2}, 7.0F, std::format("{:.0f}", m), style.muted, fo4::Align::Right);
    }
    canvas->AddTriangleFilled(Screen({x1 + 1.0F, yOf(depth)}), Screen({x1 + 7.0F, yOf(depth) - 4.0F}), Screen({x1 + 7.0F, yOf(depth) + 4.0F}), style.accent);
    const auto shown = std::format("{:.0f}", depth);
    const float half = std::max(kTapeW / 2 + 4.0F, LabelWidth(10.0F, shown, true) / 2 + 3.0F), mid = (x0 + x1) / 2;
    canvas->AddRectFilled(Screen({mid - half, -kFace}), Screen({mid + half, -kFace + kWindowH}), IM_COL32(0, 0, 0, 190), Len(1.5F));
    canvas->AddRect(Screen({mid - half, -kFace}), Screen({mid + half, -kFace + kWindowH}), style.rim, Len(1.5F), 0, Len(1.0F));
    RowLabel({mid, -kFace + (kWindowH - 10.0F * kCap) / 2}, 10.0F, shown, style.accent, fo4::Align::Center, true);
    RowLabel({mid, bottom + kGapU}, kUnitSize, "m", style.ink);
}

const FUSIONUI_HudElementsApi* elements{};
FUSIONUI_HudElementId gaugesElement{}, controlsElement{};

// The top-left (stage units) to draw a `size` box at, or none when the player hid it. With the element, in a region
// of the place the player gave it (EndRegion after); without (Register had no elements: the preview), `fromCorner` in
// from the screen's bottom-right corner on the current stage, where it was drawn before the HUD layout editor.
std::optional<ImVec2> Place(FUSIONUI_HudElementId element, ImVec2 size, ImVec2 fromCorner)
{
    if (!element) {
        const ImVec2 corner = ScreenCorner();
        return ImVec2{corner.x - fromCorner.x - size.x, corner.y - fromCorner.y - size.y};
    }
    FUSIONUI_HudPlacement at{.size = sizeof(at)};
    if (!elements->place(element, size.x, size.y, &at)) return std::nullopt;
    fo4::BeginRegion({at.x, at.y}, at.scale, fo4::kFo76Stage);
    return ImVec2{};
}

bool FuelEmptyShown(const View& view) { return view.fuel && *view.fuel <= 0.0F && !view.pedalling && !view.godMode; }

ImVec2 GaugesSize(const View& v)
{
    switch (v.kind) {
    case HudKind::kBars: return Bars(v, 0, 0, false);
    case HudKind::kWalker: return Walker(v, 0, 0, false);
    case HudKind::kFlight: return FlightPanel(v, 0, 0, false);
    case HudKind::kCreature: return Creature(v, 0, 0, false);
    case HudKind::kDial:
    case HudKind::kMarine: break;
    }
    return ClusterSize(v);
}

// Fades what was drawn on `list` from vertex `from` on to `alpha` of its own.
void FadeFrom(ImDrawList* list, int from, float alpha)
{
    if (alpha >= 1.0F) return;
    for (int i = from; i < list->VtxBuffer.Size; ++i) {
        auto& color = list->VtxBuffer[i].col;
        color = Alpha(color, static_cast<int>(static_cast<float>(color >> IM_COL32_A_SHIFT & 0xFF) * std::max(alpha, 0.0F)));
    }
}

// Returns the gauges' height (stage units; 0 when hidden).
float Gauges(const View& view, float alpha = 1.0F)
{
    const ImVec2 size = GaugesSize(view);
    const auto at = Place(gaugesElement, size, {kMargin, kMargin});
    if (!at) return 0.0F;
    auto* canvas = fo4::Canvas();
    const int from = canvas->VtxBuffer.Size;
    float centre = at->x + size.x / 2;
    switch (view.kind) {
    case HudKind::kBars: Bars(view, at->x, at->y, true); break;
    case HudKind::kWalker: Walker(view, at->x, at->y, true); break;
    case HudKind::kFlight: FlightPanel(view, at->x, at->y, true); break;
    case HudKind::kCreature: Creature(view, at->x, at->y, true); break;
    case HudKind::kDial:
    case HudKind::kMarine:
        Cluster(view, at->x, at->y);
        centre = pivotX;
        break;
    }
    if (FuelEmptyShown(view)) FuelEmpty(view.fuelName, view.fuelIcon, centre, at->y);
    FadeFrom(canvas, from, alpha);
    if (gaugesElement) fo4::EndRegion();
    return size.y;
}

// The panel's default bottom: 12 above the dial's top (the layout editor's box).
constexpr float kControlsFromBottom = kMargin + (kTop + kBottom) * kScale + 12.0F;

// `gauges`: their height, which the panel sits 12 over when there is no layout editor to place it.
void ControlsPanel(const View& view, float alpha = 1.0F, float gauges = (kTop + kBottom) * kScale)
{
    ImVec2 size = ControlsSize(view.controls, view.gamepad);
    // Room under it for the empty-fuel warning, which sits above the cluster: the bottom stays anchored, the panel rises.
    if (FuelEmptyShown(view)) size.y += kFuelEmptyRoom;
    const auto at = Place(controlsElement, size, {kMargin, kMargin + gauges + 12.0F});
    if (!at) return;
    auto* canvas = fo4::Canvas();
    const int from = canvas->VtxBuffer.Size;
    DrawControls(view.controls, at->x, at->y, view.gamepad);
    FadeFrom(canvas, from, alpha);
    if (controlsElement) fo4::EndRegion();
}

// The look and layout the HUD was last shown in, for the layout editor's samples.
Look ShownLook();
HudKind ShownKind();

void GaugesPreview(void*, FUSIONUI_HudElementId)
{
    View sample;
    sample.look = ShownLook();
    sample.speedKmh = 48.0F, sample.rpm = 3800.0F, sample.maxRpm = 7500.0F, sample.redlineRpm = 6500.0F, sample.selector = 'D', sample.gear = 3;
    sample.health = 0.8F, sample.healthMax = 200, sample.fuel = 0.6F, sample.fuelSeconds = 754.0F;
    sample.kind = ShownKind();
    sample.pitchDeg = 5.0F, sample.bankDeg = 15.0F, sample.altitude = 120.0F, sample.headingDeg = 45.0F;
    style = StyleFor(sample.look);
    Gauges(sample);
}

void ControlsPreview(void*, FUSIONUI_HudElementId)
{
    View sample;
    sample.look = ShownLook();
    sample.controls = {{"W", i18n::Text("Accelerate")}, {"S", i18n::Text("Brake, then reverse")}, {"A / D", i18n::Text("Steer")}, {"Hold E", i18n::Text("Get out")}};
    style = StyleFor(sample.look);
    ControlsPanel(sample);
}

class Overlay : public fusionui::Client {
public:
    void OnContextCreated(const fusionui::FrameContext&) override { fo4::InitContext(); }

    // The framework's scheme and highlight are process-wide: set them, or draw in whatever the last client set.
    bool PrepareAppearance() override
    {
        const Look look = LookNow();
        theme::SetScheme(static_cast<theme::ColorScheme>(look.scheme));
        theme::SetHighlight(look.highlight);
        if (look.white) fusionui::common::SetHudColor(IM_COL32_WHITE);
        // The family picks the kit's fonts and frames: not saved, this context only.
        namespace modern = fusionui::modern::theme;
        constexpr std::array kFamilies{modern::Family::Fallout4, modern::Family::Fallout76, modern::Family::NewVegas, modern::Family::Skyrim,
                                       modern::Family::Starfield};
        if (auto appearance = modern::CurrentAppearance(); appearance.family != kFamilies[static_cast<std::size_t>(look.game)]) {
            appearance.family = kFamilies[static_cast<std::size_t>(look.game)];
            modern::SetAppearance(appearance, false);
        }
        return false;
    }

    void Draw(const fusionui::FrameContext& frame) override
    {
        if (!fo4::hud::Visible(kHudAlsoHiddenBy)) return;
        View view;
        unsigned opened = 0;
        {
            const std::scoped_lock guard(lock);
            view = shared;
            opened = openings;
        }
        const double now = ImGui::GetTime();
        if (opened != seenOpenings) {
            seenOpenings = opened, openedAt = now, fadeAt = -kKindFadeSeconds, drawnKind = view.kind;
            deepestSeen = 0.0F;
        }
        // A flying car changing between its driving and flight HUDs fades from one to the other.
        if (view.kind != drawnKind) fromKind = drawnKind, drawnKind = view.kind, fadeAt = now;
        if (view.depth) deepestSeen = std::max(deepestSeen, *view.depth);
        fo4::BeginMenu("##b21-vehicle-hud", 0.0F, fo4::kFo76Stage);
        style = StyleFor(view.look);
        if (view.controlsOnly) {
            ControlsPanel(view, 1.0F, 0.0F);
            fo4::EndMenu();
            return;
        }
        if (view.sight) Sight(*view.sight, view.aimPoint, frame.d3d);
        else if (view.aimPoint) Reticle(view, frame.d3d);
        if (view.survey > 0.0F) StageText(960.0F, 620.0F, 22.0F, i18n::Text("SURVEYING"), style.accent, fo4::Align::Center, true);
        // Last: an element's region leaves the menu's stage behind it.
        const float fade = static_cast<float>(std::clamp((now - fadeAt) / kKindFadeSeconds, 0.0, 1.0));
        if (fade < 1.0F) {
            View was = view;
            was.kind = fromKind;
            Gauges(was, 1.0F - fade);
        }
        const float gauges = Gauges(view, fade);
        // On entry: the panel for kControlsSeconds after getting in, then it fades out over kControlsFade.
        const double since = now - openedAt;
        const float panel = view.controlsShown == View::ControlsShown::kHidden ? 0.0F
                          : view.controlsShown == View::ControlsShown::kContextual
                              ? static_cast<float>(std::clamp(1.0 - (since - kControlsSeconds) / kControlsFade, 0.0, 1.0))
                              : 1.0F;
        if (!view.controls.empty() && panel > 0.0F) ControlsPanel(view, panel, gauges);
        fo4::EndMenu();
        if (!view.landHint.empty()) LandHint(view);
    }

protected:
    virtual Look LookNow()
    {
        const std::scoped_lock guard(lock);
        return shared.look;
    }

private:
    static constexpr double kKindFadeSeconds = 0.5, kControlsSeconds = 8.0, kControlsFade = 1.5;
    unsigned seenOpenings = ~0U;
    double openedAt = 0.0, fadeAt = -kKindFadeSeconds;
    HudKind drawnKind = HudKind::kDial, fromKind = HudKind::kDial;
};

Overlay overlay;

std::string announced;

class Announcement final : public Overlay {
public:
    void Draw(const fusionui::FrameContext&) override
    {
        if (!fo4::hud::Visible(kHudAlsoHiddenBy)) return;
        std::string text;
        {
            const std::scoped_lock guard(lock);
            text = announced;
            style = StyleFor(shared.look);
        }
        fo4::BeginMenu("##b21-vehicle-announcement", 0.0F, fo4::kFo76Stage);
        StageText(960.0F, 260.0F, 34.0F, text, style.ink, fo4::Align::Center, true);
        fo4::EndMenu();
    }
};

Announcement announcement;

std::optional<TargetBar> targetBar;

// FO4's enemy bar again (EnemyHealthMeter_mc: 200 x 6 in a bracket 2 thick), a row lower, with a steering wheel before it.
// The health stays the warning red in every style; the other styles draw the bracket and wheel in their rim over a track.
class TargetOverlay final : public Overlay {
public:
    void Draw(const fusionui::FrameContext&) override
    {
        if (!fo4::hud::Visible(kHudAlsoHiddenBy)) return;
        std::optional<TargetBar> bar;
        {
            const std::scoped_lock guard(lock);
            bar = targetBar;
        }
        if (!bar) return;
        fo4::BeginMenu("##b21-vehicle-target", 0.0F, fo4::kFo4Stage);
        constexpr float kRow = 14.0F, kWidth = 200.0F;
        const float alpha = std::clamp(bar->alpha, 0.0F, 1.0F);
        const auto fade = [&](ImU32 color) { return Alpha(color, static_cast<int>(static_cast<float>(color >> IM_COL32_A_SHIFT & 0xFF) * alpha)); };
        const Style look = StyleFor(bar->look);
        const bool fo4Look = bar->look.game == Game::kFallout4;
        const ImU32 ink = fade(bar->ink ? bar->ink : theme::Warning);
        const ImU32 frame = fo4Look ? ink : fade(look.rim);
        auto* canvas = fo4::Canvas();
        const auto at = [&](float x, float y) { return fo4::Stage(bar->x + x * bar->scale, bar->y + (kRow + y) * bar->scale); };
        const auto box = [&](float x0, float y0, float x1, float y1, ImU32 color) { canvas->AddRectFilled(at(x0, y0), at(x1, y1), color); };
        if (!bar->name.empty()) StageText(bar->x + kWidth / 2, bar->y - 9, 18, bar->name, ink, fo4::Align::Center, true);
        if (!fo4Look) box(0, 0, kWidth, 6, fade(look.track));
        box(0, 0, kWidth * std::clamp(bar->health, 0.0F, 1.0F), 6, ink);
        box(-2, 0, 0, 8, frame);
        box(kWidth, 0, kWidth + 2, 8, frame);
        box(0, 6, kWidth, 8, frame);
        const ImVec2 hub = at(-13, 3);
        const float radius = fo4::Px(6.0F * bar->scale), rim = radius * 0.24F;
        canvas->AddCircle(hub, radius - rim / 2, frame, 32, rim);
        for (const ImVec2 spoke : {ImVec2{-1, 0}, ImVec2{1, 0}, ImVec2{0, 1}})
            canvas->AddLine(hub, {hub.x + spoke.x * (radius - rim), hub.y + spoke.y * (radius - rim)}, frame, rim);
        fo4::EndMenu();
    }

protected:
    Look LookNow() override
    {
        const std::scoped_lock guard(lock);
        return targetBar ? targetBar->look : Look{};
    }
};

TargetOverlay targetOverlay;

Look ShownLook()
{
    const std::scoped_lock guard(lock);
    return shared.look;
}

HudKind ShownKind()
{
    const std::scoped_lock guard(lock);
    return shared.kind;
}
}

void Register(const FUSIONUI_HudElementsApi* hudElements)
{
    if (hudElements) {
        elements = hudElements;
        const std::string gauges = i18n::Text("Vehicle speedometer"), controls = i18n::Text("Vehicle controls");
        const FUSIONUI_HudElementDesc gaugesDesc{
            .size = sizeof(gaugesDesc),
            .id = "B21_Vehicles.Speedometer",
            .label = gauges.c_str(),
            .box = {.anchor = FUSIONUI_HUD_ANCHOR_BOTTOM_RIGHT, .x = -kMargin, .y = -kMargin, .width = (kLeftOfPivot + kFace) * kScale, .height = (kTop + kBottom) * kScale},
            .preview = &GaugesPreview,
        };
        const FUSIONUI_HudElementDesc controlsDesc{
            .size = sizeof(controlsDesc),
            .id = "B21_Vehicles.Controls",
            .label = controls.c_str(),
            .box = {.anchor = FUSIONUI_HUD_ANCHOR_BOTTOM_RIGHT, .x = -kMargin, .y = -kControlsFromBottom, .width = 300.0F, .height = 290.0F},
            .preview = &ControlsPreview,
        };
        gaugesElement = elements->add(&gaugesDesc);
        controlsElement = elements->add(&controlsDesc);
        // Both or neither: a fallback drawn after a region would be on the region's stage.
        if (!gaugesElement || !controlsElement) {
            for (const auto element : {gaugesElement, controlsElement})
                if (element) elements->remove(element);
            gaugesElement = controlsElement = 0;
        }
    }
    fusionui::Register(overlay, {.name = "B21_Vehicles HUD", .modal = false});
    fusionui::Register(announcement, {.name = "B21_Vehicles Announcement", .modal = false});
    fusionui::Register(targetOverlay, {.name = "B21_Vehicles Target vehicle", .modal = false});
}

bool CanMove() { return gaugesElement && FUSIONUI_HUD_ELEMENTS_HAS(elements, move); }

void MoveSpeedometer()
{
    if (CanMove()) elements->move(gaugesElement);
}

void MoveControls()
{
    if (CanMove()) elements->move(controlsElement);
}

void Show(View view)
{
    {
        const std::scoped_lock guard(lock);
        shared = std::move(view);
        if (!fusionui::IsOpen(overlay)) ++openings;
    }
    if (!fusionui::IsOpen(overlay)) fusionui::Open(overlay);
}

void Hide()
{
    if (fusionui::IsOpen(overlay)) fusionui::Close(overlay);
}

void ShowTargetBar(const std::optional<TargetBar>& bar)
{
    {
        const std::scoped_lock guard(lock);
        targetBar = bar;
    }
    if (bar.has_value() == fusionui::IsOpen(targetOverlay)) return;
    if (bar) fusionui::Open(targetOverlay);
    else fusionui::Close(targetOverlay);
}

void Announce(std::string text, const Look& look)
{
    const bool show = !text.empty();
    {
        const std::scoped_lock guard(lock);
        announced = std::move(text);
        shared.look = look;
    }
    if (show == fusionui::IsOpen(announcement)) return;
    if (show) fusionui::Open(announcement);
    else fusionui::Close(announcement);
}

}
