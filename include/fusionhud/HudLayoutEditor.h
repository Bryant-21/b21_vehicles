#pragma once
// In-game HUD layout editor; saves to fusionui::fo4::hud::layout::File(). Draw it every frame from a modal client. V's
// hide is saved; H (or a row's eye) hides a piece only while editing, to reach what it covers.
#include "fusionhud/Hud.h"
#include "core/HudLayout.h"
#include "core/HudLayoutEditorRules.h"

#include <array>
#include <string>
#include <vector>

namespace fusionui::screens::hudlayout {
    namespace hl = core::hudlayout;

    class Editor {
    public:
        enum class Result { Editing, Saved, Cancelled };

        // Starts from the saved layout of the current style family.
        void Open();
        Result Draw(const hud::Palette& palette = {});

        // For previews and tests: select a component as a click would.
        void Select(hl::Id id) {
            selected_ = {id};
            reveal_ = id;
        }
        void HideWhileEditing(hl::Id id) { editorHidden_[static_cast<std::size_t>(id)] = true; }

    private:
        void Commit();
        bool Save();
        void LoadPresets();
        void DrawSamples(const hud::Palette& palette) const;
        void HandleCanvas(const std::array<hl::Rect, hl::kCount>& boxes, float base);
        void HandleKeys(Result& result);
        void DrawOverlay(const std::array<hl::Rect, hl::kCount>& boxes, float base) const;
        void DrawPanel(Result& result, float base, const std::array<hl::Rect, hl::kCount>& defaults);
        void DrawList(const std::vector<fusionhud::layouteditor::Row>& rows);
        void DrawSelection();
        void Pick(hl::Id id, bool add);
        bool Selected(hl::Id id) const;

        hl::Family family_{};
        hl::Layout working_, dragOrigin_;
        hl::History history_;
        std::vector<hl::Id> selected_;
        std::array<bool, hl::kCount> editorHidden_{};
        bool grid_ = true, snap_ = true, dragging_ = false, opened_ = false, panelMinimized_ = false, presetsOpen_ = false;
        std::array<bool, fusionhud::layouteditor::kAreaCount> areaOpen_{};
        hl::Id reveal_ = hl::Id::None, listHovered_ = hl::Id::None;
        ImVec2 dragStart_{}, panelSize_{};  // panelSize_: the full panel's size, put back on restore
        hl::Rect dragBox_{}, panel_{};
        float guideX_ = -1, guideY_ = -1;
        hl::Id hovered_ = hl::Id::None;
        std::vector<std::string> presets_;
        char presetName_[48]{};
        std::string status_;
    };
}
