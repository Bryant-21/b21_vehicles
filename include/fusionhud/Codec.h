#pragma once
// The C ABI's overlay structs to and from fusionhud's C++ HUD types. Providers build the C view of an object
// they keep alive until their next call (To*); the host copies the C view into its own types (From*).
#include "fusionhud/Abi.h"
#include "fusionhud/HudExtras.h"
#include "fusionhud/HudOverlays.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace fusionhud::codec {
    namespace hud = fusionui::screens::hud;

    inline std::string Text(const char* text) { return text ? std::string(text) : std::string{}; }

    // What every provider fills: a struct that grew is read up to its first appended field, which its reader checks
    // with FUSIONHUD_HAS. Appending a field to a struct read through Readable adds the struct here.
    template <class T>
    inline constexpr std::size_t kBaseSize = sizeof(T);
    template <>
    inline constexpr std::size_t kBaseSize<FUSIONHUD_Encounter> = offsetof(FUSIONHUD_Encounter, flags);
    template <>
    inline constexpr std::size_t kBaseSize<FUSIONHUD_CompassPoint> = offsetof(FUSIONHUD_CompassPoint, label);
    template <>
    inline constexpr std::size_t kBaseSize<FUSIONHUD_RepairStat> = offsetof(FUSIONHUD_RepairStat, resistanceType);
    template <>
    inline constexpr std::size_t kBaseSize<FUSIONHUD_RepairOffer> = offsetof(FUSIONHUD_RepairOffer, object);
    template <>
    inline constexpr std::size_t kBaseSize<FUSIONHUD_RepairRow> = offsetof(FUSIONHUD_RepairRow, value);
    template <>
    inline constexpr std::size_t kBaseSize<FUSIONHUD_InspectHint> = offsetof(FUSIONHUD_InspectHint, workbench);
    template <>
    inline constexpr std::size_t kBaseSize<FUSIONHUD_ChallengeDone> = offsetof(FUSIONHUD_ChallengeDone, rewardIcon);
    template <>
    inline constexpr std::size_t kBaseSize<FUSIONHUD_TeamLook> = offsetof(FUSIONHUD_TeamLook, weapon);

    template <class T>
    bool Readable(const T* value) { return value && value->size >= kBaseSize<T>; }

    // A provider lays its arrays out with its own build of the struct, so elements are the first one's `size` apart,
    // not the host's sizeof. Only for an array whose first element is Readable.
    template <class T>
    const T& At(const T* array, std::size_t i) {
        return *reinterpret_cast<const T*>(reinterpret_cast<const char*>(array) + i * array->size);
    }

    struct RewardView {
        FUSIONHUD_Reward c{};
        std::vector<const char*> lines;
    };
    inline const FUSIONHUD_Reward* ToC(const hud::Reward& reward, RewardView& view) {
        view.lines.clear();
        for (const auto& line : reward.lines) view.lines.push_back(line.c_str());
        view.c = {sizeof(FUSIONHUD_Reward), static_cast<int32_t>(reward.kind), reward.header.c_str(), reward.title.c_str(),
                  static_cast<uint32_t>(view.lines.size()), view.lines.data(), reward.stars, reward.description.c_str(),
                  reward.prompt.c_str(), reward.age, reward.id, reward.form, reward.extra, reward.count};
        return &view.c;
    }
    inline const FUSIONHUD_Currency* ToC(const hud::CurrencyUpdate& update, FUSIONHUD_Currency& c) {
        c = {sizeof(FUSIONHUD_Currency), update.icon.c_str(), update.before, update.change, update.age};
        return &c;
    }
    inline const FUSIONHUD_ChallengeProgress* ToC(const hud::ChallengeProgress& progress, FUSIONHUD_ChallengeProgress& c) {
        c = {sizeof(FUSIONHUD_ChallengeProgress), progress.text.c_str(), progress.current, progress.total, progress.age};
        return &c;
    }
    inline const FUSIONHUD_ChallengeDone* ToC(const hud::ChallengeDone& done, FUSIONHUD_ChallengeDone& c) {
        c = {sizeof(FUSIONHUD_ChallengeDone), done.header.c_str(), done.text.c_str(), done.rewardLabel.c_str(), done.rewardValue.c_str(),
             done.age, done.rewardIcon.c_str()};
        return &c;
    }
    inline const FUSIONHUD_Revive* ToC(const hud::Revive& revive, FUSIONHUD_Revive& c) {
        c = {sizeof(FUSIONHUD_Revive), revive.title.c_str(), revive.seconds, revive.hint.c_str(), revive.hold};
        return &c;
    }
    inline const FUSIONHUD_Reputation* ToC(const hud::ReputationUpdate& update, FUSIONHUD_Reputation& c) {
        c = {sizeof(FUSIONHUD_Reputation), update.faction.c_str(), update.title.c_str(), update.standing.c_str(), update.leftTier,
             update.rightTier, update.from, update.to, update.loss, update.levelUp, update.banner.c_str(), update.age};
        return &c;
    }
    inline const FUSIONHUD_Radio* ToC(const hud::RadioFlyout& radio, FUSIONHUD_Radio& c) {
        c = {sizeof(FUSIONHUD_Radio), radio.speaker.c_str(), radio.portrait.c_str(), radio.subtitle.c_str(), radio.speaking, radio.age,
             radio.offAge};
        return &c;
    }
    inline const FUSIONHUD_Casino* ToC(const hud::CasinoResult& result, FUSIONHUD_Casino& c) {
        c = {sizeof(FUSIONHUD_Casino), static_cast<int32_t>(result.game), static_cast<int32_t>(result.color), result.verdict.c_str(),
             result.colorName.c_str(), result.number, result.bet.c_str(), result.age};
        return &c;
    }
    inline const FUSIONHUD_Fanfare* ToC(const hud::CasinoFanfare& fanfare, FUSIONHUD_Fanfare& c) {
        c = {sizeof(FUSIONHUD_Fanfare), static_cast<int32_t>(fanfare.kind), fanfare.age};
        return &c;
    }

    // VATS parts carry world points; the host projects them while drawing.
    struct VatsView {
        FUSIONHUD_Vats c{};
        std::vector<FUSIONHUD_VatsPart> parts;
    };
    struct WorldPoint {
        float x{}, y{}, z{};
    };
    inline const FUSIONHUD_Vats* ToC(const hud::VatsOverlay& vats, const std::vector<WorldPoint>& points, VatsView& view) {
        view.parts.clear();
        for (std::size_t i = 0; i < vats.parts.size() && i < points.size(); ++i)
            view.parts.push_back({sizeof(FUSIONHUD_VatsPart), vats.parts[i].name.c_str(), vats.parts[i].chance, vats.parts[i].health,
                                  points[i].x, points[i].y, points[i].z});
        view.c = {sizeof(FUSIONHUD_Vats), static_cast<uint32_t>(view.parts.size()), view.parts.data(), vats.selected, vats.critical,
                  vats.age};
        return &view.c;
    }

    struct TrackerView {
        FUSIONHUD_TrackerRow c{};
        std::vector<const char*> objectives;
    };
    inline const FUSIONHUD_TrackerRow* ToC(const hud::Quest& quest, bool first, TrackerView& view) {
        view.objectives.clear();
        for (const auto& objective : quest.objectives) view.objectives.push_back(objective.text.c_str());
        view.c = {sizeof(FUSIONHUD_TrackerRow), quest.title.c_str(), static_cast<uint32_t>(view.objectives.size()),
                  view.objectives.data(), quest.main, quest.event, first};
        return &view.c;
    }

    // `stars` draws that many icons and `age` picks the banner's frame, so both are bounded here.
    inline std::optional<hud::Reward> From(const FUSIONHUD_Reward* c) {
        if (!Readable(c) || !std::isfinite(c->age)) return std::nullopt;
        hud::Reward reward;
        reward.kind = static_cast<hud::RewardKind>(std::clamp(c->kind, 0, 6));
        reward.header = Text(c->header);
        reward.title = Text(c->title);
        for (uint32_t i = 0; c->lines && i < c->lineCount; ++i) reward.lines.push_back(Text(c->lines[i]));
        reward.stars = std::clamp(c->stars, 0, 5);
        reward.description = Text(c->description);
        reward.prompt = Text(c->prompt);
        reward.age = c->age;
        reward.id = c->id;
        reward.form = c->form;
        reward.extra = c->extra;
        reward.count = c->count;
        return reward;
    }
    inline std::optional<hud::CurrencyUpdate> From(const FUSIONHUD_Currency* c) {
        if (!Readable(c)) return std::nullopt;
        hud::CurrencyUpdate update{.before = c->before, .change = c->change, .age = c->age};
        if (c->icon && *c->icon) update.icon = c->icon;
        return update;
    }
    inline std::optional<hud::ChallengeProgress> From(const FUSIONHUD_ChallengeProgress* c) {
        if (!Readable(c)) return std::nullopt;
        return hud::ChallengeProgress{Text(c->text), c->current, c->total, c->age};
    }
    inline std::optional<hud::ChallengeDone> From(const FUSIONHUD_ChallengeDone* c) {
        if (!Readable(c)) return std::nullopt;
        hud::ChallengeDone done{.text = Text(c->text), .rewardLabel = Text(c->rewardLabel), .rewardValue = Text(c->rewardValue),
                                .age = c->age};
        if (c->header && *c->header) done.header = c->header;
        if (FUSIONHUD_HAS(FUSIONHUD_ChallengeDone, c, rewardIcon)) done.rewardIcon = Text(c->rewardIcon);
        return done;
    }
    inline std::optional<hud::Revive> From(const FUSIONHUD_Revive* c) {
        if (!Readable(c)) return std::nullopt;
        return hud::Revive{Text(c->title), c->seconds, Text(c->hint), c->hold};
    }
    // At most 12 prompts; a prompt without a key or a label is dropped.
    inline std::optional<hud::PromptPanel> From(const FUSIONHUD_PromptPanel* c) {
        if (!Readable(c)) return std::nullopt;
        hud::PromptPanel panel{.title = Text(c->title), .subtitle = Text(c->subtitle), .status = Text(c->status)};
        for (uint32_t i = 0; Readable(c->prompts) && i < c->promptCount && panel.prompts.size() < 12; ++i) {
            const auto& prompt = At(c->prompts, i);
            if (!Readable(&prompt) || !prompt.key || !*prompt.key || !prompt.label || !*prompt.label) continue;
            panel.prompts.push_back({prompt.key, prompt.label});
        }
        if (panel.title.empty() && panel.prompts.empty()) return std::nullopt;
        return panel;
    }
    inline std::optional<hud::ReputationUpdate> From(const FUSIONHUD_Reputation* c) {
        if (!Readable(c)) return std::nullopt;
        return hud::ReputationUpdate{Text(c->faction), Text(c->title), Text(c->standing), c->leftTier, c->rightTier, c->from, c->to,
                                     c->loss != 0, c->levelUp != 0, Text(c->banner), c->age};
    }
    inline std::optional<hud::RadioFlyout> From(const FUSIONHUD_Radio* c) {
        if (!Readable(c)) return std::nullopt;
        return hud::RadioFlyout{Text(c->speaker), Text(c->portrait), Text(c->subtitle), c->speaking != 0, c->age, c->offAge};
    }
    inline std::optional<hud::CasinoResult> From(const FUSIONHUD_Casino* c) {
        if (!Readable(c)) return std::nullopt;
        return hud::CasinoResult{static_cast<hud::CasinoResult::Game>(std::clamp(c->game, 0, 1)),
                                 static_cast<hud::CasinoResult::Color>(std::clamp(c->color, 0, 3)), Text(c->verdict), Text(c->colorName),
                                 c->number, Text(c->bet), c->age};
    }
    inline std::optional<hud::CasinoFanfare> From(const FUSIONHUD_Fanfare* c) {
        if (!Readable(c)) return std::nullopt;
        return hud::CasinoFanfare{static_cast<hud::CasinoFanfare::Kind>(std::clamp(c->kind, 0, 4)), c->age};
    }
    inline std::optional<std::pair<hud::VatsOverlay, std::vector<WorldPoint>>> From(const FUSIONHUD_Vats* c) {
        if (!Readable(c)) return std::nullopt;
        hud::VatsOverlay vats{.selected = c->selected, .critical = c->critical != 0, .age = c->age};
        std::vector<WorldPoint> points;
        for (uint32_t i = 0; Readable(c->parts) && i < c->partCount; ++i) {
            const auto& part = At(c->parts, i);
            if (!Readable(&part)) continue;
            vats.parts.push_back({.name = Text(part.name), .chance = part.chance, .health = part.health});
            points.push_back({part.x, part.y, part.z});
        }
        return std::pair{std::move(vats), std::move(points)};
    }
    inline std::optional<std::pair<hud::Quest, bool>> From(const FUSIONHUD_TrackerRow* c) {
        if (!Readable(c)) return std::nullopt;
        hud::Quest quest{.title = Text(c->title), .main = c->main != 0, .event = c->event != 0};
        for (uint32_t i = 0; c->objectives && i < c->objectiveCount; ++i) quest.objectives.push_back({Text(c->objectives[i])});
        return std::pair{std::move(quest), c->first != 0};
    }
}
