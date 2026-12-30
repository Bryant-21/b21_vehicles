#pragma once
#include "fusionhud/HelmetDial.h"
#include "fusionui/screens/HudPalette.h"
#include "fusionui/screens/IconRun.h"

#include <imgui.h>

#include <algorithm>
#include <array>
#include <climits>
#include <cmath>
#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

namespace fusionui::screens::hud {
    // A hint's FUSIONUI_PAD_* button, whose shared glyph replaces its key while a pad is active; none: fusionui::common::kNoPad.
    inline constexpr std::uint32_t kNoPad = 0xFFFFFFFFu;

    struct Health {
        float hp = 1.0F;    // 0..1 of max
        float rads = 0.0F;  // 0..1 of maximum health made unavailable by radiation
        std::string value;  // "81"
        int radsGained = 0; // "+12 RADS" flash; 0 hides it
        bool radiation = false;  // the glowing trefoil beside the value
        float glow = 0.0F;       // fraction of maximum health charged with ghoul glow
        std::optional<float> flashOpacity;
        std::optional<float> radsFlashOpacity;  // the rads end's own flash (HPMeter_mc.RadsBar_mc)
        std::vector<std::string> dots;  // damage-over-time running on the player (damage.* keys), beside the bar
        float healing = 0.0F;  // fraction of maximum health still to come from heals in progress
        bool segments = true;  // Fallout 76 style: the dark dividers across the bar
        float vehicle = -1.0F;  // the vehicle the player drives or rides: its health 0..1, a bar under this one; < 0 none

        // Where those heals leave the bar: at most the health radiation leaves.
        float Healed() const { return std::clamp(hp + healing, 0.0F, 1.0F - std::clamp(rads, 0.0F, 1.0F)); }
    };

    // The Custom scheme's Warning color takes the health group over at low health.
    inline bool LowHealth(const Health& health) { return health.hp <= 0.25F && uicolors::Picked(uicolors::Role::Warning); }
    // `palette` for the health group, its HUD colour in the bar's.
    inline Palette HealthPalette(Palette palette, const Health& health) {
        palette.hud = LowHealth(health) ? WarningInk(palette) : HealthInk(palette);
        return palette;
    }
    // The bar's fill beside rads keeps the health color: Warning and rads are both red, so the two read as one full bar.
    inline ImU32 HealthFillInk(const Palette& palette, const Health& health) {
        return LowHealth(health) && health.rads <= 0 ? WarningInk(palette) : HealthInk(palette);
    }

    struct Effect {
        std::string icon;  // fusionui icon key (effect.*)
        bool negative = false;
        int count = 0;     // stack badge when > 1
        float remaining = -1.0F;  // 0..1 of the duration left; the 76 style drains the plate from the top (< 0: untimed)
    };

    // Past 100% the weapon condition meter stays full and shows an over-repair strip that does not grow.
    struct ConditionLook {
        float fill;
        bool overRepaired;
    };
    inline ConditionLook ConditionMeter(float condition) {
        return {std::clamp(condition, 0.0F, 1.0F), condition > 1.0F};
    }

    enum class ConditionLabel { Style, Icon, Text, Both, None };
    // A number beside the needs meters, already in the player's units: body temperature, outside temperature, wind.
    struct Readout {
        std::string_view icon;
        std::string text;
    };
    struct Right {
        float ap = 1.0F;
        // The AP that fatigue took (ActionPointMeter's Optional_mc), drawn at the meter's far end like rads on HP.
        float fatigue = 0.0F;
        // VATS's queued shots, each one's AP cost as a fraction of full AP (HUDMenu ActionPointMeter.AddSegments).
        std::vector<float> apCosts;
        float hunger = -1.0F, thirst = -1.0F;  // 0..1; < 0 hides
        int sleep = -1;  // the game's HC_SleepEffect level (SleepLevel); < 0 hides
        float hygiene = -1.0F;  // 0..1, full when clean; < 0 hides
        std::vector<Readout> readouts;
        std::vector<Effect> effects;
        float condition = -1.0F;  // weapon condition 0..2, over 1 is over-repaired (< 0 hides)
        std::string weaponIcon = "stat.ammo";
        std::vector<IconRun> weaponRuns;  // the equipped weapon's own silhouette; replaces weaponIcon when set
        int weaponRunsGrid = 64;          // the runs' square grid size
        // [WeaponCondition] sStyle = "weapon": the equipped weapon's side render, drawn in place of the condition bar. Empty
        // draws the bar (the bar setting, a render still queued, or an item that has none).
        std::vector<IconRun> conditionArt;
        // [Status] bShowEquippedWeapon: the same side render beside the ammo counter. Empty while conditionArt draws it.
        std::vector<IconRun> equippedArt;
        std::optional<std::pair<int, int>> ammo;  // clip / reserve
        // A weapon in the left hand beside the right hand's (a second gun, an off-hand blade): its condition (< 0 none),
        // its condition art and, for a gun, its clip / reserve. Styles show both hands on the right hand's own rows, the
        // left hand's first.
        float leftCondition = -1.0F;
        float conditionThreshold{}, leftConditionThreshold{};
        // What the condition row shows beside its meter ([WeaponCondition] sLabel, bShowPercent, bSwapSides).
        ConditionLabel conditionLabel = ConditionLabel::Style;
        bool conditionPercent = false, conditionSwap = false, conditionNewVegas = false;
        std::vector<IconRun> leftConditionArt;
        std::optional<std::pair<int, int>> leftAmmo;
        // [Status] bShowAmmoName: the rounds the guns now load (both hands' when they differ), beside the ammo counter.
        std::string ammoName;
        std::string weaponLabel;
        bool chambered = false;
        int explosives = -1;
        std::string explosiveIcon = "hud.explosive.grenade";
        std::vector<IconRun> explosiveRuns;  // the equipped grenade or mine drawn at runtime; replaces explosiveIcon when set
        int explosiveRunsGrid = 64;
        std::string explosiveName;  // [Status] bShowGrenadeName: the equipped grenade or mine, beside its count
        float overheat = -1.0F;
        float feral = -1.0F;  // ghoul feral meter 0..1, drawn on the needs row (< 0 hides)
        std::optional<float> flashOpacity;
    };

    enum class ConditionDisplay { None, Bar, Weapon };
    inline ConditionDisplay ConditionShown(const Right& right) {
        if (right.condition < 0) return ConditionDisplay::None;
        return right.conditionArt.empty() ? ConditionDisplay::Bar : ConditionDisplay::Weapon;
    }
    // Condition art's drawn pixels (grid cells x0..x1, y0..y1) fitted into a box keeping their aspect: as wide as the box
    // allows, from its left end (where the bar starts), centred on its height.
    struct ConditionArtFit {
        int x0 = 0, y0 = 0;
        float unit = 0, left = 0, top = 0, right = 0;
    };
    inline std::optional<ConditionArtFit> FitConditionArt(const std::vector<IconRun>& runs, float x0, float y0, float x1, float y1) {
        int gx0 = INT_MAX, gy0 = INT_MAX, gx1 = INT_MIN, gy1 = INT_MIN;
        for (const auto& r : runs) {
            if (r.length <= 0) continue;
            gx0 = std::min(gx0, r.x);
            gx1 = std::max(gx1, r.x + r.length);
            gy0 = std::min(gy0, r.y);
            gy1 = std::max(gy1, r.y + 1);
        }
        if (gx1 <= gx0 || gy1 <= gy0 || x1 <= x0 || y1 <= y0) return std::nullopt;
        const float unit = std::min((x1 - x0) / static_cast<float>(gx1 - gx0), (y1 - y0) / static_cast<float>(gy1 - gy0));
        const float height = unit * static_cast<float>(gy1 - gy0);
        return ConditionArtFit{gx0, gy0, unit, x0, (y0 + y1 - height) / 2, x0 + unit * static_cast<float>(gx1 - gx0)};
    }
    // A box's left edge moved so the art fitted into it ends at x1 (art beside right-aligned ammo counts).
    inline float ArtEndingAt(const std::vector<IconRun>& runs, float x0, float y0, float x1, float y1) {
        const auto fit = FitConditionArt(runs, x0, y0, x1, y1);
        return fit ? x0 + (x1 - fit->right) : x0;
    }
    // Where the lit part ends: it drains from the right (muzzle) end, so full reaches `right` and empty stays at `left`.
    inline float ConditionSplit(float left, float right, float condition) {
        return left + (right - left) * std::clamp(condition, 0.0F, 1.0F);
    }

    // The condition row's meters between x0 and x1: one over the whole row, or with a left-hand weapon two halves `gap`
    // apart, the left hand's first. `art` is that hand's condition art; null draws the bar.
    struct ConditionSpan {
        float x0 = 0, x1 = 0, condition = 0;
        const std::vector<IconRun>* art = nullptr;
        float threshold{};
    };
    inline std::vector<ConditionSpan> ConditionSpans(const Right& right, float x0, float x1, float gap) {
        if (right.condition < 0) return {};
        const ConditionSpan own{x0, x1, right.condition, ConditionShown(right) == ConditionDisplay::Weapon ? &right.conditionArt : nullptr, right.conditionThreshold};
        if (right.leftCondition < 0) return {own};
        const float mid = (x0 + x1) / 2;
        return {{x0, mid - gap / 2, right.leftCondition, right.leftConditionArt.empty() ? nullptr : &right.leftConditionArt, right.leftConditionThreshold},
                {mid + gap / 2, x1, own.condition, own.art, own.threshold}};
    }

    // The ammo counter as one line, magazines zero-padded to `pad` digits. Two guns show both magazines, the left
    // hand's first, then the reserve: one number when they match (guns on the same rounds share it), else each gun's own.
    inline std::string AmmoLine(const Right& right, int pad, std::string_view slash, std::string_view bar) {
        if (!right.ammo) return {};
        const auto gun = [&](const std::pair<int, int>& counts, bool reserve) {
            auto clip = std::format("{:0{}}", std::max(0, counts.first), pad);
            if (right.chambered && &counts == &*right.ammo) clip += "+1";
            return reserve ? std::format("{}{}{}", clip, slash, counts.second) : clip;
        };
        if (!right.leftAmmo) return gun(*right.ammo, true);
        return std::format("{}{}{}", gun(*right.leftAmmo, right.leftAmmo->second != right.ammo->second), bar, gun(*right.ammo, true));
    }

    // The AP the meter keeps once VATS has spent the queued shots.
    inline float ApAfterQueue(const Right& right) {
        float left = std::clamp(right.ap, 0.0F, 1.0F);
        for (const float cost : right.apCosts) left -= std::max(cost, 0.0F);
        return std::max(left, 0.0F);
    }
    // AddSegments' blocks as fractions of the bar from its full (anchored) end: laid end to end from the fill's
    // draining end back toward the anchor, each trimmed by `border` at both sides (2 of FO4's 200 units).
    struct CostSpan {
        float from, to;
    };
    inline std::vector<CostSpan> ApCostSpans(const Right& right, float border = 0.01F) {
        std::vector<CostSpan> spans;
        float end = std::clamp(right.ap, 0.0F, 1.0F);
        for (const float cost : right.apCosts) {
            const float start = std::max(end - std::max(cost, 0.0F), 0.0F);
            if (end - start > 2 * border) spans.push_back({start + border, end - border});
            end = start;
        }
        return spans;
    }

    struct CompassMarker {
        float position = 0.0F;  // -1 (left end) .. 1 (right end); to 61 / 50 in the New Vegas bar, which goes on to the right
        std::string icon;       // compass.* key
        bool hostile = false;
        bool isLocation = false;    // a location rather than a target
        bool undiscovered = false;  // its .outline art, or else dimmed (UndiscoveredAlpha)
        std::string label;      // distance or context text
        float scale = 1.0F;     // FO4's distance size for locations, 1 at its largest
        float alpha = 1.0F;     // FO4's distance fade for locations
        // Advanced Compass: game units to the target (< 0 unknown), and the targeted or nearest hostile's
        // "Raider · Lvl 7" with its legendary stars.
        double distance = -1;
        std::string title;
        int titleStars = 0;
        int height = 0;  // FO4's AbovePlayer (1) / BelowPlayer (-1) frame
        std::string frame;  // FO4's CompassMarkerWidget frame (Quest, QuestDoor, PlayerSet, Recon, EnemyTargeted, Enemy, Location)
        ImU32 color = 0;    // Advanced Compass team / follower / neutral colour; 0 = hostile or HUD colour
        int arrow = 0;      // Advanced Compass height arrow beside the text: 1 above the player, -1 below
        bool mainQuest = false;  // a quest or quest-door marker for a main quest
        bool pet = false;        // an animal teammate's marker
    };
    // Degrees from the compass's centre to a band end: FO4 maps markers over HUDCompassBase::CompassViewAngle_SC.
    inline constexpr float kCompassHalfView = 50;

    // FO4's AbovePlayer / BelowPlayer frames: a small arrow over or under the marker; `stage` maps the style's units.
    template <class Stage>
    void HeightArrow(ImDrawList* list, Stage&& stage, float x, float top, float bottom, int height, float size, ImU32 color) {
        if (height > 0) list->AddTriangleFilled(stage(x, top - size * 2), stage(x + size, top - size / 2), stage(x - size, top - size / 2), color);
        else if (height < 0)
            list->AddTriangleFilled(stage(x, bottom + size * 2), stage(x - size, bottom + size / 2), stage(x + size, bottom + size / 2), color);
    }

    // The vehicle bar's icon (Health::vehicle, Enemy::vehicle), each style its own: a steering wheel (the Fallout styles), a
    // horse (Skyrim), a space shuttle (Starfield).
    enum class VehicleArt { Wheel, Horse, Shuttle };
    // `size` across, centred on (x, y) in the style's units, which `stage` maps to the screen. Drawn from shapes, so every
    // style has it without art.
    template <class Stage>
    void VehicleIcon(ImDrawList* list, Stage&& stage, float x, float y, float size, ImU32 color, VehicleArt art = VehicleArt::Wheel) {
        const float u = size / 16;  // the shapes' grid: 16 across, y down
        const auto at = [&](float dx, float dy) { return stage(x + dx * u, y + dy * u); };
        const float px = at(1, 0).x - at(0, 0).x;
        switch (art) {
            case VehicleArt::Wheel: {
                const ImVec2 centre = at(0, 0);
                const float radius = px * 8, rim = radius * 0.22F;
                list->AddCircle(centre, radius - rim / 2, color, 32, rim);
                list->AddCircleFilled(centre, radius * 0.3F, color, 16);
                // Spokes to the rim's left, right and bottom.
                for (const ImVec2 spoke : {ImVec2{-1, 0.2F}, ImVec2{1, 0.2F}, ImVec2{0, 1}}) {
                    const float reach = (radius - rim / 2) / std::hypot(spoke.x, spoke.y);
                    list->AddLine(centre, {centre.x + spoke.x * reach, centre.y + spoke.y * reach}, color, rim);
                }
                return;
            }
            case VehicleArt::Horse: {
                // Facing right: back, neck and head, chest and belly, then the legs and tail as strokes.
                const ImVec2 body[]{at(-5, -1.5F), at(2.5F, -2.2F), at(4, -5),     at(5.5F, -6), at(6, -5.2F),   at(8, -3.2F),
                                    at(7.8F, -2.2F), at(6.4F, -2.6F), at(4.8F, -1.2F), at(4.5F, 1.8F), at(-4.6F, 1.8F), at(-5.4F, 0.5F)};
                list->AddConcavePolyFilled(body, 12, color);
                for (const ImVec4 leg : {ImVec4{3.6F, 1.5F, 4, 6}, ImVec4{2.6F, 1.5F, 2.4F, 6}, ImVec4{-3.6F, 1.5F, -4.2F, 6}, ImVec4{-2.6F, 1.5F, -2.4F, 6}})
                    list->AddLine(at(leg.x, leg.y), at(leg.z, leg.w), color, px * 1.1F);
                list->AddLine(at(-5.2F, -1), at(-6.8F, 3), color, px * 1.2F);
                return;
            }
            case VehicleArt::Shuttle: {
                // Nose right: fuselage, tail fin, the delta wing under it and the engine bell.
                const ImVec2 hull[]{at(-7, -1.5F), at(2.5F, -1.7F), at(5.5F, -1.1F), at(7.8F, 0.5F), at(6, 2), at(-7, 2.1F)};
                list->AddConvexPolyFilled(hull, 6, color);
                list->AddTriangleFilled(at(-7, -1.5F), at(-6.3F, -4.6F), at(-3.6F, -1.6F), color);
                list->AddTriangleFilled(at(-5, 1.9F), at(1.5F, 1.9F), at(-6.2F, 4.2F), color);
                list->AddRectFilled(at(-8.2F, -0.6F), at(-7, 1.6F), color);
                return;
            }
        }
    }

    // A team row's status (FUSIONHUD_TeamRow::status, TeamMember::Status), drawn like VehicleIcon: a cross (downed), a
    // crosshair (attacking), the wheel (driving; faded: will drive), a seat (riding), pause bars (holding position),
    // three dots (busy). 0 and unknown values draw nothing.
    template <class Stage>
    void TeamStatusIcon(ImDrawList* list, Stage&& stage, float x, float y, float size, ImU32 color, int status) {
        const float u = size / 16;
        const auto at = [&](float dx, float dy) { return stage(x + dx * u, y + dy * u); };
        const float px = at(1, 0).x - at(0, 0).x;
        const auto faded = [](ImU32 c, float f) {
            const auto a = static_cast<float>((c >> IM_COL32_A_SHIFT) & 0xFF) * f;
            return (c & ~IM_COL32_A_MASK) | (static_cast<ImU32>(a + 0.5F) << IM_COL32_A_SHIFT);
        };
        switch (status) {
            case 1:
                list->AddRectFilled(at(-2.5F, -7), at(2.5F, 7), color);
                list->AddRectFilled(at(-7, -2.5F), at(7, 2.5F), color);
                return;
            case 2: {
                list->AddCircle(at(0, 0), px * 5, color, 24, px * 1.6F);
                for (const ImVec4 tick : {ImVec4{0, -8, 0, -3}, ImVec4{0, 3, 0, 8}, ImVec4{-8, 0, -3, 0}, ImVec4{3, 0, 8, 0}})
                    list->AddLine(at(tick.x, tick.y), at(tick.z, tick.w), color, px * 1.6F);
                list->AddCircleFilled(at(0, 0), px * 1.2F, color, 8);
                return;
            }
            case 3:
            case 4: return VehicleIcon(list, stage, x, y, size, status == 3 ? color : faded(color, 0.4F));
            case 5:
                // A seat facing right: backrest, cushion, then the post and foot.
                list->AddRectFilled(at(-6, -7), at(-3, 3), color, px);
                list->AddRectFilled(at(-6, 0), at(6, 3), color, px);
                list->AddRectFilled(at(-1, 3), at(1, 6), color);
                list->AddRectFilled(at(-5, 6), at(5, 7.5F), color);
                return;
            case 6:
                list->AddRectFilled(at(-5.5F, -6), at(-1.5F, 6), color);
                list->AddRectFilled(at(1.5F, -6), at(5.5F, 6), color);
                return;
            case 7:
                for (const float dx : {-5.0F, 0.0F, 5.0F}) list->AddCircleFilled(at(dx, 0), px * 1.9F, color, 12);
                return;
            default: return;
        }
    }

    inline ImU32 CompassInk(const CompassMarker& marker, const Palette& palette) {
        return marker.color ? marker.color : marker.hostile ? EnemyInk(palette) : palette.hud;
    }

    // The Advanced Compass height arrow after a marker's text: its width at text `size`, then the arrow itself from
    // `left`, centred on `middle`, as a solid triangle or (`chevron`) FO4's open chevron.
    inline float CompassArrowWidth(const CompassMarker& marker, float size) { return marker.arrow ? size * 0.75F : 0.0F; }
    template <class Stage>
    void CompassArrow(ImDrawList* list, Stage&& stage, float left, float middle, float size, int arrow, bool chevron, ImU32 color) {
        if (!arrow) return;
        const float x = left + size * 0.45F, half = size * 0.26F, rise = size * 0.2F * static_cast<float>(arrow);
        const ImVec2 tip = stage(x, middle - rise), a = stage(x - half, middle + rise), b = stage(x + half, middle + rise);
        if (!chevron) return list->AddTriangleFilled(tip, a, b, color);
        const ImVec2 points[]{a, tip, b};
        list->AddPolyline(points, 3, color, 0, std::max(1.0F, (stage(x, middle + size).y - stage(x, middle).y) * 0.13F));
    }

    inline float UndiscoveredAlpha(const CompassMarker& marker) {
        return marker.undiscovered && !marker.icon.ends_with(".outline") ? 0.45F : 1.0F;
    }

    inline std::string CompassText(const CompassMarker& marker) {
        if (marker.title.empty()) return marker.label;
        return marker.label.empty() ? marker.title : marker.title + "  " + marker.label;
    }

    struct TextSpan {
        float left = 0, right = 0;
    };

    // The row each marker's text goes on: 0 on the band, n that many rows above, -1 dropped. The titled marker
    // claims a spot first, then targets and quests by distance, then locations; a text overlapping one already
    // placed moves up a row and is dropped past `rows`. Empty spans (no text) get -1. A location's name title ranks
    // with locations, nearest first.
    inline std::vector<int> CompassTextRows(const std::vector<CompassMarker>& markers, const std::vector<TextSpan>& spans,
                                            int rows = 2, float gap = 4) {
        std::vector<std::size_t> order;
        for (std::size_t i = 0; i < markers.size() && i < spans.size(); ++i)
            if (spans[i].right > spans[i].left) order.push_back(i);
        const auto rank = [&](std::size_t i) {
            const auto& marker = markers[i];
            // Enemies (the targeted one first), then quests, then the rest; names give way.
            return std::tuple{marker.frame != "EnemyTargeted", !marker.hostile, !marker.icon.starts_with("compass.quest"),
                              marker.title.empty() || marker.isLocation, marker.isLocation, marker.distance < 0, marker.distance};
        };
        std::ranges::stable_sort(order, [&](std::size_t a, std::size_t b) { return rank(a) < rank(b); });
        std::vector<int> placed(markers.size(), -1);
        std::vector<std::vector<TextSpan>> taken(static_cast<std::size_t>(std::max(rows, 0)));
        for (const auto i : order)
            for (std::size_t row = 0; row < taken.size(); ++row) {
                const auto overlaps = [&](const TextSpan& other) {
                    return spans[i].left < other.right + gap && other.left < spans[i].right + gap;
                };
                if (std::ranges::any_of(taken[row], overlaps)) continue;
                taken[row].push_back(spans[i]);
                placed[i] = static_cast<int>(row);
                break;
            }
        return placed;
    }

    // Lays out every marker's CompassText (CompassTextRows) and calls draw(marker, text, row) for those that fit.
    // x(marker) is the text's centre and width(marker, text) its full width with any stars, in one unit.
    template <class X, class Width, class Draw>
    void CompassTexts(const std::vector<CompassMarker>& markers, X&& x, Width&& width, Draw&& draw) {
        std::vector<std::string> texts;
        std::vector<TextSpan> spans;
        for (const auto& marker : markers) {
            texts.push_back(CompassText(marker));
            const float half = texts.back().empty() ? 0 : width(marker, texts.back()) / 2;
            spans.push_back({x(marker) - half, x(marker) + half});
        }
        const auto rows = CompassTextRows(markers, spans);
        for (std::size_t i = 0; i < markers.size(); ++i)
            if (rows[i] >= 0) draw(markers[i], texts[i], rows[i]);
    }

    struct Compass {
        float heading = 0.0F;  // degrees, 0 = north
        std::vector<CompassMarker> markers;
        bool chevrons = false;  // height arrows (CompassMarker::arrow) as FO4's chevrons, else solid triangles
        bool locationIcons = true;  // [Status] bCompassLocationIcons: locations as their map icon where a style draws triangles
        // Where the player is: the current location's name and its map marker's art (the Starfield watch's centre).
        std::string place, placeIcon;
        // In power armor, the helmet's own compass: every style puts its markers on it, in its ink, in place of the style's
        // own compass.
        std::optional<fusionhud::helmetdial::Dial> dial;
    };
    // The helmet dial's printed ink.
    inline constexpr ImU32 kDialInk = IM_COL32(255, 228, 110, 255);
    inline Palette CompassPalette(const Compass& compass, Palette palette) {
        if (compass.dial) palette.hud = kDialInk;
        return palette;
    }

    // A finished row stays a moment, labelled COMPLETED or FAILED.
    enum class ObjectiveState : std::uint8_t { Open, Completed, Failed };
    struct Objective {
        std::string text;
        ObjectiveState state = ObjectiveState::Open;
        bool optional = false, orObjective = false;  // OPTIONAL / OR labels
        float timer = -1.0F;     // seconds left; < 0 none
        float progress = -1.0F;  // meter fill 0..1; < 0 no meter
        bool twoWay = false;     // a tug-of-war meter that fills from its centre; left / right name its ends
        std::string left, right;
        std::string alert;       // flashed beside the row
    };
    struct Quest {
        std::string title;
        bool main = false;  // square icon; others use the diamond
        bool side = false;  // neither main, side nor event is miscellaneous
        bool event = false; // events list first, above the divider
        float timer = -1.0F;  // "TIME REMAINING" under the title, seconds; < 0 none
        std::vector<Objective> objectives;
    };

    struct Resistance {
        std::string icon;  // damage.* key
        int value = 0;
    };

    // FO4's sneak modes; detected and caution are yellow, danger red.
    enum class StealthLevel { Hidden, Detected, Caution, Danger };
    struct Stealth {
        std::string text;
        StealthLevel level = StealthLevel::Hidden;
        float spread = 1.0F;  // FO4's eased bracket gap off the text, 0 (closed in) to 1 (its 70-unit maximum)

        // How exposed the player is within the level, 0..1. The gap widens with safety, but with the detection itself once detected.
        float Exposure() const {
            const float gap = std::clamp(spread, 0.0F, 1.0F);
            return level == StealthLevel::Detected ? gap : 1 - gap;
        }
    };
    // `state`'s colour, or a near white where the HUD colour is so like it that the two would read as one state.
    inline ImU32 DistinctInk(ImU32 hud, ImU32 state) {
        const auto hsv = [](ImU32 color) {
            const auto rgb = ImGui::ColorConvertU32ToFloat4(color);
            ImVec4 out;
            ImGui::ColorConvertRGBtoHSV(rgb.x, rgb.y, rgb.z, out.x, out.y, out.z);
            return out;
        };
        const auto a = hsv(hud), b = hsv(state);
        const float hue = std::abs(a.x - b.x);
        const bool same = std::min(hue, 1 - hue) < 20.0F / 360 && std::min(a.y, b.y) > 0.35F && std::abs(a.y - b.y) < 0.38F;
        return same ? IM_COL32(255, 255, 235, 255) : state;
    }
    // A Warning colour the player picked is used as it is.
    inline ImU32 WarningApart(ImU32 hud, ImU32 warning) {
        const ImU32 picked = uicolors::Picked(uicolors::Role::Warning);
        return picked ? picked | IM_COL32_A_MASK : DistinctInk(hud, warning);
    }
    // A meter's warning level: the HUD colour, then the stealth meter's yellow and red.
    enum class Strain { None, Caution, Danger };
    inline ImU32 StrainInk(Strain strain, const Palette& palette) {
        switch (strain) {
        case Strain::None: return palette.hud;
        case Strain::Caution: return DistinctInk(palette.hud, colorblind::Recolor(colorblind::Role::Quest, IM_COL32(255, 225, 0, 255)));
        default: return WarningApart(palette.hud, palette.hostile);
        }
    }
    // Players read the Enemy, Warning and Friendly colours as Danger, Caution and Detected; Automatic keeps the meter's own.
    inline ImU32 StealthInk(const Stealth& stealth, const Palette& palette) {
        const auto picked = [](uicolors::Role role, ImU32 automatic) {
            const ImU32 color = uicolors::Picked(role);
            return color ? color | IM_COL32_A_MASK : automatic;
        };
        switch (stealth.level) {
        case StealthLevel::Hidden: return StrainInk(Strain::None, palette);
        case StealthLevel::Detected: return picked(uicolors::Role::Friendly, StrainInk(Strain::Caution, palette));
        case StealthLevel::Caution: return picked(uicolors::Role::Warning, StrainInk(Strain::Caution, palette));
        default: return picked(uicolors::Role::Enemy, DistinctInk(palette.hud, palette.hostile));
        }
    }

    // Survival's sleep levels, the values of Fallout4.esm's HC_SE_* globals.
    enum class SleepLevel { WellRested, Rested, Tired, Overtired, Weary, Exhausted, Incapacitated };
    inline Strain SleepStrain(int level) {
        if (level >= static_cast<int>(SleepLevel::Exhausted)) return Strain::Danger;
        return level >= static_cast<int>(SleepLevel::Tired) ? Strain::Caution : Strain::None;
    }
    // Hunger and thirst by what is left: yellow from Survival's Famished and Mildly Dehydrated, red near empty.
    inline Strain NeedStrain(float left) {
        if (left < 0 || left > 0.625F) return Strain::None;
        return left < 0.3F ? Strain::Danger : Strain::Caution;
    }
    // The sleep meter's fill, full while rested and empty when incapacitated; < 0 hides it.
    inline float SleepFill(int level) {
        if (level < 0) return -1.0F;
        constexpr float kRested = static_cast<float>(SleepLevel::Rested), kWorst = static_cast<float>(SleepLevel::Incapacitated);
        return std::clamp((kWorst - static_cast<float>(level)) / (kWorst - kRested), 0.0F, 1.0F);
    }
    // Yellow from `warning` (0..1 of the maximum), red once over-encumbered.
    inline Strain CarryStrain(float carried, float maximum, float warning) {
        if (!(maximum > 0) || !std::isfinite(carried)) return Strain::None;
        if (carried > maximum) return Strain::Danger;
        return carried >= maximum * warning ? Strain::Caution : Strain::None;
    }

    struct Enemy {
        std::string name;
        int level = -1;
        int stars = 0;
        bool legendary = false, skull = false, boss = false;  // boss: the bounty-boss crown after the stars
        std::string skullIcon = "hud.enemy.skull";  // skull tier: hud.enemy.skull, hud.enemy.skull.elite, hud.bounty
        float health = 1.0F;
        float trail = -1.0F;  // recent damage still draining (> health); < 0 = none
        float preview = -1.0F;  // VATS: the health its queued shots are expected to leave (< health); < 0 = none
        bool hostile = true;  // others take the HUD colour
        ImU32 color = 0;      // standing / team colour; 0 = hostile or HUD colour
        // Expanded target card under the bar: health numbers and resistances (empty healthText hides it).
        std::string healthText;
        std::vector<Resistance> resistances;
        std::string weapon;  // the target's equipped weapon, a row under the card's resistances (empty hides it)
        std::optional<ImVec2> screenPosition;  // normalized, Y-down; absent when the current target cannot be projected
        std::vector<std::string> dots;  // damage-over-time running on the target (damage.* keys), beside the bar
        float vehicle = -1.0F;  // the vehicle the target drives or rides: its health 0..1, a bar under this one; < 0 none
    };
    // Blinks on FO4's meter-flash beat, apart from the still AP-cost and damage-trail segments.
    inline float DamagePreviewBlink(double seconds) {
        return 0.6F - 0.35F * static_cast<float>(std::cos(seconds * 4 * 3.141592653589793));
    }

    struct Crit {
        float fill = 0.0F;
        int banks = 0, maxBanks = 3;
        std::optional<float> flashOpacity;  // FO4's full meter flashing (as Health::flashOpacity)
    };

    // A magic mod's mana meter ([Status] sMagickaBar, fusionhud/Abi.h FUSIONHUD_Magicka). Skyrim draws its own blue bar
    // in its usual place, the other styles a bar of their own beside health and AP.
    // [Status] bPowerArmorNormalHud: the inserted fusion core's charge (0..1) and the spare cores carried.
    struct FusionCore {
        float charge = 1;
        int cores = 0;
    };

    struct Magicka {
        float fill = 1.0F;
        std::string value;    // "120"; empty hides the number
        std::string label;    // empty: the style's own ("MP", Starfield's "MAGICKA", none in Skyrim)
        std::optional<ImU32> color;  // else the style's blue
        bool regenDelayed = false;   // the fill dims while regeneration waits
        bool warning = false;        // the bar stays up and its fill pulses
        float pulse = 1.0F;          // the warning's 0..1 brightness this frame
        std::optional<float> flashOpacity;  // "not enough magicka", as Right::flashOpacity
        float alpha = 1.0F;          // fades out while full (Skyrim runs its own meter fade instead)
    };
    // The magicka fill's colour this frame: dimmed while regeneration waits, pulsing in a warning.
    inline ImU32 MagickaInk(const Magicka& magicka, ImU32 base) {
        float a = magicka.regenDelayed ? 0.55F : 1.0F;
        if (magicka.warning) a *= 0.55F + 0.45F * std::clamp(magicka.pulse, 0.0F, 1.0F);
        const ImU32 color = magicka.color.value_or(base);
        const float shown = a * static_cast<float>(color >> IM_COL32_A_SHIFT & 0xFF);
        return (color & ~IM_COL32_A_MASK) | static_cast<ImU32>(shown + 0.5F) << IM_COL32_A_SHIFT;
    }

    struct Encounter {
        std::string name;  // "BOUNTY BOSS"
        float health = 1.0F;
        std::string icon = "hud.bounty";
    };

    struct Experience {
        int level = 1;
        int gained = 0;           // "XP +125"
        float from = 0, to = 0;   // bar fill before / after the gain, in levels from the start level (to = levels gained + the new level's fill)
        bool levelUp = false;     // "LEVEL UP" banner over the Vault Boy perk-card art (icon hud.levelup); the bar runs full, dimmed
        float age = -1.0F;        // active presentation seconds; negative selects a settled preview pose
        bool movie = false;       // the game plays its own animated level-up Vault Boy in the art's place (LevelUpMovieBox)
        std::string hint;         // the game's tutorial line shown with a level-up ("Hold [Tab] to open the Perk Chart")
    };
    // FO4's HUDNotificationsModel::UpdateExperienceMeter: the bar runs linearly at fXPAnimSpeed (0.0025 a 60 fps frame) from
    // the old XP to the new, wrapping into each new level (bWrapLevelPercentBetween), then holds uXPNormalDelay (1 s) or,
    // past a level, uXPLevelUpDelay (5.25 s).
    inline constexpr float kExperienceRollPerSecond = 0.0025F * 60;
    inline constexpr float kExperienceHoldSeconds = 1.0F, kExperienceLevelUpHoldSeconds = 5.25F;
    struct ExperienceRoll {
        float fill;   // the bar now, 0..1 of the level it is in
        bool levelUp; // the roll has reached a new level
        int levels;   // whole levels passed so far
        float share;  // 0..1 of the gain counted so far
    };
    // Negative age is the settled pose. A level reached exactly stays full; past it the bar carries on in the new level.
    inline ExperienceRoll RollExperience(float from, float to, float age) {
        const float at = age < 0 ? to : std::min(to, from + kExperienceRollPerSecond * age);
        const int levels = at > 0 ? static_cast<int>(std::ceil(at)) - 1 : 0;
        return {std::max(at - static_cast<float>(levels), 0.0F), at >= 1, levels, to > from ? (at - from) / (to - from) : 1.0F};
    }
    inline float ExperienceRollSeconds(float from, float to) { return std::max(0.0F, to - from) / kExperienceRollPerSecond; }
    inline constexpr float kStarfieldExperienceSeconds = 118.0F / 30;
    // FO4's DefaultBoy.swf: one 133-frame thumbs-up at 30 fps.
    inline constexpr float kLevelUpMovieSeconds = 133.0F / 30;
    inline constexpr float kStarfieldLevelUpSeconds = 171.0F / 30;
    // Skyrim's level meter (hudmenu.swf, 24 fps): in over 17 frames, a 1 s KillLevelUpMeter check from then on that
    // fades it over 16 frames once the message letters are done; a level-up runs its "LEVEL UP" letters after the fill.
    inline constexpr float kSkyrimExperienceSeconds = 105.0F / 24;
    inline constexpr float kSkyrimLevelUpSeconds = 153.0F / 24;

    // A provider's hint after FO4's own on the rollover (FUSIONHUD_Provider::rolloverHints): progress < 0 a tap, 0..1 a hold.
    struct RolloverHint {
        std::string key, action;
        std::uint32_t pad = kNoPad;
        float progress = -1.0F;
    };

    // Daily Ops / repair hold: target title, key glyph in a ring that fills, action.
    struct Hold {
        std::string title, action, key;
        float progress = 0.0F;
        // The FO4 style also draws FO4's own rollover with this (progress < 0: nothing held): its second hint (PLAY a
        // holotape) and the crime red.
        std::string secondKey, secondAction;
        bool crime = false;
        std::uint32_t pad = kNoPad, secondPad = kNoPad;
        std::vector<RolloverHint> extra;
    };

    // Each HUD element's alpha. Every style draws hp, rads, ap, ammo, explosives, effects and the second row at these; enemy,
    // stealth, crit and rollover only the FO4 style. With the Contextual HUD off the FO4 style takes the first six from FO4's
    // stock clips (HUDComponentBase fades HP and AP out while full, the ammo count with the weapon away, and so on); on, the
    // Contextual HUD (core/ContextualHud.h) sets every element it covers. `native` lets a
    // style run its own meter fades (Skyrim's); the Contextual HUD turns it off, its alphas stand in.
    struct Fades {
        float hp = 1, rads = 1, ap = 1, ammo = 1, explosives = 1, effects = 1, enemy = 1, stealth = 1, crit = 1, rollover = 1;
        float condition = 1, needs = 1, overheat = 1, magicka = 1, compass = 1, quests = 1, xp = 1;
        bool native = true;
    };

    struct Frame {
        float alpha = 1.0F;
        Fades fades;
        bool powerArmor = false;
        Health health;
        Right right;
        Compass compass;
        std::vector<Quest> quests;
        std::optional<Enemy> enemy;
        std::optional<Crit> crit;
        std::vector<Encounter> encounters;
        std::optional<Experience> xp;
        bool insideArea = false;  // compass band lights up, "INSIDE OBJECTIVE AREA"
        float areaAge = -1.0F;    // seconds since insideArea last changed, for its roll on / out (< 0: settled)
        std::optional<Hold> hold;
        std::optional<Stealth> stealth;  // sneaking with no enemy target (a target's own bracket is Enemy::stealth)
        std::optional<Magicka> magicka;
        std::optional<FusionCore> fusionCore;  // in power armor with the helmet HUD hidden
    };

    // In power armor the helmet's gauges stand in for FO4's right group, but HUDMenu keeps its active-effects row: the
    // styles draw their right group with only the effects, every other part hidden or faded out.
    inline std::pair<Right, Fades> PowerArmorEffects(const Right& right, Fades fades) {
        Right effects{.effects = right.effects};
        fades.ap = fades.ammo = fades.explosives = fades.overheat = fades.condition = fades.needs = 0;
        return {std::move(effects), fades};
    }

    // Each piece carries its own FO76 filter (fusionui/fo76/Filters.h): text and icons are shadowed, meters,
    // cards and the compass band are not.

    // The whole HUD; the groups below are public for screens that show only part of it.
    void Draw(const Frame& frame, const Palette& palette = {});
    // `fades` dims each element in the group (Fades); the defaults draw it all.
    void HealthGroup(const Health& health, const Palette& palette, float alpha, const Fades& fades = {});
    void RightGroup(const Right& right, const Palette& palette, float alpha, const Fades& fades = {});
    void FusionCoreGauge(const FusionCore& core, const Palette& palette, float alpha);
    void CompassGroup(const Compass& compass, const Palette& palette, float alpha, bool insideArea = false, bool powerArmor = false,
                      float areaAge = -1.0F);
    void QuestTracker(const std::vector<Quest>& quests, const Palette& palette, float alpha);
    void EnemyGroup(const Enemy& enemy, const Palette& palette, float alpha);
    void StealthBrackets(const Stealth& stealth, const Palette& palette, float alpha);
    // Draw it before HealthGroup / RightGroup: pieces sharing its spot step aside in a frame it drew in.
    void MagickaBar(const Magicka& magicka, const Palette& palette, float alpha);
    void CritMeter(const Crit& crit, const Palette& palette, float alpha);
    void EncounterBar(const Encounter& encounter, const Palette& palette, float alpha);
    void ExperienceMeter(const Experience& xp, const Palette& palette, float alpha);
    // The screen box (pixels: x0 y0 x1 y1) this frame's level-up meter left for the game's Vault Boy movie.
    std::optional<std::array<float, 4>> LevelUpMovieBox();
    void HoldPrompt(const Hold& hold, const Palette& palette, float alpha);
}
