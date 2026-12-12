#pragma once
// The power armor helmet's compass: a drum ("Compass" in PADashDials01.nif) whose front, seen from inside the helmet, is
// the way the camera faces. The same in the dash's 16:9 and ultrawide meshes.
#include <imgui.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <optional>

namespace fusionhud::helmetdial {
    // In the drum's own space: its radius, and the height just over its printed scale that markers stand on.
    inline constexpr float kRadius = 33.1F, kMarkerFoot = 4.6F;

    struct Dial {
        // Screen fractions of the markers' feet, evenly by angle from one end of the compass's view to the other.
        std::array<ImVec2, 21> feet{};

        // `position` as a compass marker's: -1 (left end) .. 1 (right end).
        ImVec2 At(float position) const {
            const float at = (std::clamp(position, -1.0F, 1.0F) + 1) / 2 * static_cast<float>(feet.size() - 1);
            const auto i = std::min(static_cast<std::size_t>(at), feet.size() - 2);
            const float t = at - static_cast<float>(i);
            return {std::lerp(feet[i].x, feet[i + 1].x, t), std::lerp(feet[i].y, feet[i + 1].y, t)};
        }
    };

    // project(x, y, z): a point round the drum's centre to a screen fraction, or nullopt when it is not in view.
    template <class Project>
    std::optional<Dial> Make(float halfViewDegrees, Project&& project) {
        Dial dial;
        for (std::size_t i = 0; i < dial.feet.size(); ++i) {
            const float position = static_cast<float>(i) * 2 / static_cast<float>(dial.feet.size() - 1) - 1;
            const float angle = position * halfViewDegrees * std::numbers::pi_v<float> / 180;
            const std::optional<ImVec2> at = project(kRadius * std::sin(angle), -kRadius * std::cos(angle), kMarkerFoot);
            if (!at) return std::nullopt;
            dial.feet[i] = *at;
        }
        return dial;
    }

    // A marker's foot in the units `stage` maps to pixels, whatever layout offset and scale it applies: the game's dial
    // does not move with the player's HUD layout.
    template <class Stage>
    ImVec2 Foot(const Dial& dial, float position, Stage&& stage, ImVec2 stageCentre) {
        const auto at = dial.At(position);
        const auto& display = ImGui::GetIO().DisplaySize;
        const ImVec2 origin = stage(stageCentre.x, stageCentre.y);
        const float unit = (stage(stageCentre.x + 100, stageCentre.y).x - origin.x) / 100;
        return {stageCentre.x + (at.x * display.x - origin.x) / unit, stageCentre.y + (at.y * display.y - origin.y) / unit};
    }
}
