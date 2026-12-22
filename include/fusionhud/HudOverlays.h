#pragma once
#include "fusionhud/Hud.h"
#include "fusionui/screens/DailyOps.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace fusionui::screens::hud {
    // Tiers 0 hostile .. 6 ally; the status graphics are `reputation.<faction>.<tier name>`.
    inline constexpr std::string_view kReputationTiers[] = {"hostile", "cautious", "neutral", "cooperative", "friendly", "neighborly", "ally"};

    struct ReputationUpdate {
        std::string faction = "foundation";  // art code: reputation.<faction>, reputation.levelup.<faction>
        std::string title;                   // "SETTLERS REPUTATION"
        std::string standing;                // "CURRENT STANDING: NEUTRAL"
        int leftTier = 2, rightTier = 3;     // status graphics either side of the meter
        float from = 0.0F, to = 0.0F;        // fill 0..1 before / after the change
        bool loss = false;                   // the fill turns red
        bool levelUp = false;                // `banner` with the faction's Vault Boy instead of the meter
        std::string banner = "REPUTATION INCREASED!";
        float age = 0.0F;
    };

    inline constexpr float kReputationFade = 8.0F / 30, kReputationHold = 2.0F, kReputationLevelUp = 163.0F / 30;
    // The fill tweens linearly for 20 s per whole bar, at most 3 s, from the start of the fade in.
    inline float ReputationTween(const ReputationUpdate& update) { return std::min(3.0F, std::fabs(update.to - update.from) * 20.0F); }
    inline float ReputationLife(const ReputationUpdate& update) {
        return update.levelUp ? kReputationLevelUp : ReputationTween(update) + kReputationHold + kReputationFade;
    }
    inline float ReputationFill(const ReputationUpdate& update) {
        const float tween = ReputationTween(update);
        const float t = tween > 0 ? std::clamp(update.age / tween, 0.0F, 1.0F) : 1.0F;
        return std::clamp(update.from + (update.to - update.from) * t, 0.0F, 1.0F);
    }
    inline std::string ReputationFace(std::string_view faction, int tier) {
        return std::string("reputation.") + std::string(faction) + "." + std::string(kReputationTiers[std::clamp(tier, 0, 6)]);
    }
    // Level-up glow by frame (30 fps): the rays fade in over 16 frames and the arrows over 9; both hold, then ease out over frames 41..50.
    inline float LevelUpGlow(float frame, bool arrows) {
        const float in = std::clamp((frame - 2.0F) / (arrows ? 9.0F : 16.0F), 0.0F, 1.0F);
        const float out = std::clamp((frame - 41.0F) / 9.0F, 0.0F, 1.0F);
        return (arrows ? 1.0F - (1.0F - in) * (1.0F - in) : std::pow(in, 1.6F)) * (1.0F - out * out);
    }
    // One "updoot" arrow: centre and width in stage units round the rays' centre (cx, cy), and its alpha.
    struct LevelUpArrow {
        float x = 0, y = 0, width = 0, alpha = 0;
    };
    // 13 arrows seeded by (frame, position, scale, alpha); each rises 3.04 of its units a frame and fades in over 29.
    inline std::array<LevelUpArrow, 13> LevelUpArrows(float frame, float cx, float cy) {
        struct Seed {
            float frame, x, y, scale, alpha;
        };
        static constexpr Seed kSeeds[] = {{2, 381.5F, 199.9F, 0.099F, 105}, {4, 302.45F, 212.45F, 0.241F, 241}, {6, 40.85F, 250.25F, 0.157F, 151},
                                          {9, -8.15F, 137.25F, 0.083F, 77},  {10, 160.75F, 233.6F, 0.213F, 202}, {12, 63.25F, 49.15F, 0.112F, 105},
                                          {15, 71.15F, 200.75F, 0.178F, 172}, {18, 235.35F, 40.8F, 0.220F, 212}, {23, 230.7F, 259.35F, 0.172F, 156},
                                          {25, 345.8F, 72.2F, 0.172F, 169}, {27, 162.3F, 102.3F, 0.172F, 172}, {29, 162.3F, 102.3F, 0.172F, 177},
                                          {32, 15.75F, 92.6F, 0.220F, 225}};
        const float ox = cx - 424.85F + 233.1F, oy = cy - 224.55F + 105.2F;
        std::array<LevelUpArrow, 13> arrows{};
        for (std::size_t i = 0; i < arrows.size(); ++i) {
            const auto& s = kSeeds[i];
            const float local = frame - s.frame + 1.0F;
            if (local < 1) continue;
            arrows[i] = {ox + s.x + s.scale * (6.75F + 48.45F), oy + s.y + s.scale * (18.8F - 3.04F * (local - 1.0F) + 70.2F), 98.9F * s.scale,
                         s.alpha / 256.0F * std::min(local / 29.0F, 1.0F)};
        }
        return arrows;
    }
    void ReputationMeter(const ReputationUpdate& update, const Palette& palette, float alpha);

    struct RadioFlyout {
        std::string speaker;                    // "DODGE"
        std::string portrait = "vo.dodge";      // full-colour portrait art
        std::string subtitle;                   // the line (empty hides it)
        bool speaking = true;                   // the waveform moves
        float age = 0.0F;                       // since the roll on started
        float offAge = -1.0F;                   // since the roll off started (< 0: on)
    };
    inline constexpr float kRadioRollOn = 25.0F / 30, kRadioRollOff = 23.0F / 30, kRadioLinger = 0.8F;
    // How far the flyout sits right of its rest place (stage units) and its opacity.
    struct RadioPose {
        float dx = 0.0F, alpha = 0.0F;
    };
    inline RadioPose RadioFlyoutPose(const RadioFlyout& radio) {
        constexpr float kSlide = 302.8F;
        if (radio.offAge >= 0) {
            const float t = std::clamp(radio.offAge / kRadioRollOff, 0.0F, 1.0F);
            return {kSlide * t, 1.0F - t};
        }
        const float t = std::clamp(radio.age / kRadioRollOn, 0.0F, 1.0F);
        return {kSlide * (1.0F - t * t), t * t};
    }
    void RadioFlyoutPanel(const RadioFlyout& radio, const Palette& palette, float alpha);

    // The HUD widget: roulette and Lucky Dice. Tales fades it out after 8 s.
    struct CasinoResult {
        enum class Game { Roulette, Dice } game = Game::Roulette;
        enum class Color { None, Red, Black, Green } color = Color::None;
        std::string verdict;    // "WINNER" / "TRY AGAIN"
        std::string colorName;  // "RED" under a roulette number
        int number = 0;
        std::string bet;  // "YOUR BET: RED / EVEN"
        float age = 0.0F;
    };
    inline constexpr float kCasinoFadeOut = 8.0F, kCasinoLife = kCasinoFadeOut + 26.0F / 30;
    // The wheel turns 3 times clockwise over 154 frames, cubic ease in and out; radians.
    inline float RouletteSpin(float age) {
        const float t = std::clamp(age * 30.0F / 153.0F, 0.0F, 1.0F);
        const float eased = t < 0.5F ? 4.0F * t * t * t : 1.0F - 4.0F * (1.0F - t) * (1.0F - t) * (1.0F - t);
        return eased * 3.0F * 2.0F * 3.14159265F;
    }
    inline float CasinoReveal(const CasinoResult& result) { return result.game == CasinoResult::Game::Roulette ? 200.0F / 30 : 160.0F / 30; }
    void CasinoWidget(const CasinoResult& result, const Palette& palette, float alpha);

    // The fanfare: Derby and the slot machines. No text; the art says win or lose. Tales fades it at 10 s.
    struct CasinoFanfare {
        enum class Kind { Slots3, Slots5, SlotsLose, DerbyWin, DerbyLose } kind = Kind::Slots3;
        float age = 0.0F;
    };
    inline constexpr float kFanfareFadeOut = 10.0F, kFanfareLife = kFanfareFadeOut + 1.0F;
    // Art scale (1 = at rest): 0.757 until frame 7, 0.96 through the flash, settled by frame 20.
    inline float FanfareArtScale(float age) {
        const float frame = age * 30.0F;
        if (frame < 7) return 0.757F;
        if (frame < 12) return 0.96F + (0.997F - 0.96F) * (frame - 7) / 5;
        return frame < 20 ? 0.997F + 0.003F * (frame - 12) / 8 : 1.0F;
    }
    // One slot reel `frame` frames after the machine placed it. Cap centres are in the reel's units (window +-49 x +-56).
    struct SlotReel {
        std::array<float, 4> caps{};
        int count = 0;
        float glow = 0.0F;  // 0..1
    };
    inline SlotReel SlotReelAt(float frame) {
        SlotReel reel;
        const auto add = [&](float y) {
            if (reel.count < static_cast<int>(reel.caps.size())) reel.caps[reel.count++] = y;
        };
        if (frame < 15) add(1.05F);
        else if (frame < 18) add(1.05F - 2.383F * (frame - 14));
        else if (frame < 21) add(-6.1F + 35.8F * (frame - 17));
        for (const float entry : {18.0F, 20.0F, 23.0F, 25.0F, 27.0F, 29.0F}) {
            const float y = -80.95F + 42.65F * (frame - entry);
            if (frame >= entry && y <= 89.7F) add(y);
        }
        constexpr float kSettle[] = {-80.95F, -54.7F, -28.55F, -2.35F, 23.75F, 49.95F, 49.4F, 41.0F, 4.6F};
        if (frame >= 31) {
            const float t = std::min(frame - 31, 8.0F);
            const int i = std::min(static_cast<int>(t), 7);
            add(kSettle[i] + (kSettle[i + 1] - kSettle[i]) * (t - static_cast<float>(i)));
        }
        if (frame >= 39) reel.glow = std::max(0.0F, frame <= 48 ? 23.0F * (frame - 39) : 207.0F - 16.0F * (frame - 48)) / 255.0F;
        return reel;
    }
    void CasinoFanfareBurst(const CasinoFanfare& fanfare, const Palette& palette, float alpha);

    struct VatsPart {
        ImVec2 at;            // stage point of the limb
        std::string name;     // shown upper case while selected
        int chance = 0;       // 0..100
        float health = 1.0F;  // the health bar shows below 1 or while selected
        bool visible = true;
    };
    struct VatsOverlay {
        std::vector<VatsPart> parts;
        int selected = -1;
        bool critical = false;  // the CRITICAL hint
        float age = 0.0F;       // drives the selected label's pulse
        bool hintBar = true;    // the real-time VATS hints; FO4's VATSMenu draws its own bindings instead
        float top = 0.0F;       // no label anchor above this stage y: FO4's Awareness bar sits there
    };
    // Two passes push each visible part after the first away from the others' points (radius 120), capped at 75.
    // Returns each part's label anchor, none above top.
    inline std::vector<ImVec2> VatsLayout(std::span<const VatsPart> parts, float top = 0.0F) {
        constexpr float kRadius = 120.0F, kCap = 75.0F;
        std::vector<ImVec2> offsets(parts.size(), ImVec2{0, 0});
        for (int pass = 0; pass < 2; ++pass)
            for (std::size_t i = 1; i < parts.size(); ++i) {
                if (!parts[i].visible) continue;
                for (std::size_t j = 0; j < parts.size(); ++j) {
                    if (j == i || !parts[j].visible) continue;
                    const float qx = parts[i].at.x + offsets[i].x - parts[j].at.x, qy = parts[i].at.y + offsets[i].y - parts[j].at.y;
                    const float d = std::sqrt(qx * qx + qy * qy);
                    if (d >= kRadius || d <= 0.0F) continue;
                    offsets[i].x += qx * (kRadius - d) / d;
                    offsets[i].y += qy * (kRadius - d) / d;
                }
            }
        std::vector<ImVec2> anchors;
        for (std::size_t i = 0; i < parts.size(); ++i) {
            auto o = offsets[i];
            if (const float length = std::sqrt(o.x * o.x + o.y * o.y); length > kCap) o = {o.x * kCap / length, o.y * kCap / length};
            anchors.push_back({parts[i].at.x + o.x, std::max(parts[i].at.y + o.y, top)});
        }
        return anchors;
    }
    // The selected label's 29-frame pulse: 1 -> 0.648 at frame 14 -> 1.
    inline float VatsPulse(float age) {
        constexpr float kPeriod = 29.0F / 30;
        const float t = std::fmod(std::max(age, 0.0F), kPeriod) / kPeriod;
        return 1.0F - 0.352F * (1.0F - std::fabs(2.0F * t - 1.0F));
    }
    void VatsLabels(const VatsOverlay& vats, const Palette& palette, float alpha);
}
