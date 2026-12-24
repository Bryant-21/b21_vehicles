#pragma once
#include "fusionhud/Hud.h"
#include "fusionui/HudElements.h"
#include "fusionui/modern/Theme.h"

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <utility>

namespace fusionui::screens::hud {
    struct DamageNumber {
        ImVec2 at;          // stage point of the hit
        int value = 0;
        bool crit = false;      // bonus damage: larger, brighter
        bool resisted = false;  // the target resisted it: smaller, dimmer
        float age = 0.0F;
        ImU32 base = 0;         // [DamageNumbers] sColor "red": the game's warning colour; 0 takes the HUD colour
        float scale = 1.0F;     // [DamageNumbers] fScale
        float fade = -1.0F;     // >= 0: the bounce animation's alpha (it has moved `at`); the style's own rise and fade stay off
    };
    // Expired when age > core::hud::DamageNumberLife(crit).
    void DamageNumbers(std::span<const DamageNumber> numbers, float alpha);

    // Hostile (red bar), friendly (gold) or neutral (HUD colour).
    enum class Disposition { Hostile, Neutral, Friendly };
    // The icon after the name: a skull for a tougher-than-you enemy, a target for a hunted
    // one; the level (1 easy, 2 medium, 3 difficult) picks the art.
    enum class EncounterType { None, Skull, Target };
    struct Nameplate {
        ImVec2 at;          // stage point above the actor's head
        float scale = 1.0F; // distance scale, about `at`
        std::string name;
        int level = -1;
        int stars = 0;
        bool legendary = false;  // boss crown over the level box
        EncounterType encounter = EncounterType::None;
        int encounterLevel = 0;  // 1..3; 0 hides the encounter icon
        Disposition disposition = Disposition::Hostile;
        ImU32 color = 0;    // team colour; 0 = the disposition's palette colour
        float health = 1.0F;
        float trail = -1.0F;  // health before the last hit, drawn dim behind the fill (< health hides)
        bool expanded = false;           // health numbers + resistances under the bar
        std::string healthText;          // "325/500"
        std::vector<Resistance> resistances;
        std::vector<std::string> dots;   // damage-over-time running on the target: damage.* keys, right of the bar
        bool pet = false;  // an animal teammate: a paw before the name
    };
    // Encounter icon art for a type and level ("" when hidden).
    inline std::string_view EncounterIcon(EncounterType type, int level) {
        constexpr std::string_view kSkull[] = {"hud.enemy.skull", "hud.enemy.skull.elite", "hud.bounty"};
        constexpr std::string_view kTarget[] = {"hud.enemy.target", "hud.enemy.target.elite", "hud.enemy.target.boss"};
        if (type == EncounterType::None || level < 1) return {};
        const int i = (level > 3 ? 3 : level) - 1;
        return type == EncounterType::Skull ? kSkull[i] : kTarget[i];
    }
    void Nameplates(std::span<const Nameplate> plates, const Palette& palette, float alpha);

    // SharedQuest, Briefcase, Terminal and Alert are icon-art markers of the 76 style.
    // QuestDistance / QuestNPC: FloatingTarget's mid-distance and actor-target quest frames (mapmarkerlibrary.swf).
    enum class MarkerKind { QuestMain, Quest, Target, Recon, Icon, SharedQuest, Briefcase, Terminal, Alert, QuestDistance, QuestNPC };
    // FO4's floating marker type (HUDMarkerData's MarkerIconTypes); the FO4, Skyrim, Starfield and Fallout 3 / New Vegas
    // styles draw their own game's art by it, the 76 style by `kind`.
    enum class MarkerType { Quest, QuestDoor, PlayerSet, Location, Companion, PowerArmor, Enemy, EnemyTargeted, Recon };
    struct WorldMarker {
        ImVec2 at;  // icon base
        MarkerKind kind = MarkerKind::Quest;
        std::string icon;   // MarkerKind::Icon only
        std::string label;  // objective text beside quest markers, wraps at 364, up to seven lines
        float alpha = 1.0F;
        float pulseAge = -1.0F;  // active quest: seconds into the looping 2 s pulse round the icon (< 0 hides)
        MarkerType type = MarkerType::Quest;
        std::string distance;  // "120m": Starfield prints it under the marker
        bool hostile = false;  // FO4 tints a hostile target's marker (SetToHUDColor)
    };
    void WorldMarkers(std::span<const WorldMarker> markers, const Palette& palette, float alpha);

    enum class Reticle { None, Dot, Standard, Activate, Command };
    struct Crosshair {
        Reticle state = Reticle::Standard;
        float spread = 19.0F;    // Standard tick radius
        bool hostile = false;    // aiming at a hostile: red
        // [Crosshair] sHitMarker in core::hud::HitMarkerStyle's order (0 = the HUD style's game): whose hit, critical and kill
        // markers draw from the player's last hit, kill and critical (seconds; < 0 none).
        int hitStyle = 0;
        // [Crosshair] sStyle in core::hud::CrosshairSet's order (0 = the HUD style's game): whose crosshairs draw.
        int set = 0;
        float strikeAge = -1.0F, killAge = -1.0F, critAge = -1.0F;
        bool heavy = false, critical = false;  // the last hit struck a weak spot / was a critical
        // A fusionui::crosshairs key per Reticle state; empty draws the style's own.
        std::array<std::string, 5> overrides{};
        // [Crosshair] bWeaponReticles: the equipped weapon's kind (hudrules::WeaponReticle), which the drawing style turns
        // into its own crosshair for Standard unless `overrides` names one. Empty: off or no kind.
        std::string weapon;
    };
    void CrosshairGroup(const Crosshair& crosshair, const Palette& palette, float alpha);

    enum class Explosive { Grenade, Mine, Car };
    struct ExplosiveWarning {
        float bearing = 0.0F;  // radians from straight ahead, clockwise
        Explosive kind = Explosive::Grenade;
        float alpha = 1.0F;
        float age = 0.0F;  // seconds shown; drives the 28-frame warning pulse
    };
    void ExplosiveWarnings(std::span<const ExplosiveWarning> warnings, const Palette& palette, float alpha);
    // [Heal] bPopup: the quick key just pressed lit on a D-pad cross, beside what it used and how many
    // are left ("STIMPAK x 11"). `alpha` carries its fade.
    enum class Dpad : std::uint8_t { Up, Right, Down, Left };
    struct DpadPopup {
        Dpad pressed = Dpad::Right;
        std::string label;
        float alpha = 1.0F;
    };
    void DpadPopupGroup(const DpadPopup& popup, const Palette& palette, float alpha);
    // [Status] bEdgeHitFlash: red bands on the screen edges a hit on the player came from,
    // each edge's strength 0..1 (top, right, bottom, left; edgeflash::Flash). One look in every style.
    void EdgeHitFlash(const std::array<float, 4>& strength, const Palette& palette, float alpha);

    // Item is a provider's fact (one received item); the HUD turns it into Legendary or a plain pickup message.
    enum class RewardKind { Legendary, Rewards, QuestStarted, EventCompleted, QuestCompleted, Discovered, Item };
    struct Reward {
        RewardKind kind = RewardKind::Legendary;
        std::string header;              // "EVENT COMPLETED", "NEW!" (Legendary shows it when set)
        std::string title;
        std::vector<std::string> lines;  // Legendary: effect lines; Rewards: one item per line
        int stars = 0;                   // Legendary reveal stars
        std::string description;         // QuestStarted / QuestCompleted: the description phase after the name
        std::string prompt;              // QuestStarted: "HOLD [Y] TO TRACK" under the Vault Boy (reward.vaultboy art)
        float age = 0.0F;
        float movieAlpha = -1.0F;        // >= 0: a quest title paired with FO4's quest Vault Boy fades with it
        // Item facts: a new id per reward; the game's TESBoundObject* and its instance's ExtraDataList* (may be null).
        std::uint32_t id = 0;
        const void* form = nullptr;
        const void* extra = nullptr;
        int count = 1;
        // Legendary: the item's icon over the name in place of its model (a null form); empty keeps its room until it is rendered.
        std::optional<std::vector<IconRun>> icon = std::nullopt;
    };
    float RewardLife(const Reward& reward);
    // Producers run outside the render context and must supply their cached family.
    float RewardLife(const Reward& reward, modern::theme::Family family);
    void RewardBanner(const Reward& reward, const Palette& palette, float alpha);
    // The screen box (pixels: x0 y0 x1 y1) this frame's found-item card left for the item's model; none without a form.
    std::optional<std::array<float, 4>> RewardModelBox();

    // One currency transaction at a time (queue them; the next starts when
    // age > CurrencyLife()). The total slides in beside the icon, "+N" drops in, then the total rolls.
    struct CurrencyUpdate {
        std::string icon = "currency.caps.hud";  // currency.* key (caps: the HUD cap, not the menu one)
        int before = 0, change = 0;
        float age = 0.0F;
    };
    void CurrencyFlyout(const CurrencyUpdate& update, float alpha);
    // [Notifications] bCurrencyColors: each currency icon in its own colours instead of the HUD colour. Any thread.
    void SetCurrencyColors(bool on);
    // [Status] bReverseBars, and Native Equipment Condition's own weapon bar flip. Any thread.
    void SetReverseBars(bool on);
    void SetNecWeaponBarFlipped(bool on);
    // [WeaponCondition] sDirection: "auto", "left" or "right". Any thread.
    void SetConditionDirection(std::string_view direction);

    // Progress on one challenge ("Kill a Mutant Hound  2/3").
    struct ChallengeProgress {
        std::string text;
        int current = 0, total = 1;
        float age = 0.0F;
    };
    float ChallengeFlyoutLife();
    void ChallengeUpdate(const ChallengeProgress& progress, float alpha);
    // "CHALLENGE COMPLETE!" with the reward: a picture (perk pack, atoms...) when the
    // caller has one, else big label + value ("XP" "+50").
    struct ChallengeDone {
        std::string header = "CHALLENGE COMPLETE!";
        std::string text;               // "Kill a Mutant Hound (3/3)"
        std::string rewardLabel, rewardValue;
        std::string rewardIcon;         // icon key; drawn in place of rewardLabel
        ImTextureID rewardImage{};
        float age = 0.0F;
    };
    void ChallengeComplete(const ChallengeDone& done, float alpha);

    struct TeamMember {
        std::string name, subtitle;  // subtitle: shared perk / status
        float health = 1.0F;
        ImTextureID portrait{};      // 0: no picture
        bool downed = false, leader = false;
        float rads = 0.0F;           // 0..1 of max, eats the meter from the right
        int level = -1;              // "[99]" after the name; < 0 hides it
        bool levelUp = false;        // level-up badge beside the level
        enum class Voice { None, HasMic, Speaking, Muted, Channel } voice = Voice::None;
        std::vector<IconRun> weapon;  // side render of the equipped weapon; empty draws nothing
        // One icon in the row's status slot; the values are FUSIONHUD_TeamRow::status.
        enum class Status { None, Downed, Attacking, Driving, WillDrive, Riding, Holding, Busy } status = Status::None;
        float ap = -1.0F;               // 0..1 of max, a thin bar under health; < 0 hides it
        int stimpaks = -1, grenades = -1;  // counts under the bar; < 0 hides each
    };
    // Portrait presentation (Tales' companion options): side in stage units, shape, a tile behind the picture
    // (0: none), a border in the row colour, a drop shadow, and compact rows: the portrait alone with health
    // and radiation as a bar beside a square tile or a ring round a circle.
    struct TeamLook {
        float portrait = 56.0F;
        enum class Shape { Square, Rounded, Circle } shape = Shape::Square;
        ImU32 background = 0;
        bool border = false, shadow = false, compact = false;
        bool weapon = false;  // each member's TeamMember::weapon beside the row
        float backgroundOpacity = 1.0F;  // scales `background` and the shadow tile
        bool softBorder = false;  // the border fades outward instead of a hard line
        bool tint = false;        // portraits multiplied by the row colour
    };
    // Rows stacked upward from the HP bar, left edge.
    void TeamRows(std::span<const TeamMember> team, const Palette& palette, float alpha, const TeamLook& look = {});

    // What a downed player sees.
    struct Revive {
        std::string title = "CRITICALLY INJURED";
        int seconds = 30;                    // bleed-out timer
        std::string hint = "[TAB] GIVE UP";
        float hold = 0.0F;  // 0..1 of the give-up hold; a bar under the hint while > 0
    };
    void RevivePrompt(const Revive& revive, float alpha);

    // A provider's mode prompts (FUSIONHUD_PromptPanel): C.A.M.P., tent and power armor placement.
    struct PromptPanel {
        std::string title, subtitle;
        std::string status;  // a refusal in the hostile colour; empty none
        struct Prompt {
            std::string key, label;
            bool operator==(const Prompt&) const = default;
        };
        std::vector<Prompt> prompts;
        bool operator==(const PromptPanel&) const = default;
    };
    void PromptPanelOverlay(const PromptPanel& panel, const Palette& palette, float alpha);

    // A junk item's component; `tagged` = tagged for search (the magnifier beside it).
    struct HoverComponent {
        std::string name;
        int count = 1;
        bool tagged = false;
    };
    // Where quick loot lists them: for the selected row only, or after / under every row's name.
    enum class LootComponents { Selected, Inline, Below };
    struct LootRow {
        std::string text;
        int count = 1;
        std::vector<HoverComponent> components;
        // Inline flags after the name: favourite heart, legendary stars, set bonus,
        // "+" better than equipped, quest item, tagged-for-search magnifier.
        bool favorite = false, setBonus = false, better = false, quest = false, tagged = false;
        int stars = 0;
        float condition = -1.0F, conditionThreshold = 0.0F;  // 0..2 condition bar: the CND column when columns show, else at the right (< 0 hides)
        ImU32 rarity = 0;         // rarity pip colour at the row's right edge (0 hides)
        std::vector<IconRun> runs;  // the item's rendered icon before the name
        std::string icon;           // its category glyph (item.* key), drawn while `runs` is empty; both empty hides
        // WT, VAL and V/W (value per unit weight) columns, as Tales' Flash quick loot showed them; < 0 is "--".
        float weight = -1.0F;
        int value = -1;
        ImU32 tint = 0;  // the icon's colour ([General] sIconColors); 0 = the row's ink
        bool locked = false;  // the padlock after the name (item locks)
        bool unique = false;  // the unique gem after the name and stars
        // The stats card's rows a list row lacks (< 0 or empty hides one).
        float damage = -1, armor = -1;
        std::string ammo;
        int ammoCount = -1;
        std::string favoriteKey;  // the favourites slot's key beside the heart; empty draws the heart alone
        ImU32 radBadge = 0;       // a radiation mark on the icon's lower right corner, after the name without an icon
    };
    struct QuickLoot {
        std::string title;
        std::string search;  // the list's search query; shown while non-empty or `searching`
        bool searching = false;
        std::vector<LootRow> rows;
        int selected = 0;
        int pageRows = 5;    // [QuickLoot] iRows: the most rows shown, and the list height the panel is placed for
        bool fit = true;     // [QuickLoot] bFitToItems: the list is as tall as its rows
        std::string weight;  // "183/250"
        struct Hint {
            std::string key, label;
            std::uint32_t pad = kNoPad;
        };
        std::vector<Hint> hints;
        bool statsCard = false;  // the selected row's card (ItemHover's rows) under the hints
        bool valuePerWeight = false;  // the card's value per unit weight ([ItemHover] bValuePerWeight)
        bool crime = false;      // taking is stealing: the hints draw in the hostile colour
        bool framed = true;      // false: the title and hints alone, no list frame or carry weight (workbenches, stations)
        // [ItemLists]: the WT, VAL and V/W columns kept, their headings renamed (empty keeps the stock one), faint lines
        // between them, and the icons' size.
        std::array<bool, 3> columns{true, true, true};
        std::array<std::string, 3> headings;
        bool dividers = false;
        LootComponents components = LootComponents::Below;
        float iconScale = 1.0F;
        std::vector<std::pair<std::string, std::string>> cardRows;  // label, value: the selected row's statsCard lines after VALUE
        bool chilled = false;    // a food mod's fridge: the cold mark beside the title
    };
    void QuickLootPanel(const QuickLoot& loot, const Palette& palette, float alpha);

    struct ItemHover {
        std::string icon;        // item.* key: the category glyph, drawn when `runs` is empty
        std::vector<IconRun> runs;  // the item's catalog or rendered icon
        std::string name;
        std::vector<HoverComponent> components;
        std::string key = "E", action = "TAKE";
        int stars = 0;
        bool crime = false;      // activating is a crime (STEAL): the prompt draws in the hostile colour
        // The card under the name: `components` and the CONDITION meter always, the rest with statsCard (< 0 or empty hides
        // a line)
        bool statsCard = false;
        float weight = -1, condition = -1, damage = -1, armor = -1;
        float conditionThreshold{};
        int value = -1;
        std::string ammo;   // a gun's ammo as it is modded (short name)
        int ammoCount = -1;
        bool valuePerWeight = false;  // [ItemHover] bValuePerWeight
        ImU32 tint = 0;  // the icon's colour ([General] sIconColors); 0 = the ink
        bool unique = false;  // the unique gem after the name and stars
        bool tagged = false;  // FO4's tagged-for-search magnifier after the name (a component is tagged)
        std::uint32_t pad = kNoPad;  // `key`'s pad button
        // FO4's second rollover hint ("R) PLAY" on a holotape); empty when the stock bar shows one hint
        std::string secondKey, secondAction;
        std::uint32_t secondPad = kNoPad;
        std::vector<RolloverHint> extra;  // a provider's hints after FO4's (the FO76 style draws them)
        std::vector<std::pair<std::string, std::string>> cardRows;  // label, value: more statsCard lines after VALUE
    };
    void ItemHoverDetails(const ItemHover& item, const Palette& palette, float alpha);

    // FO4's own HUD messages ("Radio signal lost.", "... Installed") and objective popup rows, as HUDMenu shows
    // them: `alpha` is the stock row's fade, so the native rows keep FO4's queue and timing.
    struct HudMessage {
        std::string text;
        bool radio = false;
        float alpha = 1.0F;
    };
    struct ObjectiveUpdate {
        std::string text;
        bool completed = false;
        float alpha = 1.0F;
    };
    struct Messages {
        std::vector<HudMessage> messages;      // top to bottom, as FO4 stacks them
        std::vector<ObjectiveUpdate> objectives;
    };
    void MessageList(const Messages& messages, const Palette& palette, float alpha);

    // The location name FO4 shows on entering a place ("Sanctuary"), at the stock fade.
    struct LocationName {
        std::string text;
        float alpha = 1.0F;
    };
    void LocationText(const LocationName& location, const Palette& palette, float alpha);

    // The dialogue or general subtitle FO4 shows bottom centre (speaker empty when the game hides it), at the stock fade.
    struct Subtitle {
        std::string speaker, text;
        float alpha = 1.0F;
    };
    void SubtitleText(const Subtitle& subtitle, const Palette& palette, float alpha);
    // [Subtitles] bBackground. Any thread.
    void SetSubtitleBackground(bool on);

    // The box a playing Vault Boy movie (FO4's quest and perk SWFs) fills. The game plays the movie in its own clip,
    // which the HUD moves onto this box; the style draws only the slot (an outline in the layout editor).
    struct VaultBoySlot {
        bool preview{};       // layout editor: outline the slot
        bool playing = true;  // a movie is up: notices stack clear of it (the slot is laid out either way)
    };
    void VaultBoyFrame(const VaultBoySlot& slot, const Palette& palette, float alpha);

    // HUDMenu's smaller widgets, each at its stock fade (`alpha`): RightMeters_mc's survival fatigue gain
    // (FatigueWarning_mc), Pip-Boy light (FlashLightWidget_mc) and power armor no-power prompt
    // (PowerArmorLowBatteryWarning_mc.WarningTextHolder_mc) and the tutorial popup (TutorialText_mc with its
    // TutorialHeads_mc). The crippled-limb Vault Boy (TopRightGroup_mc.VaultBoyCondition_mc) is never redrawn: FO4's shows,
    // tinted in the style's ink ([Status] bStockWidgets).
    struct FatigueWarning {
        float alpha = 1.0F;
    };
    void FatigueGain(const FatigueWarning& fatigue, const Palette& palette, float alpha);
    struct Flashlight {
        float alpha = 1.0F;
    };
    void FlashlightIndicator(const Flashlight& light, const Palette& palette, float alpha);
    // sPANoPowerExitPrompt as the stock field shows it ("No Power. Hold E to Exit."), as a plate in the style's look.
    struct PowerArmorWarning {
        std::string text;
        float alpha = 1.0F;
    };
    void PowerArmorWarningPlate(const PowerArmorWarning& warning, const Palette& palette, float alpha);
    struct Tutorial {
        std::string text;
        int head = 0;  // TutorialHeads_mc's Head_00..02, picked at random by the movie
        float alpha = 1.0F;
    };
    void TutorialPopup(const Tutorial& tutorial, const Palette& palette, float alpha);

    struct CampHint {
        std::string text;        // "C.A.M.P. UNAVAILABLE HERE"
        std::string key, action; // optional prompt
    };
    void CampHintBanner(const CampHint& hint, const Palette& palette, float alpha);

    // The weekday, date and time in an upper corner: an element of fusionui/HudElements.h, as another mod's clock would be.
    struct Clock {
        std::string time, date;  // "9:47 AM", "Monday, October 23, 2287"; either may be empty
    };
    enum class ClockCorner { Off, Left, Right };
    // Off takes it out of the layout editor. Any thread.
    void SetClockCorner(const FUSIONUI_HudElementsApi* api, ClockCorner corner);
    // Call it before the rest of the HUD: what the style has in that corner then starts under it.
    void ClockWidget(const Clock& clock, float alpha);

    // The player's carry weight by the bottom-right meters: an element of fusionui/HudElements.h, as the clock is.
    struct CarryWeight {
        float carried = 0, maximum = 0;
        float warning = 0.9F;  // share of the maximum that turns it yellow
    };
    // Once is enough; it stays in the layout editor. Any thread.
    void AddCarryWeightElement(const FUSIONUI_HudElementsApi* api);
    void CarryWeightWidget(const CarryWeight& weight, const Palette& palette, float alpha);

    // Times the player died and was knocked down, at the left edge: an element of fusionui/HudElements.h, as the clock is.
    struct DeathTracker {
        std::vector<std::string> rows;  // "Deaths: 3"
    };
    // Off takes it out of the layout editor. Any thread.
    void SetDeathTrackerElement(const FUSIONUI_HudElementsApi* api, bool shown);
    void DeathTrackerWidget(const DeathTracker& tracker, float alpha);
}
