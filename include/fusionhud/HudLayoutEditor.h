#pragma once
// In-game HUD layout editor; saves to fusionui::fo4::hud::layout::File(). Draw it every frame from a modal client. V's
// hide is saved; H (or a row's eye) hides a piece only while editing, to reach what it covers.
#include "fusionhud/Hud.h"
#include "core/HudLayout.h"
#include "core/HudLayoutEditorRules.h"

#include <array>
#include <string>
#include <string_view>
#include <vector>

namespace fusionui::screens::hudlayout {
    namespace hl = core::hudlayout;
    namespace le = fusionhud::layouteditor;

    class Editor {
    public:
        enum class Result { Editing, Saved, Cancelled };

        // Starts from the saved layout of the current style family.
        void Open();
        Result Draw(const hud::Palette& palette = {});

        // For previews and tests: select a piece by its key as a click would.
        void Select(std::string_view key) {
            selected_ = {std::string(key)};
            reveal_ = key;
        }
        void HideWhileEditing(std::string_view key) { editorHidden_.emplace(key); }

    private:
        void Commit();
        bool Save();
        void LoadPresets();
        void DrawSamples(const hud::Palette& palette) const;
        void AddMissing();
        void CollectPieces();
        void HandleCanvas(float base);
        void HandleKeys(Result& result);
        void DrawOverlay(float base) const;
        void DrawPanel(Result& result, float base);
        void DrawList(const std::vector<le::Row>& rows);
        void DrawSelection();
        void Pick(const std::string& key, bool add);
        bool Selected(const std::string& key) const;
        const le::Piece* Find(const std::string& key) const;
        bool Hideable(const std::string& key) const;

        hl::Family family_{};
        le::Layout working_, dragOrigin_;
        le::History history_;
        std::vector<le::Piece> pieces_;  // as this frame drew them
        std::vector<std::string> selected_;
        le::Keys editorHidden_;
        le::Keys undrawn_;  // this frame's: those, and a piece its twin covers
        bool grid_ = true, snap_ = true, dragging_ = false, opened_ = false, panelMinimized_ = false, presetsOpen_ = false;
        std::array<bool, le::kAreaCount> areaOpen_{};
        std::string reveal_, listHovered_, hovered_;
        ImVec2 dragStart_{}, panelSize_{};  // panelSize_: the full panel's size, put back on restore
        hl::Rect dragBox_{}, panel_{};
        float guideX_ = -1, guideY_ = -1;
        std::vector<std::string> presets_;
        char presetName_[48]{};
        std::string status_;
    };
}
