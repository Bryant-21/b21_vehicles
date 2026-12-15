// Engine-free (no pch): only Fusion UI and the view struct.
#include "VehicleUi.h"
#include "UiText.h"

#include "AmmoRules.h"
#include "FuelRules.h"
#include "VehicleRules.h"

#include "fusionui/Icons.h"
#include "fusionui/FusionUI.h"
#include "fusionui/fo4/HudGame.h"
#include "fusionui/fo76/Style.h"
#include "fusionui/fo76/Theme.h"
#include "fusionui/modern/Theme.h"
#include "styles/Frames.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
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
// The speed scale's sweep; the fuel gauge sits in the face past its end.
constexpr float kSweepFrom = -125.0F, kSweepTo = 92.0F;
constexpr float kFace = 118.0F, kRpmRing = 108.0F, kTicks = 98.0F, kOuter = 132.0F;
// Each outer arc's span: health and boost on the left, the magazine on the right.
constexpr float kHealthFrom = -150.0F, kHealthTo = -96.0F, kBoostFrom = -84.0F, kBoostTo = -30.0F, kMagFrom = 30.0F, kMagTo = 84.0F;
// More rounds than this read as one bar instead of a pip each.
constexpr int kMaxPips = 12;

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

// Right of the dial: a pip per round down from the top (the one reloading filling grey), the weapon's name, the rounds
// loaded of the magazine's and the reserve beside the rim, the ammo it takes, RELOADING while it refills.
void Magazine(const View& v)
{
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
    Icon(v.bombs ? "hud.explosive.grenade" : "stat.ammo", Polar({}, kOuter, kMagFrom - 12.0F), 16.0F, lit);
    constexpr float kLeft = 126.0F;
    Label({kLeft, -2.0F}, 10.0F, v.weapon, style.muted, fo4::Align::Left);
    const auto count = std::to_string(loaded);
    Label({kLeft, 11.0F}, 22.0F, count, loaded == 0 ? theme::Warning : style.accent, fo4::Align::Left, true);
    auto rest = std::format("/{}", capacity);
    if (v.reserve) rest += std::format("  \xC2\xB7 {}", *v.reserve);
    Label({kLeft + LabelWidth(22.0F, count, true) + 2.0F, 19.0F}, 12.0F, rest, style.ink, fo4::Align::Left);
    if (!v.ammo.empty()) Label({kLeft, 35.0F}, 10.0F, v.ammo, v.reserve == 0 ? theme::Warning : style.muted, fo4::Align::Left);
    if (v.reloading) Label({kLeft, v.ammo.empty() ? 35.0F : 48.0F}, 9.0F, i18n::Text("RELOADING"), style.light, fo4::Align::Left);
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

// On the speedometer's face, in the quarter past the speed scale's end, right of the speed readout. Its label is the
// vehicle's fuel (fuel::MeterName), whatever the style.
void FuelDial(float charge, const char* name)
{
    constexpr float kR = 28.0F, kE = -60.0F, kF = 60.0F;
    constexpr Pt c{56.0F, 52.0F};
    const bool low = charge <= fuel::kLowCharge;
    Arc(c, kR, kE, kF, style.ink, 1.5F);
    for (int i = 0; i <= 4; ++i) Spoke(c, kR - (i % 2 ? 3.0F : 6.0F), kR, kE + (kF - kE) * static_cast<float>(i) / 4.0F, style.ink, 1.5F);
    Arc(c, kR, kE, kE + 17.0F, theme::Warning, 3.0F);
    const Pt e = Polar(c, kR - 12.0F, kE + 8.0F), f = Polar(c, kR - 12.0F, kF - 8.0F);
    Label({e.x, e.y - 5.0F}, 9.0F, "E", low ? theme::Warning : style.ink);
    Label({f.x, f.y - 5.0F}, 9.0F, "F", style.ink);
    Label({c.x, c.y + 9.0F}, 8.0F, i18n::Text(name), style.muted);
    Spoke(c, -4.0F, kR - 3.0F, kE + (kF - kE) * std::clamp(charge, 0.0F, 1.0F), style.needle, 2.0F);
    Disc(c, 3.0F, style.ink);
}

// The screen's bottom-right corner in stage units: past the stage's own 1920 x 1080 on a wider screen, as BeginMenu
// fits and centres it.
ImVec2 ScreenCorner()
{
    const ImVec2 origin = fo4::Stage(0.0F, 0.0F), display = ImGui::GetIO().DisplaySize;
    return {(display.x - origin.x) / fo4::Px(1.0F), (display.y - origin.y) / fo4::Px(1.0F)};
}

// Bottom right, its right edge (the magazine's readout, else the dial) and bottom kMargin in from the screen's corner.
// Returns the cluster's top (stage y).
float Cluster(const View& v, ImVec2 corner)
{
    style = StyleFor(v.look);
    const float right = v.hasWeapon ? 126.0F + std::max(90.0F, LabelWidth(10.0F, v.weapon, false)) : kFace;
    pivotX = corner.x - kMargin - right * kScale;
    pivotY = corner.y - kMargin - kBottom * kScale;
    const Pt pivot{};
    if (!v.name.empty()) Label({0.0F, -158.0F}, 14.0F, v.name, style.ink, fo4::Align::Center, true);
    if (v.health) Bar(kHealthFrom, kHealthTo, *v.health, *v.health * 100.0F <= kFirePercent ? theme::Warning : style.health, "hud.condition", kHealthFrom - 12.0F);
    if (v.hasBoost)
        Bar(kBoostFrom, kBoostTo, v.boost, v.boosting ? style.light : v.boost < 0.15F ? theme::Warning : style.boost, "damage.energy", kBoostTo + 12.0F);
    if (v.hasWeapon) Magazine(v);
    Housing();

    // No engine or gearbox (maxRpm 0): no RPM ring or gear.
    const bool gearbox = v.maxRpm > 0.0F;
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

    const auto speed = SpeedShown(v.speedKmh, v.imperial);
    const auto scale = SpeedScaleFor(SpeedShown(v.topSpeedKmh, v.imperial).value);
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
    if (v.headlights) Label({0.0F, -22.0F}, 9.0F, style.lowerUnit ? i18n::Text("lights") : i18n::Text("LIGHTS"), style.ink);
    Label({0.0F, 21.0F}, 22.0F, std::format("{:.0f}", std::abs(speed.value)), style.accent, fo4::Align::Center, true);
    Label({0.0F, 43.0F}, 9.0F, style.lowerUnit ? (v.imperial ? "mph" : "km/h") : speed.unit, style.ink);
    if (v.fuel) FuelDial(*v.fuel, v.pedalling ? "PEDAL" : v.fuelName.c_str());

    const float needleWidth = style.fineScale ? 2.0F : 3.0F;
    Spoke(pivot, -14.0F, 92.0F, angleOf(std::abs(speed.value)), style.needle, needleWidth);
    Disc(pivot, style.fineScale ? 4.0F : 6.0F, style.needle);
    Disc(pivot, style.fineScale ? 1.5F : 2.5F, kBlack);
    return pivotY - kTop * kScale;
}

// Red, flashing (0.6 s lit a second) just above the speedometer (`top`, its stage top), while the engine is dead for want
// of fuel.
constexpr float kFuelEmptySize = 16.0F, kFuelEmptyRoom = 24.0F;
// theme::Warning is amber; power armor's empty-core warning is red.
constexpr ImU32 kFuelEmptyRed = IM_COL32(0xE8, 0x2A, 0x2A, 0xFF);
void FuelEmpty(std::string_view fuelName, const char* icon, float top)
{
    if (std::fmod(ImGui::GetTime(), 1.0) >= 0.6) return;
    const auto text = fuelName == "OIL" ? i18n::Text("OUT OF OIL") : fuelName == "COOLANT" ? i18n::Text("OUT OF COOLANT")
                    : fuelName == "FUSION CORE" ? i18n::Text("FUSION CORE EMPTY")
                                                : std::string(fuelName) + " EMPTY";
    if (!icon) return StageText(pivotX, top - kFuelEmptyRoom, kFuelEmptySize, text, kFuelEmptyRed, fo4::Align::Center, true);
    // The fuel's icon left of the words, the pair centred.
    constexpr float kIcon = 20.0F, kGap = 6.0F;
    const float width = StageTextWidth(kFuelEmptySize, text, true), left = pivotX - (width + kIcon + kGap) / 2;
    // DrawGame: the style's own art for the key (fuel.core is power armor's core), which ShadowIcon's plain lookup misses.
    fusionui::icons::DrawGame(fo4::Canvas(), icon, fo4::Stage(left + kIcon / 2, top - kFuelEmptyRoom + kFuelEmptySize / 2 + 1.0F), fo4::Px(kIcon), kFuelEmptyRed);
    StageText(left + kIcon + kGap, top - kFuelEmptyRoom, kFuelEmptySize, text, kFuelEmptyRed, fo4::Align::Left, true);
}

// Projected for the frame being drawn; nothing when the point is behind the camera or off screen.
void Reticle(bool aiming, const std::array<float, 3>& at)
{
    const auto centre = fo4::hud::Project(at[0], at[1], at[2]);
    if (!centre) return;
    auto* canvas = fo4::Canvas();
    const auto ink = theme::Hud(theme::Ink);
    const float radius = fo4::Px(aiming ? 10.0F : 18.0F);
    canvas->AddCircle(*centre, radius, ink, 32, fo4::Px(2.0F));
    canvas->AddCircleFilled(*centre, fo4::Px(2.0F), ink);
}

// A key at (x, y), the row's top, in bold: a gamepad's as its words and button glyphs. Returns its width; `draw` false
// only measures. `key` stays English, which PadKeyOf reads; its words are translated as drawn.
float Key(float x, float y, float size, const std::string& key, ImU32 ink, bool draw)
{
    const auto pad = PadKeyOf(key);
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

// Right above the gauge cluster, its right edge at `right` and bottom at `bottom` (stage units), in the cluster's style:
// the keys in bold in one column, what each does in the next, a rule between them.
void Controls(const std::vector<std::pair<std::string, std::string>>& controls, float right, float bottom)
{
    constexpr float kSize = 17.0F, kLine = 26.0F, kPad = 14.0F, kGap = 22.0F;
    float keys = 0.0F, actions = 0.0F;
    for (const auto& [key, action] : controls) {
        keys = std::max(keys, Key(0.0F, 0.0F, kSize, key, 0, false));
        actions = std::max(actions, StageTextWidth(kSize, action));
    }
    const float rows = static_cast<float>(controls.size());
    const float x0 = right - (kPad * 2.0F + keys + kGap + actions), y0 = bottom - (kPad * 2.0F + kLine * rows - (kLine - kSize));
    Panel(x0, y0, right, bottom);
    const float rule = x0 + kPad + keys + kGap / 2.0F;
    fo4::Canvas()->AddLine(fo4::Stage(rule, y0 + kPad), fo4::Stage(rule, bottom - kPad), style.rim2 ? style.rim2 : style.track, fo4::Px(1.0F));
    float y = y0 + kPad;
    for (const auto& [key, action] : controls) {
        Key(x0 + kPad, y, kSize, key, style.accent, true);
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

    void Draw(const fusionui::FrameContext&) override
    {
        if (!fo4::hud::Visible(kHudAlsoHiddenBy)) return;
        View view;
        {
            const std::scoped_lock guard(lock);
            view = shared;
        }
        fo4::BeginMenu("##b21-vehicle-hud", 0.0F, fo4::kFo76Stage);
        if (view.aimPoint) Reticle(view.aiming, *view.aimPoint);
        const ImVec2 corner = ScreenCorner();
        const float top = Cluster(view, corner);
        const bool fuelEmpty = view.fuel && *view.fuel <= 0.0F && !view.pedalling && !view.godMode;
        if (fuelEmpty) FuelEmpty(view.fuelName, view.fuelIcon, top);
        if (view.survey > 0.0F) StageText(960.0F, 620.0F, 22.0F, i18n::Text("SURVEYING"), style.accent, fo4::Align::Center, true);
        if (!view.controls.empty()) Controls(view.controls, corner.x - kMargin, top - 12.0F - (fuelEmpty ? kFuelEmptyRoom : 0.0F));
        fo4::EndMenu();
        if (!view.landHint.empty()) LandHint(view);
    }

protected:
    virtual Look LookNow()
    {
        const std::scoped_lock guard(lock);
        return shared.look;
    }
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
        const ImU32 ink = Alpha(bar->ink ? bar->ink : fo4::Fg(), static_cast<int>(std::clamp(bar->alpha, 0.0F, 1.0F) * 255.0F));
        auto* canvas = fo4::Canvas();
        const auto at = [&](float x, float y) { return fo4::Stage(bar->x + x * bar->scale, bar->y + (kRow + y) * bar->scale); };
        const auto box = [&](float x0, float y0, float x1, float y1) { canvas->AddRectFilled(at(x0, y0), at(x1, y1), ink); };
        box(0, 0, kWidth * std::clamp(bar->health, 0.0F, 1.0F), 6);
        box(-2, 0, 0, 8);
        box(kWidth, 0, kWidth + 2, 8);
        box(0, 6, kWidth, 8);
        const ImVec2 hub = at(-13, 3);
        const float radius = fo4::Px(6.0F * bar->scale), rim = radius * 0.24F;
        canvas->AddCircle(hub, radius - rim / 2, ink, 32, rim);
        for (const ImVec2 spoke : {ImVec2{-1, 0}, ImVec2{1, 0}, ImVec2{0, 1}})
            canvas->AddLine(hub, {hub.x + spoke.x * (radius - rim), hub.y + spoke.y * (radius - rim)}, ink, rim);
        fo4::EndMenu();
    }

protected:
    Look LookNow() override { return {}; }
};

TargetOverlay targetOverlay;
}

void Register()
{
    fusionui::Register(overlay, {.name = "B21_Vehicles HUD", .modal = false});
    fusionui::Register(announcement, {.name = "B21_Vehicles Announcement", .modal = false});
    fusionui::Register(targetOverlay, {.name = "B21_Vehicles Target vehicle", .modal = false});
}

void Show(View view)
{
    {
        const std::scoped_lock guard(lock);
        shared = std::move(view);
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
