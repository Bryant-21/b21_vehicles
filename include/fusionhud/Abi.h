/* Fusion HUD provider ABI: how other plugins feed the HUD. Plain C, so any compiler or language can use it.
   docs/PROVIDER_API.md explains the rules; fusionhud/Provider.h is the C++ helper.

   Find the host with GetModuleHandleW(L"FusionHUD.dll") + GetProcAddress(FUSIONHUD_GET_API) after F4SE's
   kPostLoad, then register one FUSIONHUD_Provider. Every callback is optional (NULL = not provided).

   Versioning: each struct starts with `size`, set by whoever allocates it. A struct only grows: new fields go at
   the end. A reader or writer touches a field only when `size` covers it (FUSIONHUD_HAS); the host zero-fills
   the rest. Callbacks that return data claim each field by setting its bit in `set`; the host merges providers
   in priority order (higher first, then name) and the first provider that claims a field wins. List sinks
   concatenate in the same order.

   Strings and arrays a provider returns stay its own; they must stay valid until that provider's next call of
   the same callback. The host copies what it keeps. */
#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define FUSIONHUD_ABI_VERSION 1u
#define FUSIONHUD_GET_API "FUSIONHUD_GetApi"
#define FUSIONHUD_HAS(type, s, field) ((s)->size >= offsetof(type, field) + sizeof(((type*)0)->field))

/* ---- Sample thread (F4SE task, about every 100 ms) ---- */

/* An actor the HUD shows (enemy meter, nameplates), and the player. `actor` is RE::Actor*. */
enum { FUSIONHUD_ACTOR_STARS = 1u, FUSIONHUD_ACTOR_BOSS = 2u, FUSIONHUD_ACTOR_TEAMMATE = 4u, FUSIONHUD_ACTOR_VEHICLE = 8u };
typedef struct FUSIONHUD_Actor {
    uint32_t size, set;
    int32_t stars;     /* legendary rank 0..5 */
    int32_t boss;      /* a boss: the hardest encounter icon */
    int32_t teammate;  /* counts as the player's team (ally standing, team colour) */
    float vehicleHealth;  /* the vehicle the actor drives or rides: its health over its maximum, 0..1; a bar under the
                             actor's own (the target's or the player's). Written only when `size` covers it. */
} FUSIONHUD_Actor;

/* Player status the stock HUD has no meter for. Fills are 0..1; < 0 hides that meter. */
enum {
    FUSIONHUD_STATUS_HUNGER = 1u, FUSIONHUD_STATUS_THIRST = 2u, FUSIONHUD_STATUS_FERAL = 4u, FUSIONHUD_STATUS_GLOW = 8u,
    FUSIONHUD_STATUS_NO_NEEDS = 16u, FUSIONHUD_STATUS_INSIDE_AREA = 32u, FUSIONHUD_STATUS_HYGIENE = 64u,
    FUSIONHUD_STATUS_TEMPERATURE = 128u, FUSIONHUD_STATUS_AMBIENT_TEMPERATURE = 256u, FUSIONHUD_STATUS_WIND_SPEED = 512u
};
typedef struct FUSIONHUD_Status {
    uint32_t size, set;
    float hunger, thirst;
    float feral;          /* ghoul feral meter */
    float glow;           /* radiation glow on the health bar */
    int32_t noNeeds;      /* hide hunger and thirst, even the host's survival fallback */
    int32_t insideArea;   /* the player stands in a quest area: the compass rolls its area art on */
    float hygiene;        /* 0 filthy .. 1 clean, in every difficulty; written only when `size` covers it */
    /* Readouts beside the needs meters, in every difficulty and written only when `size` covers them. Temperatures are
       in degrees Fahrenheit, below -459.67 hides; wind is in mph, below 0 hides. The HUD shows the player's units. */
    float temperature;          /* body temperature */
    float ambientTemperature;   /* the air around the player */
    float windSpeed;
} FUSIONHUD_Status;

/* A boss health bar under the compass (up to three; the first shows). */
enum { FUSIONHUD_ENCOUNTER_HOSTILE_TARGET = 1u };
typedef struct FUSIONHUD_Encounter {
    uint32_t size;
    uint32_t id;
    const char* name;
    float health;
    /* Full-width so an older row's trailing padding cannot be read as flags. */
    uint64_t flags;
} FUSIONHUD_Encounter;
typedef struct FUSIONHUD_EncounterSink {
    void* host;
    void (*add)(void* host, const FUSIONHUD_Encounter* encounter);
} FUSIONHUD_EncounterSink;

/* A tracked quest (`quest` is RE::TESQuest*). Category: 0 main, 1 side, 2 misc, 3 event. Timers in seconds, < 0 none. */
enum { FUSIONHUD_QUEST_CATEGORY = 1u, FUSIONHUD_QUEST_TIMER = 2u };
typedef struct FUSIONHUD_Quest {
    uint32_t size, set;
    int32_t category;
    float timer;
} FUSIONHUD_Quest;
/* PROGRESS: a meter under the objective, 0..1; `twoWay` fills it from its centre, `meterLeft` / `meterRight` name its
   ends. OPTIONAL labels the row. ALERT flashes `alert` beside it. Fields past `timer` are written only when `size` covers them. */
enum { FUSIONHUD_OBJECTIVE_TIMER = 1u, FUSIONHUD_OBJECTIVE_PROGRESS = 2u, FUSIONHUD_OBJECTIVE_OPTIONAL = 4u, FUSIONHUD_OBJECTIVE_ALERT = 8u };
typedef struct FUSIONHUD_Objective {
    uint32_t size, set;
    float timer;
    float progress;
    int32_t twoWay;
    const char* meterLeft;
    const char* meterRight;
    int32_t optional;
    const char* alert;
} FUSIONHUD_Objective;

/* An active effect's card (`effect` is RE::ActiveEffect*). `icon` is the icon's frame name ("MutationIcon");
   `replaces` names the stock consumable category this effect stands for ("ChemsIcon"). */
enum { FUSIONHUD_EFFECT_ICON = 1u, FUSIONHUD_EFFECT_NEGATIVE = 2u, FUSIONHUD_EFFECT_HIDE = 4u, FUSIONHUD_EFFECT_REPLACES = 8u };
typedef struct FUSIONHUD_Effect {
    uint32_t size, set;
    const char* icon;
    int32_t negative;
    int32_t hide;
    const char* replaces;
} FUSIONHUD_Effect;
/* A card with no active effect behind it. `stacks` > 0 makes a stack card ahead of the others; `remaining`
   is 0..1 of the duration left, < 0 untimed. */
typedef struct FUSIONHUD_EffectCard {
    uint32_t size;
    const char* icon;
    int32_t negative;
    float remaining;
    int32_t stacks;
} FUSIONHUD_EffectCard;
typedef struct FUSIONHUD_EffectSink {
    void* host;
    void (*add)(void* host, const FUSIONHUD_EffectCard* card);
} FUSIONHUD_EffectSink;

/* The equipped weapon. Condition 0..2 (above 1 is over-repaired), < 0 hides it; iconKey resolves through icon().
   leftCondition is the same for a weapon in the left hand (equip index 1); it shows beside the right hand's. */
enum { FUSIONHUD_WEAPON_CONDITION = 1u, FUSIONHUD_WEAPON_ICON = 2u, FUSIONHUD_WEAPON_LEFT_CONDITION = 4u };
typedef struct FUSIONHUD_Weapon {
    uint32_t size, set;
    float condition;
    const char* iconKey;
    float leftCondition;
    uint32_t reservedV1; /* tail padding of the original 32-byte record */
    float conditionThreshold, leftConditionThreshold; /* optional fractions, same claim as each hand */
} FUSIONHUD_Weapon;

/* The magicka bar, for mods with a magic system (fields merge like the rest: the first claim wins).

   Who shows it: [Status] sMagickaBar is "auto" by default, and then the bar shows exactly while a provider claims
   FUSIONHUD_MAGICKA_ENABLED with enabled != 0. The player's own choice always wins over a provider: "on" shows the
   bar even while a provider sets enabled = 0, "off" hides it whatever providers ask. Either way it needs values:
   with no VALUES or ACTOR_VALUE claim (or a maximum <= 0) nothing draws.

   Values: `current` / `maximum` in any unit, or `actorValue` (RE::ActorValueInfo*), which the host reads off the
   player each sample: its current value over its permanent value plus temporary modifiers. VALUES wins when a
   provider claims both. `state`: 0 normal, 1 regeneration delayed (the fill dims), 2 warning (the bar pulses and
   does not fade). `flash` is a counter: each change flashes the bar for "not enough magicka" (the first value seen
   does not). `label` replaces the style's own ("MP", "MAGICKA"; Skyrim has none); `color` 0xRRGGBB replaces its fill
   colour. The bar fades out while full, as FO4 and Skyrim fade theirs, and the player moves it in Edit HUD Layout. */
enum {
    FUSIONHUD_MAGICKA_ENABLED = 1u, FUSIONHUD_MAGICKA_VALUES = 2u, FUSIONHUD_MAGICKA_ACTOR_VALUE = 4u,
    FUSIONHUD_MAGICKA_STATE = 8u, FUSIONHUD_MAGICKA_FLASH = 16u, FUSIONHUD_MAGICKA_LABEL = 32u, FUSIONHUD_MAGICKA_COLOR = 64u
};
enum { FUSIONHUD_MAGICKA_NORMAL = 0, FUSIONHUD_MAGICKA_REGEN_DELAY = 1, FUSIONHUD_MAGICKA_WARNING = 2 };
typedef struct FUSIONHUD_Magicka {
    uint32_t size, set;
    int32_t enabled;
    float current, maximum;
    const void* actorValue;
    int32_t state;
    uint32_t flash;
    const char* label;
    uint32_t color;
} FUSIONHUD_Magicka;

/* ---- Any thread ---- */

/* A rendered item icon: alpha runs on a grid x grid raster. `pending` asks the host to try again later. */
typedef struct FUSIONHUD_IconRun {
    int32_t x, y, length, alpha;
} FUSIONHUD_IconRun;
enum { FUSIONHUD_ICON_RUNS = 1u, FUSIONHUD_ICON_PENDING = 2u };
typedef struct FUSIONHUD_Icon {
    uint32_t size, set;
    uint32_t grid;
    uint32_t count;
    const FUSIONHUD_IconRun* runs;
    int32_t pending;
} FUSIONHUD_Icon;

/* An item's display name as the game shows it: the provider strips its own markup and reports stars and the
   unique gem. */
enum { FUSIONHUD_LABEL_STARS = 1u, FUSIONHUD_LABEL_TEXT = 2u, FUSIONHUD_LABEL_UNIQUE = 4u };
typedef struct FUSIONHUD_ItemLabel {
    uint32_t size, set;
    int32_t stars;
    const char* text;
    int32_t unique;
} FUSIONHUD_ItemLabel;

/* A compass or floating marker's quest area (`iconType` is RE::MarkerIconTypes, `handle` the target's
   ObjectRefHandle bits). The host points the marker at the area's centre and hides it inside the area. */
enum { FUSIONHUD_AREA_FOUND = 1u };
typedef struct FUSIONHUD_MarkerArea {
    uint32_t size, set;
    int32_t found, inside;
    double x, y, z, radius;
} FUSIONHUD_MarkerArea;

/* ---- UI thread (HUDMenu's advance, once per frame) ---- */

typedef struct FUSIONHUD_Tick {
    uint32_t size;
    float delta;
    int32_t gameplay;       /* the HUD shows and the game runs: toasts age */
    int32_t hudShown;       /* the full HUD shows (not a scope or another mode) */
    uint32_t xpDone;        /* the last experience sequence the host finished showing */
    const char* family;     /* the HUD's style: fo76, fo4, fnv, fo3, skyrim, starfield, modern */
} FUSIONHUD_Tick;

typedef struct FUSIONHUD_Reward {
    uint32_t size;
    /* Providers report facts; Fusion HUD picks the presentation ([Notifications] sRewardPresentation). 6 item: one item the player
       received (legendary when stars > 0), shown as the legendary banner with its model or as a plain pickup message.
       1 rewards: a quest's grants, one per line. 0 legendary is the banner the HUD draws; providers send 6. */
    int32_t kind;  /* 0 legendary, 1 rewards, 2 quest started, 3 event completed, 4 quest completed, 5 discovered, 6 item */
    const char* header;
    const char* title;
    uint32_t lineCount;
    const char* const* lines;
    int32_t stars;
    const char* description;
    const char* prompt;
    float age;
    /* Item facts (kind 6). `id` changes for each new reward; `form` (RE::TESBoundObject*) and `extra`
       (RE::ExtraDataList*, the instance; may be null) stay valid until the provider's next advance. */
    uint32_t id;
    const void* form;
    const void* extra;
    int32_t count;
} FUSIONHUD_Reward;

typedef struct FUSIONHUD_Currency {
    uint32_t size;
    const char* icon;  /* currency.* icon key */
    int32_t before, change;
    float age;
} FUSIONHUD_Currency;

typedef struct FUSIONHUD_ChallengeProgress {
    uint32_t size;
    const char* text;
    int32_t current, total;
    float age;
} FUSIONHUD_ChallengeProgress;

typedef struct FUSIONHUD_ChallengeDone {
    uint32_t size;
    const char* header;
    const char* text;
    const char* rewardLabel;
    const char* rewardValue;
    float age;
    const char* rewardIcon;  // appended: icon key drawn instead of rewardLabel
} FUSIONHUD_ChallengeDone;

typedef struct FUSIONHUD_Revive {
    uint32_t size;
    const char* title;
    int32_t seconds;
    const char* hint;
    float hold;
} FUSIONHUD_Revive;

typedef struct FUSIONHUD_Reputation {
    uint32_t size;
    const char* faction;  /* art code: reputation.<faction> */
    const char* title;
    const char* standing;
    int32_t leftTier, rightTier;
    float from, to;
    int32_t loss, levelUp;
    const char* banner;
    float age;
} FUSIONHUD_Reputation;

typedef struct FUSIONHUD_Radio {
    uint32_t size;
    const char* speaker;
    const char* portrait;
    const char* subtitle;
    int32_t speaking;
    float age, offAge;
} FUSIONHUD_Radio;

typedef struct FUSIONHUD_Casino {
    uint32_t size;
    int32_t game;   /* 0 roulette, 1 dice */
    int32_t color;  /* 0 none, 1 red, 2 black, 3 green */
    const char* verdict;
    const char* colorName;
    int32_t number;
    const char* bet;
    float age;
} FUSIONHUD_Casino;

typedef struct FUSIONHUD_Fanfare {
    uint32_t size;
    int32_t kind;  /* 0 slots 3, 1 slots 5, 2 slots lose, 3 derby win, 4 derby lose */
    float age;
} FUSIONHUD_Fanfare;

typedef struct FUSIONHUD_VatsPart {
    uint32_t size;
    const char* name;
    int32_t chance;
    float health;
    float x, y, z;  /* world point of the limb */
} FUSIONHUD_VatsPart;
typedef struct FUSIONHUD_Vats {
    uint32_t size;
    uint32_t partCount;
    const FUSIONHUD_VatsPart* parts;
    int32_t selected;
    int32_t critical;
    float age;
} FUSIONHUD_Vats;

/* One experience gain; the host plays each sequence once and reports it back in FUSIONHUD_Tick.xpDone. */
typedef struct FUSIONHUD_Experience {
    uint32_t size;
    uint32_t sequence;
    uint32_t startLevel, endLevel;
    float addedXP;
    float percentStart, percentEnd;
} FUSIONHUD_Experience;

/* A prompt panel over the lower centre while a provider's mode runs (placing a C.A.M.P., a tent, power armor): a title,
   an optional subtitle, the mode's key hints and a status line (a refusal, drawn in the hostile colour; empty none). It
   shows during gameplay only; the provider drops the claim when the mode ends. */
typedef struct FUSIONHUD_Prompt {
    uint32_t size;
    const char* key;    /* keycap text: "E", "R", "Mouse Wheel" */
    const char* label;
} FUSIONHUD_Prompt;
typedef struct FUSIONHUD_PromptPanel {
    uint32_t size;
    const char* title;
    const char* subtitle;
    const char* status;
    uint32_t promptCount;
    const FUSIONHUD_Prompt* prompts;
} FUSIONHUD_PromptPanel;

/* The toasts and overlays beside the frame. Each points at provider-owned data. `rewardNotice` hides FO4's own
   quest notice while the reward shows; `holdProgress` (0..1, < 0 none) turns the activate prompt into a hold bar. */
enum {
    FUSIONHUD_OVERLAY_REWARD = 1u, FUSIONHUD_OVERLAY_CURRENCY = 2u, FUSIONHUD_OVERLAY_CHALLENGE = 4u,
    FUSIONHUD_OVERLAY_CHALLENGE_DONE = 8u, FUSIONHUD_OVERLAY_REVIVE = 16u, FUSIONHUD_OVERLAY_REPUTATION = 32u,
    FUSIONHUD_OVERLAY_RADIO = 64u, FUSIONHUD_OVERLAY_CASINO = 128u, FUSIONHUD_OVERLAY_FANFARE = 256u,
    FUSIONHUD_OVERLAY_VATS = 512u, FUSIONHUD_OVERLAY_XP = 1024u, FUSIONHUD_OVERLAY_HOLD = 2048u, FUSIONHUD_OVERLAY_PROMPTS = 4096u
};
typedef struct FUSIONHUD_Overlays {
    uint32_t size, set;
    const FUSIONHUD_Reward* reward;
    int32_t rewardNotice;
    const FUSIONHUD_Currency* currency;
    const FUSIONHUD_ChallengeProgress* challenge;
    const FUSIONHUD_ChallengeDone* challengeDone;
    const FUSIONHUD_Revive* revive;
    const FUSIONHUD_Reputation* reputation;
    const FUSIONHUD_Radio* radio;
    const FUSIONHUD_Casino* casino;
    const FUSIONHUD_Fanfare* fanfare;
    const FUSIONHUD_Vats* vats;
    const FUSIONHUD_Experience* xp;
    float holdProgress;
    const FUSIONHUD_PromptPanel* prompts;
} FUSIONHUD_Overlays;

/* Extra quest tracker rows. `first` rows lead the tracked quests, the others follow them. */
typedef struct FUSIONHUD_TrackerRow {
    uint32_t size;
    const char* title;
    uint32_t objectiveCount;
    const char* const* objectives;
    int32_t main, event;
    int32_t first;
} FUSIONHUD_TrackerRow;
typedef struct FUSIONHUD_TrackerSink {
    void* host;
    void (*add)(void* host, const FUSIONHUD_TrackerRow* row);
} FUSIONHUD_TrackerSink;

/* ---- Render thread ---- */

/* A team row stacked over the health bar. `rgba` is side x side RGBA8 (NULL: no portrait); the host uploads it
   when `revision` changes. */
typedef struct FUSIONHUD_TeamRow {
    uint32_t size;
    uint32_t id;
    const char* name;
    const char* subtitle;
    float health, rads;
    int32_t downed, leader;
    int32_t level, levelUp;
    const uint8_t* rgba;
    uint32_t side;
    uint64_t revision;
    /* The voice icon beside the row: 0 none, 1 mic, 2 speaking, 3 muted, 4 channel (hud::TeamMember::Voice). A row
       whose `size` ends before it reads as 0. */
    int32_t voice;
    /* Was the struct's tail padding before `vehicle`, so a row of that size may hold anything here: never read. */
    int32_t reserved;
    /* A steering wheel on the row: 0 none, 1 will drive (faded), 2 driving now. A row whose `size` ends before it reads
       as 0. */
    int32_t vehicle;
    /* Was the struct's tail padding before `status`, so a row of that size may hold anything here: never read. */
    int32_t reserved2;
    /* One status icon on the row, where the wheel was: 0 none (following), 1 downed, 2 attacking, 3 driving, 4 will
       drive (faded wheel), 5 riding, 6 holding position, 7 busy. Set, it replaces `vehicle`; a row whose `size` ends
       before it shows `vehicle` as 3 or 4. */
    int32_t status;
    /* Was the struct's tail padding before `ap`, so a row of that size may hold anything here: never read. */
    int32_t reserved3;
    /* Action points, 0-1 of max: a thin bar under health. Negative hides it; a row whose `size` ends before it reads
       as -1. */
    float ap;
    /* Stimpaks and grenades (mines included) carried, drawn under the bar. Negative hides each; a row whose `size`
       ends before them reads as -1. */
    int32_t stimpaks, grenades;
} FUSIONHUD_TeamRow;
/* Portrait look. shape: 0 square, 1 rounded, 2 circle. background: 0 none, 1 grey, 2 HUD colour, 3 solid grey,
   4 solid HUD colour. border: 0 none, 1 outline, 2 soft (an outline fading outward; older hosts draw it as 1).
   `portrait` is the side in stage units. */
typedef struct FUSIONHUD_TeamLook {
    uint32_t size;
    float portrait;
    int32_t shape, background;
    int32_t border, shadow, compact;
    /* Nonzero: the host draws each member's equipped weapon beside the row. A look whose `size` ends before it reads
       as 0. */
    int32_t weapon;
    /* 0-1, multiplies the alpha of the tile behind each portrait and of its drop shadow. A look whose `size` ends
       before it reads as 1. */
    float backgroundOpacity;
    /* Nonzero: the host multiplies each portrait by its row colour, so greyscale pictures come out in the HUD colour.
       A look whose `size` ends before it reads as 0. */
    int32_t tint;
} FUSIONHUD_TeamLook;
typedef struct FUSIONHUD_TeamSink {
    void* host;
    void (*add)(void* host, const FUSIONHUD_TeamRow* row);
    void (*look)(void* host, const FUSIONHUD_TeamLook* look);
} FUSIONHUD_TeamSink;

/* ---- Pip-Boy (UI thread unless noted) ---- */

/* A quest's Pip-Boy DATA tab (`quest` is RE::TESQuest*): 0 main, 1 side, 2 misc, 3 leads, 4 events. An unclaimed
   quest goes by its own quest type. */
enum { FUSIONHUD_PIPBOY_QUEST_CATEGORY = 1u };
typedef struct FUSIONHUD_PipboyQuest {
    uint32_t size, set;
    int32_t category;
} FUSIONHUD_PipboyQuest;

/* The inventory icon of a spell the Pip-Boy would otherwise drop (`spell` is RE::TESForm*, a SPEL): the engine's
   item icon id (0x32 disease, 0x36 chems, ...). Called from the Pip-Boy's item icon lookup. */
enum { FUSIONHUD_SPELL_ICON = 1u };
typedef struct FUSIONHUD_SpellIcon {
    uint32_t size, set;
    uint32_t icon;
} FUSIONHUD_SpellIcon;

/* A Pip-Boy inventory item (`object` is RE::TESBoundObject*): what sorts it into the ARMOR and FOOD/DRINK tabs
   beyond its keywords. Called for every inventory row the Pip-Boy builds. */
enum { FUSIONHUD_PIPBOY_ITEM_POWER_ARMOR = 1u };
typedef struct FUSIONHUD_PipboyItem {
    uint32_t size, set;
    int32_t powerArmor;
} FUSIONHUD_PipboyItem;

/* A row the Pip-Boy's inventory just built (PipboyInventoryData::InitializeItem, main thread): `data`
   RE::PipboyInventoryData*, `item` RE::BGSInventoryItem*, `stack` its RE::BGSInventoryItem::Stack*, `node` the row's
   RE::PipboyObject* (a provider may add members to it), `handle` its RE::InventoryInterface::Handle* (NULL none) and
   `stackIndex` the stack's index in the item. Fusion HUD owns the hook; a provider observes rows through this. */
typedef struct FUSIONHUD_PipboyRow {
    uint32_t size;
    void* data;
    const void* item;
    const void* stack;
    void* node;
    const void* handle;
    uint32_t stackIndex;
} FUSIONHUD_PipboyRow;

/* A timer row on the Pip-Boy EFFECTS tab: an effect named `name` shows `remaining` ("2d 4h"). */
typedef struct FUSIONHUD_EffectTimer {
    uint32_t size;
    const char* name;
    const char* remaining;
} FUSIONHUD_EffectTimer;
typedef struct FUSIONHUD_EffectTimerSink {
    void* host;
    void (*add)(void* host, const FUSIONHUD_EffectTimer* timer);
} FUSIONHUD_EffectTimerSink;

/* A hint on the Pip-Boy's hotkey bar. The host draws it, listens for `keyboard` / `gamepad` (BS_BUTTON_CODE, 0 none:
   the provider reads its own key) and calls pipboyHotkey(id) on a press or a click. STAT hints show and listen only
   while the STAT page has focus and no gamepad is in use; AFTER_CLOSE closes the Pip-Boy first and calls back once
   nothing blocks gameplay. On the Pip-Boy a pad hint takes `gamepad` when the page leaves it free, else a View chord
   (View + A, LB, RB, D-pad Left / Right), and presses on the press: `gamepadHold` counts only on the perk chart. */
/* FUSIONHUD_HOTKEY_PAD: a hint of any page that also takes a pad button (`gamepad` asks for one; the bar assigns a free one
   and calls pipboyHotkey on it). Its keyboard key stays the provider's to read, unless KEYBOARD is set too. */
/* FUSIONHUD_HOTKEY_CHORD: with PAD, `gamepad` is asked for with View held. A host without this flag assigns a free one. */
/* FUSIONHUD_HOTKEY_PERKCHART: a hint on Fusion HUD's level-up perk chart instead of the Pip-Boy. The chart listens for
   its key (`key`, a letter keycap) and for `gamepad` (with `gamepadHold`) when that is X, Y, L3, R3 or Select and no earlier
   chart hint has it (else the next free of those, without the hold), and calls
   pipboyHotkey(id) on a press or a click, with the chart still open. The chart's modal window keeps those keys from the
   game's own input handlers. */
/* FUSIONHUD_HOTKEY_KEYBOARD: a hint of any page whose `keyboard` key the host reads. Not while the player types or a menu
   is over the Pip-Boy. The page's own keys win, then a hint whose provider reads its key itself, then the first hint in
   provider order; one that loses answers the mouse only, and the log names both mods. A host without this flag draws the
   hint and takes its clicks. */
enum {
    FUSIONHUD_HOTKEY_STAT = 1u,
    FUSIONHUD_HOTKEY_AFTER_CLOSE = 2u,
    FUSIONHUD_HOTKEY_PAD = 4u,
    FUSIONHUD_HOTKEY_PERKCHART = 8u,
    FUSIONHUD_HOTKEY_KEYBOARD = 16u,
    FUSIONHUD_HOTKEY_CHORD = 32u
};
typedef struct FUSIONHUD_PipboyHotkey {
    uint32_t size;
    const char* id;
    const char* key;    /* keycap text */
    const char* label;
    int32_t enabled;
    uint32_t flags;
    uint32_t keyboard, gamepad;
    float gamepadHold;
} FUSIONHUD_PipboyHotkey;
typedef struct FUSIONHUD_PipboyHotkeySink {
    void* host;
    void (*add)(void* host, const FUSIONHUD_PipboyHotkey* hotkey);
} FUSIONHUD_PipboyHotkeySink;

/* The Pip-Boy inventory's selected row (FUSIONHUD_Api::pipboySelection): `object` RE::TESBoundObject*, `extra` its
   stack's RE::ExtraDataList* (NULL none) and `stackIndex` the stack's index in the item. The caller sets `size`. */
typedef struct FUSIONHUD_PipboySelection {
    uint32_t size;
    const void* object;
    const void* extra;
    uint32_t stackIndex;
} FUSIONHUD_PipboySelection;

/* A circle on the Pip-Boy world and local maps (a quest area). `world` is the area's RE::TESWorldSpace form ID, or 0 for an
   interior, where `cell` is its RE::TESObjectCELL form ID; `x`, `y` and `radius` are in that world's units. The world map
   shows areas whose world shares the player's map root (child worlds are carried onto their map parent); the local map
   those in the player's world or cell. `hostile` draws it red. */
typedef struct FUSIONHUD_MapArea {
    uint32_t size;
    uint32_t world, cell;
    double x, y, radius;
    int32_t hostile;
} FUSIONHUD_MapArea;
typedef struct FUSIONHUD_MapAreaSink {
    void* host;
    void (*add)(void* host, const FUSIONHUD_MapArea* area);
} FUSIONHUD_MapAreaSink;

/* A point a provider puts on the compass (FUSIONHUD_Provider::compassMarkers): `x`, `y`, `z` in the player's current
   worldspace or interior. The compass places it by its bearing from the player and labels its distance, as the power
   armor marker; `icon` is the art's key, or a map symbol ("fo4_Car": the style's map art for it). NULL, or a key with no
   art: the power armor marker's. "fo4_PlayerSet" (a map pin) draws as the style draws FO4's own custom marker. `label`
   (NULL: none) goes before the distance, as a location's name does. */
typedef struct FUSIONHUD_CompassPoint {
    uint32_t size;
    double x, y, z;
    const char* icon;
    const char* label;
} FUSIONHUD_CompassPoint;
typedef struct FUSIONHUD_CompassPointSink {
    void* host;
    void (*add)(void* host, const FUSIONHUD_CompassPoint* point);
} FUSIONHUD_CompassPointSink;

/* A hint a provider adds to the activate rollover (FUSIONHUD_Provider::rolloverHints), after FO4's own: `key` the keycap
   text ("R"), `label` the action ("Collect"). `progress` < 0: a tap; 0..1: a hold, drawn as the style's hold prompt
   and filled that far while the key is held. */
typedef struct FUSIONHUD_RolloverHint {
    uint32_t size;
    const char* key;
    const char* label;
    float progress;
} FUSIONHUD_RolloverHint;
typedef struct FUSIONHUD_RolloverHintSink {
    void* host;
    void (*add)(void* host, const FUSIONHUD_RolloverHint* hint);
} FUSIONHUD_RolloverHintSink;

/* A tab a provider adds to the Pip-Boy STAT page, after EFFECTS (Collections, Pets). `id` is unique among the provider's
   tabs; `label` is the tab's text as shown. The host draws a list on the left, the selected row's detail lines on the
   right and the hints under them, in the Pip-Boy's own look.
   `page` FUSIONHUD_PIPBOY_TAB_INV puts the tab on the ITEM page after WEAPONS (Magic), drawn as an inventory tab: its rows
   are rows of the inventory list (icon, equip marks, sort, search), the selected row's lines fill the item card and its
   hints join the Pip-Boy's hint bar. Where the ITEM page has no Fusion HUD tabs it stays a STAT tab. */
enum { FUSIONHUD_PIPBOY_TAB_STAT = 0, FUSIONHUD_PIPBOY_TAB_INV = 1 };
typedef struct FUSIONHUD_PipboyTab {
    uint32_t size;
    const char* id;
    const char* label;
    int32_t page;
} FUSIONHUD_PipboyTab;
typedef struct FUSIONHUD_PipboyTabListSink {
    void* host;
    void (*add)(void* host, const FUSIONHUD_PipboyTab* tab);
} FUSIONHUD_PipboyTabListSink;

/* A row of a provider tab's list. `id` is the provider's and stable between calls: the cursor follows it. `indent` steps it
   right; `header` makes it a group row (accept sends "toggle" instead of "accept"). On an ITEM tab, `equipped` marks the
   row as an equipped item does (FUSIONHUD_PIPBOY_ROW_RIGHT: the equipped box, FUSIONHUD_PIPBOY_ROW_LEFT: the left hand's
   mark), `icon` names its icon ("spell") and `model` is the form ID of the object whose model turns in the item preview
   (a spell's tome; 0 none). */
enum { FUSIONHUD_PIPBOY_ROW_LEFT = 1u, FUSIONHUD_PIPBOY_ROW_RIGHT = 2u };
typedef struct FUSIONHUD_PipboyTabRow {
    uint32_t size;
    uint32_t id;
    const char* text;
    int32_t indent;
    int32_t header;
    uint32_t equipped;
    const char* icon;
    uint32_t model;
} FUSIONHUD_PipboyTabRow;
/* A detail line of the selected row: wrapped text, and a meter under it while `meter` >= 0 (0..1) with a tick at `marker`
   (0..1, < 0 none). On an ITEM tab a line with a `value` is a stat row of the item card (`text` its label), one without is
   the card's description; meters are not drawn there. A STAT tab shows the value after the text. */
typedef struct FUSIONHUD_PipboyTabLine {
    uint32_t size;
    const char* text;
    float meter, marker;
    const char* value;
} FUSIONHUD_PipboyTabLine;
/* A hint under the tab: `key` / `gamepad` the keycaps shown, `label` its text. Its key sends `action` to pipboyTabAction
   with the selected row: `keyCode` a keyboard key code (Windows virtual key, 69 = E), `padCode` a BS_BUTTON_CODE (0 none). */
typedef struct FUSIONHUD_PipboyTabHint {
    uint32_t size;
    const char* action;
    const char* key;
    const char* gamepad;
    const char* label;
    uint32_t keyCode, padCode;
    int32_t enabled;
} FUSIONHUD_PipboyTabHint;
typedef struct FUSIONHUD_PipboyTabSink {
    void* host;
    void (*row)(void* host, const FUSIONHUD_PipboyTabRow* row);
    void (*line)(void* host, const FUSIONHUD_PipboyTabLine* line);
    void (*hint)(void* host, const FUSIONHUD_PipboyTabHint* hint);
} FUSIONHUD_PipboyTabSink;

/* An exchange window (FUSIONHUD_Api::exchangeShow): a trade in the provider's own currency, drawn as Fusion HUD's trade
   window. Selling, the player's rows move from the left into the machine's basket on the right; buying, the vendor's
   rows on the right move into the player's purchases on the left. Each row is one line both sides list: the source
   side shows count - selected, the other side selected. */
enum {
    FUSIONHUD_EXCHANGE_ALL = 0, /* a row's category never names it: < 0 picks from `object`, else one of the rest */
    FUSIONHUD_EXCHANGE_WEAPONS = 1,
    FUSIONHUD_EXCHANGE_APPAREL = 2,
    FUSIONHUD_EXCHANGE_AID = 3,
    FUSIONHUD_EXCHANGE_MISC = 4,
    FUSIONHUD_EXCHANGE_JUNK = 5,
    FUSIONHUD_EXCHANGE_MODS = 6,
    FUSIONHUD_EXCHANGE_AMMO = 7
};
typedef struct FUSIONHUD_ExchangeRow {
    uint32_t size;
    const char* name;
    const void* object;  /* RE::TESBoundObject*: icon and card; NULL draws a type glyph */
    const void* extra;   /* RE::ExtraDataList* or NULL */
    const void* preview; /* RE::TESBoundObject* whose 3D model shows while the row is focused; NULL none */
    int32_t category;    /* FUSIONHUD_EXCHANGE_*; < 0 from `object` */
    uint32_t count, selected, price, stars;
    float weight;        /* < 0 unknown */
    int32_t countKnown;  /* 0: a vendor row without a stock count (always listed, no QTY) */
} FUSIONHUD_ExchangeRow;
typedef struct FUSIONHUD_ExchangeFrame {
    uint32_t size;
    uint64_t revision;     /* echoed with every action, so the provider can refuse one against an older frame */
    int32_t buying;        /* 1: the rows are the vendor's (right); 0: the player's (left) */
    int32_t finiteStock;   /* buying: a row can't be chosen past its count */
    int32_t busy;          /* a trade is running: only close is sent */
    uint32_t balance;      /* the player's currency */
    uint32_t balanceCap;   /* selling: the balance may not pass it (0 none) */
    const char* currency;  /* icon key, e.g. "currency.scrip" */
    const char* title;     /* corner plate */
    const char* playerTitle, *otherTitle; /* the panels' headers */
    const char* help;      /* detail shown while nothing is focused */
    const char* notice;    /* line under the detail */
    const char* warning;   /* the accept confirmation's warning line; NULL none */
    uint32_t rowCount;
    const FUSIONHUD_ExchangeRow* rows;
} FUSIONHUD_ExchangeFrame;

/* A repair window (FUSIONHUD_Api::repairShow): the player's damaged gear in the Fallout 3 / New Vegas list-and-description
   layout, each row with its condition bar. Fusion HUD draws it and sends the pick back; the provider does the repair.
   With `confirm` set the frame is instead the 76 style's repair confirm ([Workbench] bConfirmPanel): the
   item's condition now and after the selected way to repair it, the ways (rows, each with its FUSIONHUD_RepairWay) with
   their component costs in have / need colours, and the "REPAIR KIT (n)" hint (T / Y) when `kitCount` >= 0. */
typedef struct FUSIONHUD_RepairCost {
    uint32_t size;
    const char* name;   /* "Steel" */
    uint32_t need;
    uint32_t have;      /* what the player holds; 0xFFFFFFFF: not counted ("Steel (3)") */
} FUSIONHUD_RepairCost;
/* A confirm frame's row as a way to repair the item (`ways[i]` goes with `rows[i]`; rows keep their layout so older
   providers' row arrays still read). */
typedef struct FUSIONHUD_RepairWay {
    uint32_t size;
    float after;        /* the item's condition after this repair, 0..2 */
    uint32_t costCount;
    const FUSIONHUD_RepairCost* costs;
} FUSIONHUD_RepairWay;
typedef struct FUSIONHUD_RepairRow {
    uint32_t size;
    const char* name;
    float condition;     /* 0..2 of maximum, drawn as a bar and (without `value`) a percentage; above 1 is overcharged;
                            < 0: no bar, for a row that is not an item (a repair kit) */
    int32_t repairable;  /* 0: drawn dimmed, and accepting it does nothing */
    const char* value;   /* text for the right-hand column instead of the percentage; NULL or empty: the percentage */
} FUSIONHUD_RepairRow;
typedef struct FUSIONHUD_RepairStat {
    uint32_t size;
    const char *label, *before, *after;
    uint32_t resistanceType; /* 1..6 resistance, 101..106 damage of the same type, 0 for text */
    int32_t isValue;
} FUSIONHUD_RepairStat;
typedef struct FUSIONHUD_RepairOffer {
    uint32_t size;
    float after, threshold;
    const char* balance; /* localized balance or shortage after paying rows[i].value */
    const void* object; /* optional TESBoundObject and ExtraDataList for the 3D preview */
    const void* extra;
    const char* effect;
    int32_t insufficient;
    uint32_t statCount;
    const FUSIONHUD_RepairStat* stats;
    const char* price;
    uint32_t count;
    int32_t equipped;
    uint32_t stackIndex;
} FUSIONHUD_RepairOffer;
typedef struct FUSIONHUD_RepairFrame {
    uint32_t size;
    uint64_t revision;    /* echoed with every action, so the provider can refuse one against an older frame */
    const char* title;    /* confirm: the question, "REPAIR 10MM PISTOL" */
    const char* help;     /* detail shown while no row is focused (an empty list) */
    const char* notice;   /* the line in the status box: the last result, or what repairs the item */
    uint32_t rowCount;
    const FUSIONHUD_RepairRow* rows;
    int32_t confirm;      /* 1: the 76 style's repair confirm for one item; its rows are the ways to repair it */
    float before;         /* confirm: the item's condition now, 0..2 */
    int32_t kitCount;     /* confirm: the player's repair kits, shown as the "REPAIR KIT (n)" hint, which sends "kit";
                             < 0 hides the hint */
    const FUSIONHUD_RepairWay* ways;  /* confirm: `rowCount` entries, one per row; NULL: no costs, after = 100 % */
    float conditionThreshold; /* optional fraction in (0,1), shared by before and after */
    const FUSIONHUD_RepairOffer* offers; /* optional rowCount entries for service lists, ignored for confirm */
    const char* beforeLabel;
    const char* afterLabel;
    const char* currencyIcon;
    const char* costLabel;
    const char *serviceLabel, *vendorName, *capsAmount;
    const char *serviceSkill, *repairAllLabel;
    /* Non-null allPattern enables checkout. Supply offers for each row with object,
       extra, stackIndex and decimal price. Handle "refresh" by publishing a new frame. */
    const char *onlyDamaged, *showFull, *allPattern;
    /* Optional localized text next to the vendor name. Percent sign follows the
       price: negative is a discount, positive a surcharge, zero neutral. */
    const char* adjustmentLabel;
    int32_t adjustmentPercent;
    /* Nonempty localized hint opts into repairAction("barter") after discard confirmation.
       The provider closes its window and opens barter for its own vendor. */
    const char* barterLabel;
    /* Optional confirm-panel action. A nonempty label enables repairAction("alternate") without closing. */
    const char* alternateLabel;
} FUSIONHUD_RepairFrame;

/* ---- Inspect card (UI thread: ExamineMenu's frame) ---- */

/* Optional inspectItem output for inspect, workbench, container and barter cards. Each provider
   may submit one localized row, in provider order. The host copies all strings during add.
   Check FUSIONHUD_HAS on requirementSink and the tag before dereferencing it. If unavailable
   or add returns zero, the provider may supply an ordinary effect instead. */
#define FUSIONHUD_REQUIREMENT_ROWS_V1 UINT64_C(0x4655484452455101)
typedef struct FUSIONHUD_RequirementCell {
    uint32_t size;
    const char* text;         /* Required fallback, e.g. "Strength 6". */
    const char* value;        /* Compact value beside the icon, e.g. "6". */
    const char* icon;         /* Optional HUD key, e.g. "fhg:fist". */
    int32_t unmet;            /* Nonzero uses the negative colour. */
    const char* fallbackIcon; /* Optional second key if icon has no runs. */
} FUSIONHUD_RequirementCell;
typedef struct FUSIONHUD_RequirementSink {
    void* host;
    int32_t (*add)(void* host, const char* label, const FUSIONHUD_RequirementCell* first,
                   const FUSIONHUD_RequirementCell* second);  /* second may be NULL */
} FUSIONHUD_RequirementSink;

/* The item on Fusion HUD's inspect / workbench card. `menu` is RE::ExamineMenu*, `object` its current
   RE::TESBoundObject*, `extra` the inventory stack's RE::ExtraDataList* (NULL for none). `workbench` != 0: the
   workbench stats card, which previews the menu's current mod set. The transfer window's card (`transfer` != 0) has
   no menu: `owner` is the RE::TESObjectREFR* holding the stack and `stackIndex` its index in the owner's item. */
typedef struct FUSIONHUD_InspectSubject {
    uint32_t size;
    const void* menu;
    const void* object;
    const void* extra;
    int32_t workbench;
    const void* owner;
    uint32_t stackIndex;
    int32_t transfer;
    int32_t workbenchHints; /* != 0: this host draws hints with FUSIONHUD_InspectHint::workbench set; an older one has no field */
    uint64_t requirementTag;
    const FUSIONHUD_RequirementSink* requirementSink; /* borrowed during inspectItem only */
    const void* previewInstance; /* Borrowed RE::TBO_InstanceData* during inspectItem for weapon mod previews, otherwise NULL. */
} FUSIONHUD_InspectSubject;

/* An effect line over the card (legendary effects). Lines sort by stars, keeping provider order within a tier. A
   CURRENT MODS entry named exactly `name` (and only one) gets the line's stars. */
typedef struct FUSIONHUD_InspectEffect {
    uint32_t size;
    const char* name;
    const char* text;
    int32_t stars;
} FUSIONHUD_InspectEffect;
typedef struct FUSIONHUD_InspectEffectSink {
    void* host;
    void (*add)(void* host, const FUSIONHUD_InspectEffect* effect);
} FUSIONHUD_InspectEffectSink;

/* What the card shows beyond vanilla data. `stars` 0..5 legendary rank; `condition` 0..2 the CND meter (above 1 is
   overcharged), < 0 none; `setItem` / `setActive` a set piece and its set bonus; `chargeScale` multiplies a charging
   weapon's minPowerPerShot into its Charge Bonus row (unclaimed: 1). */
enum {
    FUSIONHUD_INSPECT_STARS = 1u, FUSIONHUD_INSPECT_CONDITION = 2u, FUSIONHUD_INSPECT_SET = 4u, FUSIONHUD_INSPECT_CHARGE_SCALE = 8u,
    FUSIONHUD_INSPECT_UNIQUE = 16u
};
typedef struct FUSIONHUD_InspectItem {
    uint32_t size, set;
    int32_t stars;
    float condition;
    int32_t setItem, setActive;
    float chargeScale;
    int32_t unique; /* != 0 shows the unique gem after the name and stars */
    float conditionThreshold; /* part of INSPECT_CONDITION, zero disables the marker */
} FUSIONHUD_InspectItem;

/* A hint on the Inspect card, drawn before the stock Exit hint. `key` is the keycap text, `gamepad` a BSButtonHintData
   name ("Xenon_Y", "Xenon_L3"), `label` text or a $ translation key. The host calls inspectHint(id) on a click.
   At a workbench (the subject's `workbench`) only hints with `workbench` != 0 are drawn, after the game's own in the hint
   bar. Keys the benches leave free: K, and RB ("Xenon_R1") on a pad; at the weapon, armor and recipe benches also the
   triggers ("Xenon_L2", "Xenon_R2").
   `keyboard` is a Windows virtual key code: the host then reads that key and the `gamepad` button itself and calls
   inspectHint(id), but not while the player types or under another window. 0, as in a shorter struct: the provider reads its
   own. Who gets a key or button that several want: as for FUSIONHUD_HOTKEY_KEYBOARD. */
typedef struct FUSIONHUD_InspectHint {
    uint32_t size;
    const char* id;
    const char* key;
    const char* gamepad;
    const char* label;
    int32_t enabled;
    int32_t workbench;
    uint32_t keyboard;
} FUSIONHUD_InspectHint;
typedef struct FUSIONHUD_InspectHintSink {
    void* host;
    void (*add)(void* host, const FUSIONHUD_InspectHint* hint);
} FUSIONHUD_InspectHintSink;

/* `hide` takes the card off screen for now (the provider's own dialog shows over Inspect). */
enum { FUSIONHUD_INSPECT_HIDE = 1u };
/* Optional inventory-level workbench mode. Rows are copied before the next provider.
   Primary and secondary replace the stock Activate and Rename actions. */
typedef struct FUSIONHUD_BenchMode {
    uint32_t size;
    const char *corner, *header, *primary, *secondary;
    int32_t primaryEnabled, secondaryEnabled;
    uint32_t count;
    const FUSIONHUD_RepairCost* costs;
    const int32_t* tagged;
} FUSIONHUD_BenchMode;

typedef struct FUSIONHUD_InspectFrame {
    uint32_t size, set;
    int32_t hide;
    const FUSIONHUD_BenchMode* bench;
} FUSIONHUD_InspectFrame;

/* ---- Item lists (Pip-Boy inventory, transfer window, quick loot, workbench; main thread) ---- */

/* Which list a row is in. WORLD is the item under the crosshair (the hover card): `owner` is that reference, `extra` its
   extra list, no container. */
enum {
    FUSIONHUD_LIST_PIPBOY = 0, FUSIONHUD_LIST_TRANSFER = 1, FUSIONHUD_LIST_QUICK_LOOT = 2, FUSIONHUD_LIST_WORKBENCH = 3,
    FUSIONHUD_LIST_WORLD = 4
};

/* One stack in a list: `object` RE::TESBoundObject*, `extra` RE::ExtraDataList* (NULL for none), `owner` the
   RE::TESObjectREFR* holding it, `stackIndex` its index in the owner's item, `inContainer` != 0 for the container or
   vendor's side of the transfer window (and every quick-loot row). `container` is the transfer window's container or
   vendor, or the quick-loot target (RE::TESObjectREFR*, NULL elsewhere). */
typedef struct FUSIONHUD_ItemSubject {
    uint32_t size;
    const void* object;
    const void* extra;
    const void* owner;
    const void* container;
    uint32_t stackIndex;
    int32_t inContainer;
    int32_t list;
} FUSIONHUD_ItemSubject;

/* What a provider adds to a row. `levelLocked` greys the row (the player is below the item's level). `freshness` 0..1
   a meter on the row (spoilage), < 0 none. `icon` a fixed fusionui icon key ("currency.caps"); `art` a key for icon()
   (a rendered item icon). `weight` the weight of one item as the provider shows it. `previewSize` caps the transfer
   window's 3D preview (fraction of the screen). `condition` 0..2 a CND meter (quick loot, the hover card, the Pip-Boy
   ITEM card, which shows `freshness` when no condition is claimed), < 0 none. `stars` 0..5 the legendary rank.
   `unique` != 0 the unique gem after the name and stars. Item locks are Fusion HUD's own (the host API's itemLocked). */
enum {
    FUSIONHUD_ITEM_LEVEL_LOCKED = 1u, FUSIONHUD_ITEM_FRESHNESS = 2u, FUSIONHUD_ITEM_ICON = 4u, FUSIONHUD_ITEM_ART = 8u,
    FUSIONHUD_ITEM_WEIGHT = 16u, FUSIONHUD_ITEM_PREVIEW_SIZE = 32u, FUSIONHUD_ITEM_CONDITION = 64u, FUSIONHUD_ITEM_STARS = 128u,
    FUSIONHUD_ITEM_UNIQUE = 256u
};
typedef struct FUSIONHUD_ItemRow {
    uint32_t size, set;
    int32_t levelLocked;
    float freshness;
    const char* icon;
    const char* art;
    float weight;
    float previewSize;
    float condition;
    int32_t stars;
    int32_t unique;
    uint32_t reservedV1; /* original tail padding */
    float conditionThreshold; /* optional, claimed with condition */
    /* Optional, claimed with condition: the Pip-Boy ITEM card's CND bar, 40..160 wide and 14..30 tall. 0 keeps 80 x 18. */
    float conditionBarWidth, conditionBarHeight;
} FUSIONHUD_ItemRow;

/* [ItemLists] in FusionHUD.toml (and each list's own switch): the list tools' switches (host API listOptions). `sort` 0 game, 1 name, 2 unit
   weight, 3 unit value, 4 value / weight, 5 count, 6 stack weight, 7 damage, 8 DPS, 9 armor, 10 fire rate, 11 range,
   12 accuracy, 13 health, 14 radiation. */
typedef struct FUSIONHUD_ListOptions {
    uint32_t size;
    int32_t enabled, columns, icons, iconColors, search;
    int32_t pipboy, container, trade, quickLoot;
    int32_t sort, descending, remember;
} FUSIONHUD_ListOptions;

/* ---- Workshop menu (UI thread: WorkshopMenu's AdvanceMovie) ---- */

/* What the workshop menu shows now. `workshop` is the RE::TESObjectREFR* being built at. In Build, `recipe` /
   `object` / `node` are the selected engine recipe (RE::BGSConstructibleObject*, the RE::TESForm* it places,
   RE::Workshop::WorkshopMenuNode*), NULL on a provider tile without a recipe. `category` / `tile` are the open
   provider category and its selected tile (provider ids), NULL in the engine tree. In Modify, `target` is the
   RE::TESObjectREFR* in view (NULL none), `holding` it is grabbed, `wire` a wire is being strung. `buildable` is the
   host's own verdict on the selected recipe (materials, perks, budget). `unbuildable` is the object whose ghost shows
   failing while a provider claims FUSIONHUD_WORKSHOP_UNBUILDABLE_GHOST (NULL none). `gamepad` the last input came
   from a gamepad. */
typedef struct FUSIONHUD_WorkshopState {
    uint32_t size;
    const void* workshop;
    int32_t modify;
    const char* category;
    const char* tile;
    const void* recipe;
    const void* object;
    const void* node;
    const void* target;
    int32_t holding, wire;
    int32_t buildable;
    const void* unbuildable;
    int32_t gamepad;
} FUSIONHUD_WorkshopState;

/* An engine-tree category (`node` RE::Workshop::WorkshopMenuNode*, `keyword` its RE::BGSKeyword* filter, NULL for
   none): its name, a fusionui icon key ("camp.category.power"), or `hide` to leave it out with everything under it. */
enum { FUSIONHUD_WORKSHOP_CATEGORY_LABEL = 1u, FUSIONHUD_WORKSHOP_CATEGORY_ICON = 2u, FUSIONHUD_WORKSHOP_CATEGORY_HIDE = 4u };
typedef struct FUSIONHUD_WorkshopCategory {
    uint32_t size, set;
    const char* label;
    const char* icon;
    int32_t hide;
} FUSIONHUD_WorkshopCategory;

/* An engine recipe's tile. `thumbnail` is a texture path the engine streams ("textures\\interface\\x.dds", archives
   included); `thumbnailFile` a DDS file on disk, read when `thumbnail` gives nothing. `learned` 0 shows the tile
   locked and drives the Known / Unlockable filters (unclaimed: learned). Recipes with the same `variantGroup` (any
   stable pointer, e.g. the group's form) in the same folder share one tile with a variant grid, titled
   `variantGroupName` (NULL: the first recipe's label); unclaimed, a form-list recipe groups by its list. `hide` leaves
   the recipe out. */
enum {
    FUSIONHUD_WORKSHOP_RECIPE_LABEL = 1u, FUSIONHUD_WORKSHOP_RECIPE_THUMBNAIL = 2u, FUSIONHUD_WORKSHOP_RECIPE_THUMBNAIL_FILE = 4u,
    FUSIONHUD_WORKSHOP_RECIPE_LEARNED = 8u, FUSIONHUD_WORKSHOP_RECIPE_VARIANT_GROUP = 16u, FUSIONHUD_WORKSHOP_RECIPE_HIDE = 32u
};
typedef struct FUSIONHUD_WorkshopRecipe {
    uint32_t size, set;
    const char* label;
    const char* thumbnail;
    const char* thumbnailFile;
    int32_t learned;
    const void* variantGroup;
    int32_t hide;
    const char* variantGroupName;
} FUSIONHUD_WorkshopRecipe;

/* A category the provider adds (Blueprints, Recent, Modify's Lock / Wallpapers / Replace). `id` is the provider's,
   unique among its categories. `modify` lists it in Modify instead of Build; `first` puts it ahead of the engine's
   categories (Build) or right after Edit (Modify). `enabled` 0 greys it. */
typedef struct FUSIONHUD_WorkshopProviderCategory {
    uint32_t size;
    const char* id;
    const char* label;
    const char* icon;
    int32_t modify;
    int32_t first;
    int32_t enabled;
} FUSIONHUD_WorkshopProviderCategory;
typedef struct FUSIONHUD_WorkshopCategorySink {
    void* host;
    void (*add)(void* host, const FUSIONHUD_WorkshopProviderCategory* category);
} FUSIONHUD_WorkshopCategorySink;

/* A tile of a provider category. `state`: FUSIONHUD_WORKSHOP_TILE_*. A tile with a `recipe` (RE::BGSConstructibleObject*
   in the workshop's tree) is an engine recipe: the host selects, describes and builds it as its own. Otherwise the
   provider acts on it: `action` names the accept hint ("Lock", "Apply"; NULL "Select"), `preview` is an
   RE::TESBoundObject* for the 3D preview (NULL none). `selected` != 0 moves the cursor onto it when the list changes. */
enum {
    FUSIONHUD_WORKSHOP_TILE_BUILDABLE = 0, FUSIONHUD_WORKSHOP_TILE_MISSING_MATERIALS = 1, FUSIONHUD_WORKSHOP_TILE_UNAVAILABLE = 2,
    FUSIONHUD_WORKSHOP_TILE_LOCKED = 3
};
typedef struct FUSIONHUD_WorkshopTile {
    uint32_t size;
    const char* id;
    const char* label;
    const char* thumbnail;
    const char* thumbnailFile;
    int32_t state;
    const void* recipe;
    const void* preview;
    const char* action;
    int32_t selected;
} FUSIONHUD_WorkshopTile;
typedef struct FUSIONHUD_WorkshopTileSink {
    void* host;
    void (*add)(void* host, const FUSIONHUD_WorkshopTile* tile);
} FUSIONHUD_WorkshopTileSink;

/* The item card. NAME / BANNER ("--RESERVED--") / DESCRIPTION / BUILT (text, "3") / STORED override the host's.
   Rows from the sink go to `section` 0 Build Requirements, 1 Input Requirements, 2 Produces, after the host's;
   `requirements` != 0 makes the provider's section-0 rows replace the host's (a blueprint's summed costs). */
enum {
    FUSIONHUD_WORKSHOP_CARD_NAME = 1u, FUSIONHUD_WORKSHOP_CARD_BANNER = 2u, FUSIONHUD_WORKSHOP_CARD_DESCRIPTION = 4u,
    FUSIONHUD_WORKSHOP_CARD_BUILT = 8u, FUSIONHUD_WORKSHOP_CARD_STORED = 16u, FUSIONHUD_WORKSHOP_CARD_REQUIREMENTS = 32u
};
typedef struct FUSIONHUD_WorkshopCard {
    uint32_t size, set;
    const char* name;
    const char* banner;
    const char* description;
    const char* built;
    int32_t stored;
    int32_t requirements;
} FUSIONHUD_WorkshopCard;
typedef struct FUSIONHUD_WorkshopRow {
    uint32_t size;
    int32_t section;
    const char* icon;  /* fusionui icon key before the label, NULL none */
    const char* label;
    const char* value;  /* "12/4", "3"; NULL none */
    int32_t missing;    /* red */
} FUSIONHUD_WorkshopRow;
typedef struct FUSIONHUD_WorkshopRowSink {
    void* host;
    void (*add)(void* host, const FUSIONHUD_WorkshopRow* row);
} FUSIONHUD_WorkshopRowSink;

/* A hint on the workshop menu's bar. The host draws it and calls workshopAction(HINT, id) when a key comes up whose
   workshop user event is `event` ("Accept", "Cancel", "XButton", "YButton" (SPACE / pad Y), "RShoulder", ...) or whose
   keyboard scan code is `keyboard` (0 none). A matching enabled hint takes the key before the host's own use of it.
   `key` is the keycap text (NULL: the host names the key mapped to `event`); `gamepad` a pad button name ("A", "B",
   "X", "Y", "LB", "RB", "LT", "RT", "LS", "RS", "Back"). */
typedef struct FUSIONHUD_WorkshopHint {
    uint32_t size;
    const char* id;
    const char* event;
    uint32_t keyboard;
    const char* key;
    const char* gamepad;
    const char* label;
    int32_t enabled;
} FUSIONHUD_WorkshopHint;
typedef struct FUSIONHUD_WorkshopHintSink {
    void* host;
    void (*add)(void* host, const FUSIONHUD_WorkshopHint* hint);
} FUSIONHUD_WorkshopHintSink;

/* The menu's frame. BUDGET: the bar's `budget` and `budgetStored` (0..1). BLUEPRINT_BUDGET: `blueprintBudget` (0..1)
   replaces the bar while a blueprint is placed, < 0 none. MESSAGE: a line under the budget. BLOCKER: the selected
   recipe can't be built now; the text shows as the message and Build greys. HIDE takes the menu off screen (the
   provider's own UI is up). PASS_INPUT: the menu reads no keys (a free camera owns them); `helpTop` / `helpBottom`
   show under the hints (a fusionui/PadText.h token in them draws its pad glyph) and `cameraDot` marks the camera.
   HOST_HINTS: `hostHints` 0 drops the host's hints but the Build / Modify switch. LIST: a pick list over the menu (`listTitle`, `listRows`); the host moves its cursor and
   reports LIST_ACCEPT (the row) or LIST_CANCEL to the provider that claimed it. UNBUILDABLE_GHOST: a recipe the player
   can't build still gets its placement ghost (materials waived while it is made); the provider fails its placement
   itself (FUSIONHUD_WorkshopState.unbuildable). */
enum {
    FUSIONHUD_WORKSHOP_BUDGET = 1u, FUSIONHUD_WORKSHOP_BLUEPRINT_BUDGET = 2u, FUSIONHUD_WORKSHOP_MESSAGE = 4u,
    FUSIONHUD_WORKSHOP_BLOCKER = 8u, FUSIONHUD_WORKSHOP_HIDE = 16u, FUSIONHUD_WORKSHOP_PASS_INPUT = 32u,
    FUSIONHUD_WORKSHOP_HOST_HINTS = 64u, FUSIONHUD_WORKSHOP_LIST = 128u, FUSIONHUD_WORKSHOP_UNBUILDABLE_GHOST = 256u
};
typedef struct FUSIONHUD_WorkshopFrame {
    uint32_t size, set;
    float budget, budgetStored;
    float blueprintBudget;
    const char* message;
    const char* blocker;
    int32_t hide;
    int32_t passInput;
    const char* helpTop;
    const char* helpBottom;
    int32_t cameraDot;
    int32_t hostHints;
    const char* listTitle;
    uint32_t listCount;
    const char* const* listRows;
    int32_t unbuildableGhost;
} FUSIONHUD_WorkshopFrame;

/* workshopAction's `action`. OPEN / CLOSE: a menu session starts or ends (every provider). CATEGORY: one of the
   provider's categories opened (`id`). SELECT / ACTIVATE: the cursor moved onto / accept on one of its tiles (`id`).
   HINT: one of its hints (`id`). LIST_ACCEPT (`value` the row) / LIST_CANCEL: its pick list. PLACED: the host built the
   selected recipe (every provider). */
enum {
    FUSIONHUD_WORKSHOP_OPEN = 1, FUSIONHUD_WORKSHOP_CLOSE = 2, FUSIONHUD_WORKSHOP_CATEGORY = 3, FUSIONHUD_WORKSHOP_SELECT = 4,
    FUSIONHUD_WORKSHOP_ACTIVATE = 5, FUSIONHUD_WORKSHOP_HINT = 6, FUSIONHUD_WORKSHOP_LIST_ACCEPT = 7,
    FUSIONHUD_WORKSHOP_LIST_CANCEL = 8, FUSIONHUD_WORKSHOP_PLACED = 9
};

/* ---- Death screen (game thread, F4SE task about every 100 ms) ---- */

/* A provider's own death flow (a respawn). `sequence` != 0 claims the screen for that death; 0 leaves it to the
   host, which shows vanilla Fallout 4's "YOU DIED" while the player is dead and lets the engine reload as usual.
   `seconds` > 0 shows `title` (NULL "RESPAWN") over the countdown; 0 shows the `hint` (NULL "Respawn") and the
   respawn keys (Space, E, Enter, pad A) call deathAction with the sequence. */
typedef struct FUSIONHUD_DeathFrame {
    uint32_t size;
    uint32_t sequence;
    const char* title;
    int32_t seconds;
    const char* hint;
} FUSIONHUD_DeathFrame;

/* ---- Main and pause menus (main thread, when MainMenu loads its movie) ---- */

/* A picture beside a large title-menu row while it is selected (Vault Boy art). `label` names the row's picture:
   "play", "character", "store", "friends" or "challenges". `path` is a PNG under Data; x / y / width / height its box in
   stage units from the row's label left edge and banner top. An animated sheet holds `frames` cells, `columns` across,
   row by row, played at `fps` from the row's selection; `loop` 0 holds the last frame. */
typedef struct FUSIONHUD_MenuArt {
    uint32_t size;
    const char* label;
    const char* path;
    float x, y, width, height;
    int32_t frames, columns;
    float fps;
    int32_t loop;
} FUSIONHUD_MenuArt;
typedef struct FUSIONHUD_MenuArtSink {
    void* host;
    void (*add)(void* host, const FUSIONHUD_MenuArt* art);
} FUSIONHUD_MenuArtSink;

/* The title menu's background. MUSIC: `music` (a .xwm under Data) replaces the stock theme, `musicVolume` 0..1 (0
   mutes it), `musicFadeMs` its fade (< 0 keeps the game's). VIDEO: `video` (a .bk2 under Data) replaces
   MainMenuLoop.bk2; the host opens it through bink2w64's BinkOpen, so a provider that hooks BinkOpen can play it on its
   own Bink runtime. A file that does not open leaves the stock one. */
enum { FUSIONHUD_MENU_MUSIC = 1u, FUSIONHUD_MENU_VIDEO = 2u };
typedef struct FUSIONHUD_MenuMedia {
    uint32_t size, set;
    const char* music;
    float musicVolume;
    int32_t musicFadeMs;
    const char* video;
} FUSIONHUD_MenuMedia;

/* ---- Load screen (LoadingMenu's advance thread, once the game has picked its screen) ---- */

/* A full-screen backdrop under the native load screen (a photo): `rgba` is `width` x `height` 8-bit RGBA rows, copied
   before the call returns. `hideModel` non-zero skips the engine's 3D load-screen model behind it.
   `location` (in) is the RE::BGSLocation* the load goes into, as the game's own screen conditions read it
   (LoadingMenu::loadLocation); NULL when the load names none. `text` (out, UTF-8, copied before the call returns)
   replaces the game's tip under the backdrop; NULL keeps it. Check `size` before reading or writing either. */
typedef struct FUSIONHUD_LoadScreen {
    uint32_t size;
    const uint8_t* rgba;
    uint32_t width, height;
    int32_t hideModel;
    const void* location;
    const char* text;
} FUSIONHUD_LoadScreen;

/* ---- Favorites (main thread: an F4SE task while the favorites wheel or cross is open) ---- */

/* A favorited stack of the player's: `object` RE::TESBoundObject*, `extra` RE::ExtraDataList* (NULL for none),
   `stackIndex` its index in the player's item, `slot` its quickkey 0..11. */
typedef struct FUSIONHUD_FavoritesSubject {
    uint32_t size;
    const void* object;
    const void* extra;
    uint32_t stackIndex;
    int32_t slot;
} FUSIONHUD_FavoritesSubject;

/* What a provider adds to a slot. `condition` 0..2 the CND meter (above 1 is over-repaired), < 0 none; `art` a key for
   icon() (the item's rendered silhouette), drawn instead of its type icon. `leftHand` != 0: the wheel's Left Hand button
   acts on the slot (favoritesAction "leftHand"); check `size` before writing it, an older host passes a shorter struct. */
enum { FUSIONHUD_FAVORITES_CONDITION = 1u, FUSIONHUD_FAVORITES_ART = 2u, FUSIONHUD_FAVORITES_LEFT_HAND = 4u };
typedef struct FUSIONHUD_FavoritesSlot {
    uint32_t size, set;
    float condition;
    const char* art;
    int32_t leftHand;
    uint32_t reservedV1;
    float conditionThreshold;
} FUSIONHUD_FavoritesSlot;

/* ---- The provider ---- */

typedef struct FUSIONHUD_Provider {
    uint32_t size;
    const char* name;   /* unique; registering it again replaces the old entry */
    int32_t priority;   /* higher wins a field two providers claim */
    void* user;

    /* Sample thread, except `style`: any thread. */
    const char* (*style)(void* user);  /* the style "auto" follows: fo76, fo4, london, fnv, fo3, skyrim, starfield */
    void (*actor)(void* user, const void* actor, FUSIONHUD_Actor* out);
    void (*status)(void* user, FUSIONHUD_Status* out);
    void (*encounters)(void* user, FUSIONHUD_EncounterSink* sink);
    void (*quest)(void* user, const void* quest, FUSIONHUD_Quest* out);
    void (*objective)(void* user, const void* quest, uint32_t index, FUSIONHUD_Objective* out);
    void (*effect)(void* user, const void* effect, FUSIONHUD_Effect* out);
    void (*effectCards)(void* user, FUSIONHUD_EffectSink* sink);
    void (*weapon)(void* user, FUSIONHUD_Weapon* out);

    /* Any thread. */
    void (*icon)(void* user, const char* key, FUSIONHUD_Icon* out);
    void (*itemLabel)(void* user, const char* text, FUSIONHUD_ItemLabel* out);
    void (*markerArea)(void* user, uint32_t handle, int32_t iconType, FUSIONHUD_MarkerArea* out);

    /* UI thread. advance runs every HUD frame, shown or not, so queues keep their clocks. */
    void (*advance)(void* user, const FUSIONHUD_Tick* tick, FUSIONHUD_Overlays* out);
    void (*tracker)(void* user, FUSIONHUD_TrackerSink* sink);
    /* What the overlay drew recently: the frame (meters, compass) and the extras (toasts, world pieces). */
    void (*drawing)(void* user, int32_t frame, int32_t extras);
    /* HUDMenu's PreDisplay while the extras draw and no menu is open: offscreen rendering (portraits). */
    void (*preDisplay)(void* user);

    /* Render thread. */
    void (*team)(void* user, FUSIONHUD_TeamSink* sink);

    /* Pip-Boy, UI thread. */
    void (*pipboyQuest)(void* user, const void* quest, FUSIONHUD_PipboyQuest* out);
    void (*spellIcon)(void* user, const void* spell, FUSIONHUD_SpellIcon* out);
    void (*pipboyItem)(void* user, const void* object, FUSIONHUD_PipboyItem* out);
    void (*effectTimers)(void* user, FUSIONHUD_EffectTimerSink* sink);
    /* Every Pip-Boy frame: the hints this provider shows now. */
    void (*pipboyHotkeys)(void* user, FUSIONHUD_PipboyHotkeySink* sink);
    void (*pipboyHotkey)(void* user, const char* id);
    /* Any thread: a mesh (path under Meshes/) Quick-Boy draws instead of its own; it needs a "Screen:0" geometry the
       menu renders onto. NULL or "" keeps Fusion HUD's own screen. */
    const char* (*quickBoyScreen)(void* user);

    /* Inspect card, UI thread. inspectItem runs while the card settles after the item, its mods or the frame's hide
       change; inspectFrame runs every ExamineMenu frame, in Inspect and at a workbench (FUSIONHUD_InspectHint::workbench). */
    void (*inspectItem)(void* user, const FUSIONHUD_InspectSubject* subject, FUSIONHUD_InspectItem* out,
                        FUSIONHUD_InspectEffectSink* effects);
    void (*inspectFrame)(void* user, const FUSIONHUD_InspectSubject* subject, FUSIONHUD_InspectFrame* out,
                         FUSIONHUD_InspectHintSink* hints);
    void (*inspectHint)(void* user, const char* id);

    /* Item lists, main thread. itemRow runs for each row a list shows (Pip-Boy inventory, transfer window, quick loot,
       workbench) when the list changes, and a few times a second in the transfer window: keep it cheap. For the world
       item under the crosshair (list WORLD) it runs on the UI thread, once each time the pick changes. */
    void (*itemRow)(void* user, const FUSIONHUD_ItemSubject* subject, FUSIONHUD_ItemRow* out);
    /* Reserved (locks are Fusion HUD's now): keeps the later fields' offsets. Leave it NULL. */
    void* retired0;

    /* Workshop menu, UI thread, while Fusion HUD's menu stands in for WorkshopMenu. workshopCategory runs for each
       engine category and workshopRecipe for each recipe of the open folder, every refresh (a few times a second):
       keep them cheap. workshopTiles runs for the open category when it is the provider's. workshopCard and
       workshopFrame run every refresh. workshopAction returns non-zero when the provider handled it. */
    void (*workshopCategory)(void* user, const void* node, const void* keyword, FUSIONHUD_WorkshopCategory* out);
    void (*workshopRecipe)(void* user, const void* node, const void* recipe, const void* object, FUSIONHUD_WorkshopRecipe* out);
    void (*workshopCategories)(void* user, const FUSIONHUD_WorkshopState* state, FUSIONHUD_WorkshopCategorySink* sink);
    void (*workshopTiles)(void* user, const FUSIONHUD_WorkshopState* state, const char* category, FUSIONHUD_WorkshopTileSink* sink);
    void (*workshopCard)(void* user, const FUSIONHUD_WorkshopState* state, FUSIONHUD_WorkshopCard* out, FUSIONHUD_WorkshopRowSink* rows);
    void (*workshopFrame)(void* user, const FUSIONHUD_WorkshopState* state, FUSIONHUD_WorkshopFrame* out,
                          FUSIONHUD_WorkshopHintSink* hints);
    int32_t (*workshopAction)(void* user, const FUSIONHUD_WorkshopState* state, int32_t action, const char* id, uint32_t value);

    /* Death screen, game thread. deathFrame runs about every 100 ms; the first provider (priority order) that sets a
       sequence owns the screen. deathAction runs when the player presses the respawn key on that provider's frame. */
    void (*deathFrame)(void* user, FUSIONHUD_DeathFrame* out);
    void (*deathAction)(void* user, uint32_t sequence);

    /* Favorites, main thread, while Fusion HUD's favorites wheel or cross is open. favoritesSlot runs for each favorited
       stack when the wheel opens and after its slots change. favoritesTent(0) returns non-zero while the provider has a
       survival tent to place (the Tent hint shows); favoritesTent(1) places it once the wheel has closed. */
    void (*favoritesSlot)(void* user, const FUSIONHUD_FavoritesSubject* subject, FUSIONHUD_FavoritesSlot* out);
    int32_t (*favoritesTent)(void* user, int32_t place);

    /* Main and pause menus, main thread. menuMedia runs each time MainMenu loads its movie; the first title screen comes
       before kGameDataReady, so a provider that supplies it registers at kPostLoad. Rows of its own go into the pause
       menu through fusionui::pause::AddEntry (the stock list), which the host draws with the rest. */
    void (*menuMedia)(void* user, FUSIONHUD_MenuMedia* out, FUSIONHUD_MenuArtSink* art);

    /* Load screen, LoadingMenu's advance thread: runs once per load, at its first advance (after the game picked its
       screen for `location`), while the native load screen draws ([LoadScreen] bEnabled). The first provider (priority
       order) that sets pixels gives the backdrop and its `text`. */
    void (*loadScreen)(void* user, FUSIONHUD_LoadScreen* out);

    /* Sample thread: the magicka bar (FUSIONHUD_Magicka has the enable rule). */
    void (*magicka)(void* user, FUSIONHUD_Magicka* out);

    /* Pip-Boy, main thread: every inventory row the Pip-Boy builds (FUSIONHUD_PipboyRow). Keep it cheap. */
    void (*pipboyRow)(void* user, const FUSIONHUD_PipboyRow* row);

    /* Quick loot, main thread. Fusion HUD owns HUDQuickContainerDataModel's hooks; `model` is that model (layout in
       docs/PROVIDER_API.md) and `target` the RE::ObjectRefHandle* it is about to show. quickLootUpdate runs with
       `phase` 0 before each UpdateInventoryInterface (a provider may set the interface's entriesInvalid), 1 when the
       entries are about to be rebuilt and 2 once they were (a provider may add or merge entries); Fusion HUD sorts,
       filters and groups the keys after phase 2. quickLootTake runs when the player takes the selected row
       (`activate` != 0: from the activate key); return non-zero when the provider took it, through the host's
       quickLootTakeSelected. */
    void (*quickLootUpdate)(void* user, void* model, const void* target, int32_t phase);
    int32_t (*quickLootTake)(void* user, void* model, int32_t activate);

    /* Pip-Boy, UI thread: every Pip-Boy frame while its map page shows, the areas to draw (FUSIONHUD_MapArea). */
    void (*mapAreas)(void* user, FUSIONHUD_MapAreaSink* sink);

    /* Pip-Boy, UI thread: the provider's STAT and ITEM tabs (FUSIONHUD_PipboyTab), asked each time either page is built.
       pipboyTab fills one tab's rows, the detail lines of row `selected` (0 before any row is) and its hints, twice a
       second while it shows and after each action. pipboyTabAction: "select" (the cursor moved onto `row`), "toggle"
       (accept on a header row), "accept" (accept on another row), "hide" (the tab stopped showing) or a hint's action. */
    void (*pipboyTabs)(void* user, FUSIONHUD_PipboyTabListSink* sink);
    void (*pipboyTab)(void* user, const char* tab, uint32_t selected, FUSIONHUD_PipboyTabSink* sink);
    void (*pipboyTabAction)(void* user, const char* tab, const char* action, uint32_t row);

    /* Main thread: the player acted in the provider's exchange window (FUSIONHUD_Api::exchangeShow). `revision` is the
       frame's the press was made on. "add" / "addAll" (a source row, one or all left), "remove" / "removeAll" (a chosen
       row), "accept" (confirmed), "clear", "close" (the player left; the provider calls exchangeHide) and "closed" (the
       window went away without exchangeHide: another exchange, a load). The provider answers with exchangeShow. */
    void (*exchangeAction)(void* user, uint64_t revision, const char* action, uint32_t row);

    /* Main thread: a container's items are about to be listed (`container` RE::TESObjectREFR*), so a provider can add the
       items looting it hands out first. `opened` != 0: the player opened it (transfer menu) or looks at it (quick loot);
       0: area loot lists it as another nearby corpse. `corpse` is the dead RE::Actor* behind it (the actor, or the one an
       ash/goo pile stands for), NULL for anything else. */
    void (*lootContainer)(void* user, const void* container, const void* corpse, int32_t opened);

    /* Main thread: the heal hotkey ([Heal]) is about to use a healing item for `key` (a BS_BUTTON_CODE; keyboard codes are
       Windows VKs, D-pad Right on a gamepad). Non-zero keeps the press for the provider's own use (Tales while fishing). */
    int32_t (*healBlocked)(void* user, int32_t key);

    /* Workshop menu, UI thread: the recipe (RE::BGSConstructibleObject*) Modify's Lock spends for `level` (-1 removes a
       lock, 0..3 Novice to Master). The first provider that answers prices it; with none a lock costs nothing. */
    const void* (*workshopLockRecipe)(void* user, int32_t level);

    /* Favorites, main thread: the player pressed one of the provider's wheel buttons on a slot. "leftHand": the Left
       Hand button, on a slot the provider marked FUSIONHUD_FAVORITES_LEFT_HAND. The wheel reads its slots again after. */
    void (*favoritesAction)(void* user, const FUSIONHUD_FavoritesSubject* subject, const char* action);

    /* Main thread: the player acted in the provider's repair window (FUSIONHUD_Api::repairShow). `revision` is the frame's
       the press was made on. "repair" (accept on `row`), "kit" (a confirm frame's REPAIR KIT hint), "close" (the player
       left; the provider calls repairHide) and "closed" (the window went away without repairHide: another provider's, a
       load). The provider answers with repairShow. */
    void (*repairAction)(void* user, uint64_t revision, const char* action, uint32_t row);

    /* UI thread, every compass frame: the points the provider marks now (FUSIONHUD_CompassPoint), such as the player's
       own vehicles. Keep it cheap. */
    void (*compassMarkers)(void* user, FUSIONHUD_CompassPointSink* sink);

    /* UI thread, every HUD frame Fusion HUD draws FO4's activate rollover itself (the fo4 and fo76 styles): hints to add
       after FO4's own (FUSIONHUD_RolloverHint) while the rollover shows `reference` (RE::TESObjectREFR* under the
       crosshair; NULL for none, such as water). Being asked means the HUD shows them: a provider with its own prompt for
       the same action can hide it. Keep it cheap. */
    void (*rolloverHints)(void* user, const void* reference, FUSIONHUD_RolloverHintSink* sink);
    /* Game thread. The first provider in priority order returning a nonempty localized
       label owns the barter shortcut for this session. The host copies the string immediately.
       vendor is a borrowed TESObjectREFR*. Recheck eligibility before opening after barter
       closes. Retain a handle, never the borrowed pointer, if opening asynchronously. */
    const char* (*vendorServiceLabel)(void* user, const void* vendor);
    void (*openVendorService)(void* user, const void* vendor);
    /* Game thread. Sorted, unique zero-based row indices borrowed for this call.
       Validate revision, inventory and price before charging. Publish a fresh frame or hide.
       Without this callback the legacy repairAction receives "pay,0,2,..." instead. */
    void (*repairCheckout)(void* user, uint64_t revision, const uint32_t* rows, uint32_t count);
    /* Main thread, once each time the transfer window opens on `container` (a borrowed RE::TESObjectREFR*; not for
       barter): a line the window shows after the container's name, such as how fast food spoils in it. The first
       provider in priority order returning a nonempty string wins; the host copies it. */
    const char* (*transferNotice)(void* user, const void* container);
    /* UI thread, every frame of a workbench: hints that belong to the bench and not to its selected item, so its lists
       without one (the recipe categories) show them too. `menu` is the RE::ExamineMenu*. The rules of a `workbench` hint
       apply; inspectHint(id) is the call on a press or click. */
    void (*benchHints)(void* user, const void* menu, FUSIONHUD_InspectHintSink* sink);
    /* Main thread, once each time the transfer window opens on `container` (as transferNotice): the most weight it takes,
       which the window shows beside the weight it holds. The first provider in priority order returning more than 0 wins. */
    float (*containerCapacity)(void* user, const void* container);
} FUSIONHUD_Provider;

/* ---- The host ---- */

typedef struct FUSIONHUD_Api {
    uint32_t size;
    uint32_t abiVersion;
    /* Copies the descriptor; `user` and the callbacks must outlive the registration. Returns 0 if it is malformed. */
    int32_t (*registerProvider)(const FUSIONHUD_Provider* provider);
    /* A callback already running on another thread can still return after this: keep `user` alive. */
    void (*unregisterProvider)(const char* name);
    /* The native HUD drew its frame recently (stock meters are hidden). */
    int32_t (*frameDrawing)(void);
    /* The objective text the HUD shows beside the floating quest marker on a reference (handle bits). Writes
       at most capacity bytes including the terminator; returns the full length. */
    uint32_t (*objectiveText)(uint32_t handle, char* out, uint32_t capacity);
    /* Seconds a toast stays up in the HUD's current style, for queues that wait for it to finish. */
    float (*rewardLife)(const FUSIONHUD_Reward* reward);
    float (*challengeLife)(void);
    /* The Pip-Boy NEW tab: up to `capacity` base form IDs the player picked up, most recent first. Returns how many
       it wrote; 0 while the NEW tab is off. */
    uint32_t (*newItems)(uint32_t* out, uint32_t capacity);
    /* Fusion HUD's card replaces Inspect's own ([InspectCard] bEnabled): a provider leaves the stock card alone. */
    int32_t (*inspectCard)(void);
    /* Fusion HUD's workshop menu stands in for WorkshopMenu now ([Workshop] bEnabled): a provider keeps its own build
       menu closed. */
    int32_t (*workshopMenu)(void);
    /* Fusion HUD draws the death screen ([DeathScreen] bEnabled): a provider shows its death flow through deathFrame. */
    int32_t (*deathScreen)(void);
    /* Fusion HUD draws the load screen ([LoadScreen] bEnabled): a provider gives its backdrop through loadScreen instead of
       drawing its own. */
    int32_t (*loadScreen)(void);
    /* Fusion HUD shows providers' rewards (advance's reward): its toasts draw, or did when a menu opened over them.
       While 0 a provider gives its rewards to the game's own popups instead. */
    int32_t (*rewardsShown)(void);
    /* Fusion HUD's item icons: a stack's catalog icon (Data/F4SE/Plugins/FusionHUD/icons), else its own model rendered
       (weapons with their attachments, power armor no catalog knows). itemIconKey writes the key of a stack's icon
       (`object` RE::TESBoundObject*, `extra` RE::ExtraDataList* or NULL) like objectText and returns its full length; 0:
       no icon, draw a type glyph. `request` != 0 queues the render the key needs. The key works wherever this ABI takes
       an icon key (weapon iconKey, transfer and favorites art). Any thread. */
    uint32_t (*itemIconKey)(const void* object, const void* extra, int32_t request, char* out, uint32_t capacity);
    /* A key's runs on a `grid` x `grid` raster: 64 for list rows, 128 for larger art. PENDING while its render is
       queued; neither flag for an unknown key. `runs` stays valid until the thread's next call. Any thread. */
    void (*itemIcon)(const char* key, uint32_t grid, FUSIONHUD_Icon* out);
    /* Moves each time a queued render finishes: lists that cache icons refresh then. */
    uint64_t (*itemIconRevision)(void);
    /* Fusion HUD's item locks: the stack (`object` RE::TESBoundObject*, `extra` RE::ExtraDataList* or NULL) is locked,
       so it can't be dropped, sold, scrapped or handed over. Any thread. */
    int32_t (*itemLocked)(const void* object, const void* extra);
    /* Adds locks from another co-save record: `count` (owner form ID, object form ID, unique ID) triples, the form IDs
       already resolved for the loaded game. Call it from a co-save load callback (after Fusion HUD's revert). */
    void (*importItemLocks)(const uint32_t* triples, uint32_t count);
    /* [ItemLists]: the list tools' switches, for a provider's own lists. Any thread. */
    void (*listOptions)(FUSIONHUD_ListOptions* out);
    /* Quick loot: takes the selected row as the game does, for a provider's quickLootTake. Main thread. */
    void (*quickLootTakeSelected)(void* model);
    /* The provider's exchange window (FUSIONHUD_ExchangeFrame): opens it, or shows a newer frame; the frame is copied.
       Another provider's open exchange is closed ("closed"). exchangeHide closes it. Main thread. */
    void (*exchangeShow)(const char* provider, const FUSIONHUD_ExchangeFrame* frame);
    void (*exchangeHide)(const char* provider);
    /* An item's 3D model over the screen, placed and turned as the 76 style's reward fanfare: previewCreate makes a preview the
       provider keeps (previewDestroy frees it). previewShow loads `object` (RE::TESBoundObject*, `extra`
       RE::ExtraDataList* or NULL) and centres its bound on (x, y), 0..1 of the screen, `screenSize` of the screen height,
       on its own renderer `renderer` at RE::UI_DEPTH_PRIORITY `depth`; it returns non-zero once the model shows.
       previewDisplay draws it (each frame), previewHide stops drawing, previewClose drops the model and renderer.
       previewModel loads the model for an icon render and never draws it; NULL (an RE::NiAVObject* otherwise) until
       loaded. Main thread. */
    void* (*previewCreate)(void);
    void (*previewDestroy)(void* preview);
    int32_t (*previewShow)(void* preview, const void* object, const void* extra, float x, float y, float screenSize,
                           const char* renderer, int32_t depth, int32_t postAA);
    void (*previewDisplay)(void* preview);
    void (*previewHide)(void* preview);
    void (*previewClose)(void* preview);
    void* (*previewModel)(void* preview, const void* object, const void* extra, const char* renderer);

    /* Workshop, any thread: non-zero while Modify's Replace or a blueprint placement drives the placement ghost (a
       provider's own placement rules step aside), and while Fusion HUD's build camera owns the view. */
    int32_t (*workshopPlacing)(void);
    int32_t (*workshopCamera)(void);

    /* Workshop, UI thread: the file of the picture Fusion HUD bakes of `form` (a TESForm*), for a provider tile's
       thumbnailFile; NULL until it is baked, and the call asks for it. Valid until the next call. */
    const char* (*workshopThumbnail)(const void* form);

    /* The Pip-Boy inventory's selected row, for a provider hint that acts on it (equip in the left hand): non-zero and
       `out` filled while the INV page has a row selected, no menu is over it and its search is not typing. UI thread
       (pipboyHotkeys, pipboyHotkey) or the provider's own key handler. */
    int32_t (*pipboySelection)(FUSIONHUD_PipboySelection* out);

    /* The provider's repair window (FUSIONHUD_RepairFrame): opens it, or shows a newer frame; the frame is copied.
       Another provider's open window is closed ("closed"). repairHide closes it. Main thread. */
    void (*repairShow)(const char* provider, const FUSIONHUD_RepairFrame* frame);
    void (*repairHide)(const char* provider);

    /* The currency popup, any thread: the player's balance of the provider's currency `icon` (a currency.* key) moved from
       `before` to `after`. Fusion HUD shows gains one popup at a time; a currency's changes within 0.2 s fold into one and
       spending shows nothing. `separate` non-zero: a popup of its own, never folded (a pack opened, its total restarting).
       `appearSound` / `disappearSound` (RE::BGSSoundDescriptorForm*, or NULL) play as it shows and as the amount fades.
       Fusion HUD watches caps itself; [Notifications] bCurrencyPopups turns every popup off. */
    void (*currencyChange)(const char* icon, uint32_t before, uint32_t after, int32_t separate, const void* appearSound,
                           const void* disappearSound);

    /* sizeof the FUSIONHUD_RepairFrame repairShow reads. A host that covers `ways` draws confirm frames; an older one (no
       field) lists their rows, so a provider checks it before sending one. */
    uint32_t repairFrameSize;
} FUSIONHUD_Api;

typedef const FUSIONHUD_Api* (*FUSIONHUD_GetApiFn)(void);

/* An export of its own, so a plugin that needs only this still works with an older FUSIONHUD_Api: quick loot's top-left in
   screen pixels, in the calling client's style and the player's HUD layout. From a Fusion UI client's Draw only. */
#define FUSIONHUD_QUICK_LOOT_PLACE "FUSIONHUD_QuickLootPlace"
typedef void (*FUSIONHUD_QuickLootPlaceFn)(float* x, float* y);

/* Confirm player damage to a non-actor vehicle. Any thread. Optional on older HUDs. */
#define FUSIONHUD_VEHICLE_HIT "FUSIONHUD_VehicleHit"
typedef void (*FUSIONHUD_VehicleHitFn)(void);

#ifdef __cplusplus
}
#endif
