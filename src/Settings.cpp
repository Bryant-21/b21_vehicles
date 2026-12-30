#include "pch.h"
#include "Settings.h"
#include "Ammo.h"
#include "CameraSettings.h"
#include "Fire.h"
#include "Fuel.h"
#include "HealthBar.h"
#include "RepairRules.h"
#include "UiText.h"
#include "UiLook.h"
#include "VehicleUi.h"
#include "VehicleRules.h"
#include "Vehicles.h"

#include "fusionframework/Config.h"
#include "fusionframework/Log.h"
#include "fusionframework/PluginToml.h"
#include "fusionframework/Translations.h"
#include "fusionframework/WorldLimits.h"
#include "fusionui/FusionUI.h"
#include "fusionui/GameStyle.h"
#include "fusionui/Keybindings.h"
#include "fusionui/Settings.h"
#include "fusionui/Tasks.h"
#include "fusionui/modern/AppearanceCodec.h"
#include "fusionui/modern/SkinWidgets.h"
#include "fusionui/modern/Theme.h"
#include "fusionui/modern/Widgets.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <format>
#include <utility>
#include <variant>
#include <vector>

namespace vehicles::settings {
namespace {
namespace theme = fusionui::modern::theme;
namespace w = fusionui::modern::w;
using fusionframework::config::Document;

constexpr unsigned char kShipped[] = {
#include "B21_Vehicles.toml.h"
};
const std::string_view kShippedText{ reinterpret_cast<const char*>(kShipped), sizeof(kShipped) };
}

fusionframework::config::Store& Store()
{
    static fusionframework::config::Store store{ fusionframework::config::PluginTomlPath("B21_Vehicles"), kShippedText };
    return store;
}

namespace {
// Health and shielding install their hooks at the start of the game; the rest changes at once, on the main thread that reads it.
void ApplyLive()
{
    fusionui::QueueGameTask([] {
        const auto document = Store().Load();
        Apply(Read(document));
        SetLogLevel(document);
    });
}

namespace icon = fusionui::modern::icon;

struct Range {
    float low, high;
    const char* format;
    float scale = 1.0F;
};
struct Option {
    std::string_view value;
    std::string label;
};
using Choices = std::vector<Option>;
enum class Action { kGauge, kControls, kGang, kCamera };

std::vector<CameraModel> cameraModels;
std::atomic<int> cameraModel = 0;

struct CameraField {
    std::string_view table;
    float limit;

    float Read(const Document& d, std::string_view key) const
    {
        const auto value = static_cast<float>(d.GetFloat(table, key, 0));
        return std::isfinite(value) ? std::clamp(value, -limit, limit) : 0.0F;
    }
};
constexpr CameraField kHeight{"Camera.Height", 20}, kDepth{"Camera.Depth", 30}, kLateral{"Camera.Lateral", 15}, kFov{"Camera.Fov", 30};

std::string CameraKey(const FormKey& model) { return std::format("{}|{:06X}", model.plugin, model.local); }

struct Row {
    std::string_view key;
    std::string label, help;
    std::variant<std::monostate, Range, Choices, Action, fusionframework::worldlimits::Limit> control{};
};
struct Category {
    const char* id;
    std::string title, summary;
    const char* glyph;
    std::vector<Row> rows;
};

std::vector<Category> BuildCategories()
{
    return {
        {"@handling", i18n::Text("Handling"), i18n::Text("Controls, grip and drifting"), icon::Travel, {
            {"sGamepadLayout", i18n::Text("Gamepad layout"),
                i18n::Text("Triggers uses RT and LT for throttle and brake or for climbing and descending. RB fires, LB aims and Y applies the handbrake."),
                Choices{{"standard", i18n::Text("Standard")}, {"triggers", i18n::Text("Triggers")}}},
            {"bAutoEngine", i18n::Text("Turn Vehicles On Automatically"), i18n::Text("The engine starts when you get in. Turn off to start it yourself with the Engine key, which you bind in Controls.")},
            {"bRollAssist", i18n::Text("Roll-over assist"), i18n::Text("Vehicles resist rolling over and level themselves in the air, so jumps land on the wheels.")},
            {"fRideHeight", i18n::Text("Ride height"), i18n::Text("Raise a car, truck or bus to clear rocks and curbs. Higher vehicles roll more easily. Bikes, tracked vehicles and trucks towing trailers keep their usual height."),
                Range{0, kMaxRideHeightCm, "+%.0f cm"}},
            {"bRayCastWheels", i18n::Text("Ray-cast wheels"), i18n::Text("Check the ground directly below each wheel hub so rock faces and curbs do not push the wheel back. Takes effect next time you get in, unless the vehicle overrides it.")},
            {"bSurfaceTraction", i18n::Text("Surface traction"), i18n::Text("Reduce tyre grip on loose ground and on roads during rain or snow.")},
            {"bSkidding", i18n::Text("Skidding"), i18n::Text("Allow wheels to lock under braking. Turn off for controlled braking without ordinary skid marks or squeal.")},
            {"bBurnouts", i18n::Text("Burnouts"), i18n::Text("Hold the accelerator and brake from a stop. Release the brake to launch.")},
            {"bRollingBurnouts", i18n::Text("Rolling burnouts"), i18n::Text("Hold the accelerator and brake while rolling straight at 3 to 21 km/h to spin the driven wheels.")},
            {"bDonuts", i18n::Text("Donuts"), i18n::Text("In a car or truck, hold the accelerator and brake and steer hard below 10 km/h to spin in a circle.")},
            {"bDrifting", i18n::Text("Drifting"), i18n::Text("In a car or truck, tap the handbrake while turning at 21 km/h or more. Hold the throttle and countersteer to keep sliding.")},
            {"fDriftAssist", i18n::Text("Drift assist"), i18n::Text("Helps countersteer and limit spin during a drift. Set to zero for manual control."), Range{0, 100, "%.0f%%", 100}},
            {"bDrunkDriving", i18n::Text("Drunk driving"), i18n::Text("Alcohol makes you steer worse: your hands react late, turn too far and drift. Each drink still in effect makes it worse, up to six.")},
            // Fusion Framework's own switches (Fusion Settings > Features), shown here too.
            {"", i18n::Text("Disable Height Limits"), i18n::Text("Outdoors, you and your vehicle can fly high above the land instead of being sent back to the ground. A Fusion Framework setting, shared with its Features page."),
                fusionframework::worldlimits::Limit::Height},
            {"", i18n::Text("Disable Borders"), i18n::Text("Drive and fly past the edge of a world instead of being turned back. Aircraft still turn back where the world has no land. A Fusion Framework setting, shared with its Features page."),
                fusionframework::worldlimits::Limit::Borders},
        }},
        {"@controls", i18n::Text("Controls"), i18n::Text("Rebind keyboard, mouse and controller for land, air and sea"), icon::Gamepad, {}},
        {"@combat", i18n::Text("Combat"), i18n::Text("Mounted shooting and raiders"), icon::Weapon, {
            {"bMountedShooting", i18n::Text("Mounted shooting"), i18n::Text("Aim and fire your pistol from motorcycles, bicycles and other open seats. Vehicles with onboard guns use those instead.")},
            {"bTurretLock", i18n::Text("Turret lock key"), i18n::Text("X holds a vehicle's turret and guns where they point, so you can look around freely while they keep firing along that line. Press it again to let them follow your aim. Keyboard only.")},
            {"bCompanionShooting", i18n::Text("Companion shooting"), i18n::Text("Companions on open seats, including sidecars, can fire their equipped pistols and two-handed guns at enemies.")},
            {"bFollowerVoice", i18n::Text("Liberty Prime's voice"), i18n::Text("Liberty Prime says his lines now and then while he follows you: on spotting enemies, in a fight and when idle.")},
            {"bRaiderEncounters", i18n::Text("Raider encounters"), i18n::Text("On: raider gangs come after you outdoors on motorcycles and armed monowheels, or in boats, and raiders in a fight take parked vehicles nobody owns. Off: raiders never drive, and any already driving get off and fight on foot. The installer sets how this starts.")},
            {"bVehiclePartDamage", i18n::Text("Vehicle part damage"), i18n::Text("Shots can knock off wheels, wings and rotors, including yours, and shells can break a tank's tracks. VATS can target driven vehicles and their parts. Repair the vehicle to restore parts. Requires vehicle health.")},
            {"sTrackRepair", i18n::Text("Track repair"), i18n::Text("How a tank's broken track is fixed. By hand: get out and choose Repair track in the vehicle menu, for 5 steel. Automatic: it is whole again after a minute. Requires vehicle part damage."),
                Choices{{"both", i18n::Text("Both")}, {"hand", i18n::Text("By hand")}, {"timed", i18n::Text("Automatic")}}},
            {"bAmmo", i18n::Text("Limited ammo"), i18n::Text("Vehicle guns take ammunition from your inventory. Turn off for unlimited ammunition.")},
            {"bTankShells", i18n::Text("Tank shells"), i18n::Text("Tank and APC cannons fire 37, 76, 90 or 120 mm shells and the tank's gun-launcher fires missiles. Weapon vendors sell them now and then and military wrecks sometimes hold them. Turn off to fire cannonballs.")},
            {"fRamDamage", i18n::Text("Ram damage"), i18n::Text("Scale damage when you run someone over. Heavy vehicles hit harder than bikes. At zero a hit only knocks them down."), Range{0, 5, "%.2fx"}},
            {"sHornAlert", i18n::Text("Horns alert enemies"), i18n::Text("Choose how far enemies can hear a horn. Loud carries about as far as a gunshot."),
                Choices{{kHornAlerts[0], i18n::Text("Off")}, {kHornAlerts[1], i18n::Text("Quiet")}, {kHornAlerts[2], i18n::Text("Normal")},
                        {kHornAlerts[3], i18n::Text("Loud")}, {kHornAlerts[4], i18n::Text("Very loud")}}},
        }},
        {"@riders", i18n::Text("Riders"), i18n::Text("Passengers and animations"), icon::People, {
            {"bPassengers", i18n::Text("Companion passengers"), i18n::Text("Your companions ride along in a vehicle's seats, or in its back. Changes the next time you get in.")},
            {"bDogCart", i18n::Text("Dogmeat's cart"), i18n::Text("A dog companion rides in a cart behind your motorcycle or moped. Off, it runs along and no cart is hitched. Changes the next time you get on.")},
            {"bBikeAnimations", i18n::Text("Bike mounting animations"), i18n::Text("Play animations when you get on and off motorcycles and bicycles. Turn off to switch instantly.")},
            {"fRiderLooseness", i18n::Text("Rider looseness"), i18n::Text("Adjust how much riders sway and bounce in third person and how much your head moves with head sway on. Zero holds riders still."), Range{0, 2, "%.2f"}},
        }},
        {"@camera", i18n::Text("Camera & HUD"), i18n::Text("View, reticle and gauges"), icon::Eye, {
            {"sCamera", i18n::Text("First-person camera"), i18n::Text("Free Cam stays level. Fixed Cam follows the vehicle and looks ahead until you aim or fire. Free Look follows the vehicle and lets you look around."),
                Choices{{"free_cam", i18n::Text("Free Cam")}, {"fixed_cam", i18n::Text("Fixed Cam")}, {"free_look", i18n::Text("Free Look")}}},
            {"", i18n::Text("First-person camera by model"), i18n::Text("Choose a vehicle model to adjust the driver's camera height, depth, lateral position and field of view (FOV). All vehicles of that model share these settings."), Action::kCamera},
            {"bHeadSway", i18n::Text("First-person head sway"), i18n::Text("In first person your head lags, nods and leans a little with the vehicle's braking, speeding up, turns and bumps. Rider looseness sets how lively it is.")},
            {"bSmoothCamera", i18n::Text("Smooth first-person camera"), i18n::Text("In first person the camera follows hills and leans but not every small bump. Off, it moves exactly with the vehicle.")},
            {"bSteadyChaseCamera", i18n::Text("Steady third-person camera"), i18n::Text("In third person the camera holds its height through bumps and rises only when a hill or the vehicle comes too close. Off, it follows every bump.")},
            {"bShowReticle", i18n::Text("Aiming reticle"), i18n::Text("Show where vehicle guns or your raised pistol will hit.")},
            {"sReticleStyle", i18n::Text("Reticle style"), i18n::Text("By weapon picks a reticle for each gun: a cross for machine guns, a ladder for cannons, brackets for missiles, a wide ring for flamers, a diamond for bombs. The reticle opens while you fire, move or turn the guns, and shots stray as far as it shows."),
                Choices{{"auto", i18n::Text("By weapon")}, {"ring", i18n::Text("Ring")}, {"cross", i18n::Text("Cross")}, {"cannon", i18n::Text("Cannon")},
                        {"missile", i18n::Text("Missile")}, {"flame", i18n::Text("Flamer")}, {"bomb", i18n::Text("Bomb")}, {"dot", i18n::Text("Dot")}}},
            {"bEnemyVehicleHealthBar", i18n::Text("Enemy vehicle health bar"), i18n::Text("Show an enemy's vehicle health beneath their health bar. Your gauge stays beside the speedometer. Requires vehicle health.")},
            {"", i18n::Text("Move speedometer"), i18n::Text("Move the vehicle gauges with the mouse, arrow keys, D-pad or left stick, then save."), Action::kGauge},
            {"bClassicHud", i18n::Text("Classic speedometer for all vehicles"), i18n::Text("Every vehicle shows the speedometer dial instead of its own HUD (bars, flight instruments, Liberty Prime's reactor, the brahmin's card, a boat's knots)."), },
            {"sControlsPanel", i18n::Text("Controls panel"), i18n::Text("Always shows the vehicle's controls, shows them for a few seconds each time you get in, or hides them."),
                Choices{{"always", i18n::Text("Always")}, {"contextual", i18n::Text("On entry")}, {"hidden", i18n::Text("Hidden")}}},
            {"", i18n::Text("Move controls panel"), i18n::Text("Move the controls panel with the mouse, arrow keys, D-pad or left stick, then save."), Action::kControls},
            {"bCompassMarkers", i18n::Text("Vehicles on the compass"), i18n::Text("Show your vehicles on Fusion HUD's compass. Map markers stay either way.")},
            {"bVehicleTraderMarker", i18n::Text("Trader on the map"), i18n::Text("Show the traveling vehicle trader's pickup on Fusion Map. Hiding the marker keeps visits enabled.")},
        }},
        {"@fuel", i18n::Text("Fuel & Damage"), i18n::Text("Fuel, durability and fire"), icon::Heart, {
            {"bFuel", i18n::Text("Fuel"), i18n::Text("Engines need coolant, oil or fusion cores from your inventory, depending on the vehicle. Coolant pumps refill once a day.")},
            {"bFuelLeaks", i18n::Text("Fuel leaks"), i18n::Text("Below 50% health, a running engine can use up to 15% more oil or coolant. Requires fuel.")},
            {"bAutoScrapOil", i18n::Text("Auto-scrap oil junk"), i18n::Text("After loose Oil runs out, break down oil-bearing junk from your inventory or trunk to refuel. Keep the spare materials.")},
            {"fFuelUse", i18n::Text("Fuel use"), i18n::Text("Scale fuel consumption for every vehicle. At 0.50x fuel lasts twice as long."), Range{0.1F, 5, "%.2fx"}},
            {"bAntifreeze", i18n::Text("Anti-freeze in Nuclear Winter"), i18n::Text("Optional. With Fallout 2287 Nuclear Winter installed, cars and trucks use anti-freeze while their engine runs in the cold, and the HUD shows the engine's temperature. Without any the engine overheats and seizes until you have anti-freeze. Requires fuel.")},
            {"bHealth", i18n::Text("Vehicle health"), i18n::Text("Gunfire, explosions and hard crashes wear a vehicle down. At zero health it explodes. Restart Fallout 4 after changing this setting.")},
            {"bHealthNumbers", i18n::Text("Health as numbers"), i18n::Text("The HUD's health meter shows the vehicle's hit points, such as 160/200, instead of a percentage.")},
            {"bInvulnerableAirship", i18n::Text("Invulnerable airships"), i18n::Text("Airships take no damage from gunfire, explosions, crashes or fire.")},
            {"bDamageResistances", i18n::Text("Damage resistances"), i18n::Text("Vehicles resist some kinds of damage: tanks and military vehicles shrug off bullets, while explosives hurt tanks and vertibirds more.")},
            {"fDurability", i18n::Text("Durability"), i18n::Text("At 2x, hits and crashes do half as much damage. Fires still burn at the same rate."), Range{0.25F, 10, "%.2fx"}},
            {"bAbsorbDamage", i18n::Text("Vehicles shield riders"), i18n::Text("With vehicle health on, the vehicle takes all rider damage in a closed cab and some on an open seat. Restart Fallout 4 after changing this setting.")},
            {"fCriticalFire", i18n::Text("Vehicles burn below"), i18n::Text("Damaged vehicles catch fire below this health level. A burning vehicle below 20% can burn down to a wreck. Set to zero to disable fires."), Range{0, 50, "%.0f%%", 100}},
            {"fShelterRadiation", i18n::Text("Shelter from radiation"), i18n::Text("Riders in an enclosed vehicle take this much less radiation from storms, the Glowing Sea and the ground. Radiation from food and drink is not reduced. At 100% they take none."), Range{0, 100, "%.0f%%", 100}},
        }},
        {"@garage", i18n::Text("Garage & Wrecks"), i18n::Text("Paint, salvage and repairs"), icon::Gear, {
            {"bAutoGarageDoors", i18n::Text("Automatic garage doors"), i18n::Text("Garage doors open as you approach and close behind you. They never close on a vehicle.")},
            {"bVehicleTrader", i18n::Text("Traveling vehicle trader"), i18n::Text("A trader drives a pickup to your settlements with a caravan trading post. Trade at the truck while it is parked.")},
            {"bPaintCost", i18n::Text("Repainting costs materials"), i18n::Text("Changing a vehicle's paint at a garage takes 2 adhesive and 2 oil (junk counts for what it scraps into). Off, repainting is free.")},
            {"bModifyAnywhere", i18n::Text("Modify from the vehicle"), i18n::Text("Your vehicle's own menu gets Modify, wherever it is parked: the same parts, costs and perks as a garage terminal, paid from your inventory. Not while it is in use or flying.")},
            {"bLootWrecks", i18n::Text("Loot wrecks"), i18n::Text("Wrecks in the world can be searched for loot. Off, a wreck that cannot be restored shows no prompt.")},
            {"sRestoreWrecks", i18n::Text("Wrecks that can be restored"), i18n::Text("Choose which wrecks can become working vehicles. Bikes includes motorcycles, dirt bikes, bicycles and tricycles."),
                Choices{{"all", i18n::Text("All")}, {"bikes", i18n::Text("Bikes only")}, {"none", i18n::Text("None")}}},
            {"fRestoreCost", i18n::Text("Wreck restore cost"), i18n::Text("Scale the scrap needed to restore a wreck. The base cost is two full repairs. Some vehicles also need fusion cores."), Range{repair::kMinRestoreScale, repair::kMaxRestoreScale, "%.2fx"}},
            {"bPrecombinedWrecks", i18n::Text("Precombined wrecks"), i18n::Text("Allow salvage and looting of wrecks built into the scenery. Turn off to hide their prompts.")},
            {"bHidePrecombinedWrecks", i18n::Text("Hide restored wrecks"), i18n::Text("Hide the precombined wreck and put the restored vehicle in its place. Otherwise the wreck stays and the vehicle appears beside it. Boats always appear on water.")},
        }},
        {"@effects", i18n::Text("Effects"), i18n::Text("Tyre marks, dust and sparks"), icon::Weather, {
            {"bTyreMarks", i18n::Text("Tyre marks"), i18n::Text("Skidding leaves dark marks on roads and ruts on dirt. They fade after about 90 seconds.")},
            {"bGroundDust", i18n::Text("Dust from the wheels"), i18n::Text("Wheels and tracks kick up dust and grass, especially at speed or during a skid.")},
            {"bTankSparks", i18n::Text("Sparks from tank tracks"), i18n::Text("Tank tracks now and then strike sparks off concrete, stone, metal and roads, more often the faster they go.")},
            {"bSearchlightSweep", i18n::Text("Sweeping airship searchlights"), i18n::Text("While its lights are on, the Airship's searchlights sweep from side to side as the Brotherhood's do. Off, they look straight ahead.")},
            {"fGroundEffects", i18n::Text("Dust and sparks"), i18n::Text("Adjust how often wheels throw dust and tank tracks spark. Set to zero to disable both."), Range{0, 2, "%.2fx"}},
        }},
        {"@experimental", i18n::Text("Experimental"), i18n::Text("Wheelies, loading and tests"), icon::Diagnostics, {
            {"devRaiderFlares", i18n::Text("Raider reinforcement flares"), i18n::Text("Raiders fighting you can fire a flare to call in two riders. They need a hidden approach from the far side of the cell. Requires Raider encounters.")},
            {"devRiderStunts", i18n::Text("Rider stunts"), i18n::Text("Add the experimental Wheelie Tune to the garage (hold Hop to ride on the back wheel). Dirt bike riders also stand up over jumps, whip the bike in the air and walk it back on foot, and a hard crash throws you off a motorbike.")},
            {"devAdaptiveHighSpeedLoading", i18n::Text("Adaptive high-speed loading"), i18n::Text("Defer grass and loose objects only when loading falls behind during a fast drive or flight.")},
            {"devGradualSceneryRestoration", i18n::Text("Gradual scenery restoration"), i18n::Text("After fast loading, restore scenery one cell at a time, starting nearest you.")},
            {"", i18n::Text("Spawn a bike gang"), i18n::Text("Spawn four raiders in front of you after closing the menu. Requires Raider encounters and an outdoor location."), Action::kGang},
            {"sLogLevel", i18n::Text("Log level"), i18n::Text("Choose how much detail to write to B21_Vehicles.log."),
                Choices{{"trace", "trace"}, {"debug", "debug"}, {"info", "info"}, {"warn", "warn"}, {"error", "error"}, {"off", "off"}}},
        }},
    };
}

std::uint32_t builtLanguage = 0;

// Rebuilt when Fusion Settings switches language: the framework reloads every table, and the labels were looked up once.
const std::vector<Category>& Categories()
{
    static std::vector<Category> categories = BuildCategories();
    if (const auto generation = fusionframework::translations::detail::FrameworkGeneration(); generation != builtLanguage) {
        builtLanguage = generation;
        categories = BuildCategories();
    }
    return categories;
}

bool Available(const Row& row)
{
    if (std::holds_alternative<fusionframework::worldlimits::Limit>(row.control)) return fusionframework::worldlimits::Available();
    const auto* action = std::get_if<Action>(&row.control);
    if (action && *action == Action::kCamera) return !cameraModels.empty();
    return !action || *action == Action::kGang || ui::CanMove();
}

// Preserve the live thumb position while dragging, then write once on release.
std::optional<float> Slider(float current, const Range& range)
{
    static ImGuiID editing;
    static float held;
    const auto id = ImGui::GetID("##value");
    float value = editing == id ? held : current * range.scale;
    w::SliderFloat("##value", value, range.low, range.high, range.format);
    if (ImGui::IsItemActive()) {
        editing = id;
        held = value;
    } else if (editing == id) {
        editing = 0;
    }
    if (ImGui::IsItemDeactivatedAfterEdit()) return value / range.scale;
    return std::nullopt;
}

void DrawCamera(const Document& d, const Row& row)
{
    constexpr std::array fields{kHeight, kDepth, kLateral, kFov};
    std::vector<const char*> names;
    for (const auto& model : cameraModels) names.push_back(model.name.c_str());
    const int selected = cameraModel.load();
    const auto key = CameraKey(cameraModels[selected].key);
    const bool changed = std::ranges::any_of(fields, [&](auto field) { return d.Has(field.table, key); });
    w::BeginRow(row.label, changed);
    if (w::RowReset(changed, i18n::Text("Reset this model's camera").c_str()) && Store().Update([&](Document& doc) {
            for (const auto& field : fields) doc.Remove(field.table, key);
        })) ApplyLive();
    if (const int picked = w::Segmented("##model", names, selected); picked >= 0) cameraModel = picked;
    w::EndRow(row.help);

    ImGui::PushID(selected);
    const auto adjust = [&](CameraField field, std::string_view label, std::string_view help) {
        const float value = field.Read(d, key);
        const bool custom = d.Has(field.table, key);
        w::BeginRow(label, custom);
        const bool reset = w::RowReset(custom);
        const auto edit = Slider(value, {-field.limit, field.limit, "%+.1f"});
        if ((reset || edit) && Store().Update([&](Document& doc) {
                if (reset || *edit == 0) doc.Remove(field.table, key);
                else doc.Set(field.table, key, *edit);
            })) ApplyLive();
        w::EndRow(help);
    };
    adjust(kHeight, i18n::Text("Camera height"), i18n::Text("Positive values move the view up. Zero keeps the model's default height."));
    adjust(kDepth, i18n::Text("Camera depth"), i18n::Text("Positive values move the view forward. Negative values move it back."));
    adjust(kLateral, i18n::Text("Lateral position"), i18n::Text("Positive values move the view right. Negative values move it left."));
    adjust(kFov, i18n::Text("Field of view (FOV)"), i18n::Text("Degrees added to your usual field of view. Zero uses the game's setting."));
    ImGui::PopID();
}

void DrawRow(const Document& d, const Row& row)
{
    static const auto defaults = Document::Parse(kShippedText);
    const auto key = row.key;
    const auto section = key == "sLogLevel" ? "General" : "Vehicles";
    const auto save = [&](auto value) {
        if (Store().Update([&](Document& doc) { doc.Set(section, key, value); })) ApplyLive();
    };
    const auto begin = [&](bool changed) {
        w::BeginRow(row.label, changed);
        return w::RowReset(changed);
    };

    if (const auto* limit = std::get_if<fusionframework::worldlimits::Limit>(&row.control)) {
        const bool on = fusionframework::worldlimits::Off(*limit);
        const bool reset = begin(on);
        if (w::Switch("##on", on) || reset) fusionframework::worldlimits::SetOff(*limit, !on);
    } else if (const auto* action = std::get_if<Action>(&row.control)) {
        if (*action == Action::kCamera) return DrawCamera(d, row);
        w::BeginRow(row.label);
        if (*action == Action::kGang) {
            if (w::Button(i18n::Text("Spawn").c_str(), d.GetBool("Vehicles", "bRaiderEncounters", kRaiderBikersDefault)))
                fusionui::QueueGameTask([] { SpawnGang(); });
        } else if (w::Button(i18n::Text("Move").c_str())) {
            if (*action == Action::kGauge) ui::MoveSpeedometer();
            else ui::MoveControls();
        }
    } else if (const auto* range = std::get_if<Range>(&row.control)) {
        const auto initial = static_cast<float>(defaults.GetFloat(section, key, 0));
        const auto current = static_cast<float>(d.GetFloat(section, key, initial));
        const bool reset = begin(current != initial);
        const auto edit = Slider(std::isfinite(current) ? current : initial, *range);
        if (reset) save(initial);
        else if (edit) save(*edit);
    } else if (const auto* choices = std::get_if<Choices>(&row.control)) {
        const auto initial = defaults.GetString(section, key, {});
        const auto current = d.GetString(section, key, initial);
        const bool reset = begin(current != initial);
        int selected = -1;
        std::vector<const char*> labels;
        for (const auto& item : *choices) {
            if (item.value == current) selected = static_cast<int>(labels.size());
            labels.push_back(item.label.c_str());
        }
        const int picked = w::Segmented("##choice", labels, selected);
        if (reset) save(initial);
        else if (picked >= 0 && picked != selected) save(std::string((*choices)[static_cast<std::size_t>(picked)].value));
    } else {
        const bool initial = defaults.GetBool(section, key, false);
        const bool on = d.GetBool(section, key, initial);
        const bool reset = begin(on != initial);
        if (w::Switch("##on", on) || reset) save(!on);
    }
    w::EndRow(row.help);
}

bool Tile(const Category& category, float width)
{
    namespace skin = w::skin;
    const auto accent = skin::Active() ? skin::P().accent : theme::Accent;
    const auto ink = skin::Active() ? skin::P().text : theme::Text;
    const auto dim = skin::Active() ? skin::P().dim : theme::Muted;
    const float font = ImGui::GetFontSize(), height = std::max(theme::Px(62), font * 2.8F);
    const auto a = ImGui::GetCursorScreenPos();
    const ImVec2 b{a.x + width, a.y + height};
    const bool pressed = ImGui::InvisibleButton(category.id, {width, height}, ImGuiButtonFlags_EnableNav);
    const bool hot = ImGui::IsItemHovered() || ImGui::IsItemFocused();
    auto* draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled(a, b, theme::Backdrop(skin::Active() ? skin::P().field : theme::Surface));
    draw->AddRect(a, b, hot ? accent : skin::Active() ? skin::P().faint : theme::Border);
    const float mid = (a.y + b.y) * 0.5F, x = a.x + theme::Px(52);
    auto* icons = theme::CurrentFonts().body;
    draw->AddText(icons, font, {a.x + theme::Px(16), mid - font / 2}, accent, category.glyph);
    draw->PushClipRect(a, {b.x - theme::Px(30), b.y}, true);
    draw->AddText({x, mid - font - theme::Px(2)}, hot ? accent : ink, category.title.c_str());
    draw->AddText({x, mid + theme::Px(2)}, dim, category.summary.c_str());
    draw->PopClipRect();
    draw->AddText(icons, font, {b.x - theme::Px(24), mid - font / 2}, accent, icon::Right);
    return pressed;
}

// The keys are Fusion hotkeys (ReadKeys); the section keeps the pad layout and stick swap.
bindings::Profile ReadProfile(const Document& d, bindings::Mode mode)
{
    const auto section = bindings::sections[mode];
    bindings::Profile profile;
    const auto layout = d.GetString(section, "Layout", "inherit");
    if (layout == "standard" || layout == "triggers") profile.layout = PadLayoutOf(layout);
    profile.swapSticks = d.GetBool(section, "SwapSticks", false);
    return profile;
}

constexpr const char* kKeyProvider = "B21_Vehicles";
// Each group's pad layout, for the Keybindings page's names of the pad controls.
std::array<std::atomic<bool>, bindings::sections.size()> triggerLayout{true, true, true};

std::string ControlLabel(const bindings::Slot& slot, bindings::Mode mode, bool triggers)
{
    auto label = i18n::Text(bindings::modeNames[mode]) + ": " + i18n::Text(bindings::Label(slot, mode, triggers));
    return bindings::Pad(slot.key) ? label + " " + i18n::Text("(controller)") : label;
}

// The old Controls page saved a changed key by name in [ControlsLand], [ControlsAir] or [ControlsSea]; it moves to
// FusionUI.toml once.
void MoveTomlKeys()
{
    const auto doc = Store().Load();
    std::vector<std::pair<std::string, std::string>> moved;
    std::vector<std::pair<const char*, const char*>> stale;
    for (auto mode : {bindings::Land, bindings::Air, bindings::Sea})
        for (const auto& slot : bindings::slots) {
            const auto saved = doc.TryGetString(bindings::sections[mode], slot.id);
            if (!saved) continue;
            stale.emplace_back(bindings::sections[mode], slot.id);
            const auto key = bindings::KeyNamed(*saved, bindings::Pad(slot.key));
            if (key && *key != slot.key && bindings::Bound(slot, mode))
                moved.emplace_back(std::format("{}.{}", kKeyProvider, bindings::HotkeyId(mode, slot)), std::format("{},0", bindings::ToHotkey(*key)));
        }
    if (stale.empty()) return;
    fusionframework::config::Store shared{ fusionframework::config::PluginTomlPath("FusionUI"), "" };
    if (!moved.empty() && !shared.Update([&](Document& doc) {
            for (const auto& [id, value] : moved)
                if (!doc.Has("Hotkeys", id)) doc.Set("Hotkeys", id, value);
        })) {
        spdlog::warn("vehicles: could not move the driving keys to FusionUI.toml; trying again next start");
        return;
    }
    Store().Update([&](Document& doc) {
        for (const auto& [section, id] : stale) doc.Remove(section, id);
    });
}

void DrawBindings(const Document& d)
{
    static int group = 0, device = 0;
    const auto choose = [](const char* label, int& current, const auto& names) {
        w::BeginRow(i18n::Text(label));
        std::vector<const char*> options;
        for (const auto& name : names) options.push_back(name.c_str());
        const int picked = w::Segmented("##choice", options, current);
        if (picked >= 0) current = picked;
        w::EndRow();
    };
    choose("Vehicle", group, std::array{i18n::Text("Land"), i18n::Text("Air"), i18n::Text("Sea")});
    choose("Device", device, std::array{i18n::Text("Keyboard & mouse"), i18n::Text("Controller")});
    const auto mode = static_cast<bindings::Mode>(group);
    const auto section = bindings::sections[group];
    const bool pad = device != 0;
    const auto original = ReadProfile(d, mode);
    auto profile = original;
    if (pad) {
        int selection = !profile.layout ? 0 : *profile.layout == PadLayout::kTriggers ? 1 : 2;
        choose("Controller layout", selection, std::array{i18n::Text("Use Handling"), i18n::Text("Triggers"), i18n::Text("Standard")});
        if (!selection) profile.layout.reset();
        else profile.layout = selection == 1 ? PadLayout::kTriggers : PadLayout::kStandard;
        w::BeginRow(i18n::Text("Swap movement and look sticks"), profile.swapSticks);
        if (w::Switch("##swap", profile.swapSticks)) profile.swapSticks = !profile.swapSticks;
        w::EndRow(i18n::Text("Move and steer with the right stick. Look and aim with the left. Stick clicks are bound separately."));
    }
    const bool triggers = profile.layout.value_or(PadLayoutOf(d.GetString("Vehicles", "sGamepadLayout", "triggers"))) == PadLayout::kTriggers;
    if (pad && w::Button(i18n::Text("Reset the controller layout and sticks for this vehicle group").c_str())) {
        profile.layout.reset();
        profile.swapSticks = false;
    }
    for (const auto& slot : bindings::slots) {
        if (bindings::Pad(slot.key) != pad || !bindings::Bound(slot, mode)) continue;
        ImGui::PushID(slot.id);
        w::BeginRow(i18n::Text(bindings::Label(slot, mode, triggers)));
        fusionui::keys::HotkeyEditor(kKeyProvider, bindings::HotkeyId(mode, slot).c_str());
        w::EndRow(i18n::Text("Press the new key or button. The same control is on the Keybindings page, where clashes show."));
        ImGui::PopID();
    }
    if (profile != original && Store().Update([&](Document& doc) {
        if (profile.layout != original.layout)
            doc.Set(section, "Layout", !profile.layout ? "inherit" : *profile.layout == PadLayout::kTriggers ? "triggers" : "standard");
        if (profile.swapSticks != original.swapSticks) doc.Set(section, "SwapSticks", profile.swapSticks);
    })) ApplyLive();
}

class Page final : public fusionui::Client
{
public:
    void Index()
    {
        std::vector<fusionui::SettingsEntry> entries;
        for (const auto& category : Categories()) {
            if (category.rows.empty()) entries.push_back({category.title, category.title, category.summary, category.id});
            for (const auto& row : category.rows)
                if (Available(row)) entries.push_back({row.label, category.title, row.help, category.id});
        }
        fusionui::SetSettingsIndex(*this, entries);
    }

    void DrawSettingsNavigation(const fusionui::FrameContext&) override
    {
        if (w::NavigationItem("##overview", i18n::Text("Overview").c_str(), "\xEF\x80\x95", !searching_ && selected_ == 0)) Select(0);
        std::size_t i = 0;
        for (const auto& category : Categories()) {
            ++i;
            if (w::NavigationItem(category.id, category.title.c_str(), category.glyph, !searching_ && selected_ == i)) Select(i);
        }
    }

    void Draw(const fusionui::FrameContext&) override
    {
        theme::SyncColors();
        const auto& categories = Categories();
        if (std::exchange(indexed_, builtLanguage) != builtLanguage) Index();
        if (const auto query = fusionui::SettingsSearch(); query != header_) {
            header_ = query;
            searching_ = !query.empty();
            resetScroll_ = true;
        }
        if (const auto jump = fusionui::TakeSettingsJump(*this)) {
            for (std::size_t i = 0; i < categories.size(); ++i)
                if (jump->page == categories[i].id) Select(i + 1);
        }
        if (!ImGui::GetIO().WantTextInput && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)) {
            const auto count = categories.size() + 1;
            if (ImGui::IsKeyPressed(ImGuiKey_GamepadR1, false)) Select((selected_ + 1) % count);
            if (ImGui::IsKeyPressed(ImGuiKey_GamepadL1, false)) Select((selected_ + count - 1) % count);
        }
        ImGui::SetCursorPos({theme::Px(24), theme::Px(20)});
        ImGui::BeginChild("vehiclesSettings", {-theme::Px(24), -theme::Px(16)});
        if (std::exchange(resetScroll_, false)) ImGui::SetScrollY(0);
        if (searching_) {
            const auto d = Store().LoadShared();
            w::Title(i18n::Text("Vehicles"));
            bool found = false;
            for (const auto& category : categories) {
                if (category.rows.empty() && fusionui::SettingsMatches(category.title, category.summary)) {
                    if (Tile(category, ImGui::GetContentRegionAvail().x)) Select(&category - categories.data() + 1);
                    found = true;
                }
                bool heading = false;
                for (const auto& row : category.rows) {
                    if (!Available(row) || !fusionui::SettingsMatches(row.label, row.help)) continue;
                    if (!heading) w::Heading(category.title);
                    heading = found = true;
                    DrawRow(*d, row);
                }
            }
            if (!found) w::Muted(i18n::Text("No matching vehicle settings."));
        } else if (selected_ == 0) {
            Overview();
        } else {
            const auto& category = categories[selected_ - 1];
            w::Title(category.title);
            const auto d = Store().LoadShared();
            if (category.rows.empty()) DrawBindings(*d);
            for (const auto& row : category.rows)
                if (Available(row)) DrawRow(*d, row);
        }
        ImGui::EndChild();
    }

private:
    void Select(std::size_t index)
    {
        selected_ = index;
        searching_ = false;
        resetScroll_ = true;
    }

    void Overview()
    {
        w::Title(i18n::Text("Vehicles"));
        const float width = ImGui::GetContentRegionAvail().x, gap = theme::Px(12);
        const int columns = width > theme::Px(760) ? 2 : 1;
        const float tile = columns == 2 ? (width - gap) / 2 : width;
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {gap, theme::Px(8)});
        std::size_t i = 0;
        for (const auto& category : Categories()) {
            if (columns == 2 && i % 2) ImGui::SameLine();
            ++i;
            if (Tile(category, tile)) Select(i);
        }
        ImGui::PopStyleVar();
        w::Muted(i18n::Text("Restart Fallout 4 after changing Vehicle health or Vehicles shield riders."));
    }

    std::size_t selected_ = 0;
    bool searching_ = false, resetScroll_ = false;
    std::uint32_t indexed_ = 0;
    std::string header_;
};
Page page;
}

CameraAdjustments CameraFor(const FormKey& model, bool select)
{
    if (select) {
        const auto it = std::ranges::find(cameraModels, model, &CameraModel::key);
        if (it != cameraModels.end()) cameraModel = static_cast<int>(it - cameraModels.begin());
    }
    const auto d = Store().LoadShared();
    const auto key = CameraKey(model);
    return {{kLateral.Read(*d, key), kDepth.Read(*d, key), kHeight.Read(*d, key)}, kFov.Read(*d, key)};
}

Settings Read(const Document& document)
{
    Settings settings;
    // TOML has nan and inf, which std::clamp passes through.
    const auto within = [&](const char* key, double fallback, double lo, double hi) {
        const double value = document.GetFloat("Vehicles", key, fallback);
        return static_cast<float>(std::isfinite(value) ? std::clamp(value, lo, hi) : fallback);
    };
    settings.passengers = document.GetBool("Vehicles", "bPassengers", true);
    settings.dogCart = document.GetBool("Vehicles", "bDogCart", true);
    settings.bikeAnimations = document.GetBool("Vehicles", "bBikeAnimations", true);
    settings.autoGarageDoors = document.GetBool("Vehicles", "bAutoGarageDoors", true);
    settings.vehicleTrader = document.GetBool("Vehicles", "bVehicleTrader", true);
    settings.vehicleTraderMarker = document.GetBool("Vehicles", "bVehicleTraderMarker", true);
    settings.health = document.GetBool("Vehicles", "bHealth", true);
    settings.healthNumbers = document.GetBool("Vehicles", "bHealthNumbers", true);
    settings.durability = static_cast<float>(document.GetFloat("Vehicles", "fDurability", 1.0));
    settings.rideHeight = within("fRideHeight", 0.0, 0.0, 30.0);
    settings.absorb = document.GetBool("Vehicles", "bAbsorbDamage", true);
    settings.autoEngine = document.GetBool("Vehicles", "bAutoEngine", true);
    settings.fuel = document.GetBool("Vehicles", "bFuel", true);
    fire::SetFuelLeaks(settings.fuel && document.GetBool("Vehicles", "bFuelLeaks", true));
    settings.autoScrapOil = document.GetBool("Vehicles", "bAutoScrapOil", true);
    settings.fuelUse = static_cast<float>(document.GetFloat("Vehicles", "fFuelUse", 1.0));
    settings.antifreeze = document.GetBool("Vehicles", "bAntifreeze", false);
    settings.ammo = document.GetBool("Vehicles", "bAmmo", true);
    settings.tankShells = document.GetBool("Vehicles", "bTankShells", true);
    settings.rollAssist = document.GetBool("Vehicles", "bRollAssist", true);
    settings.handling.skidding = document.GetBool("Vehicles", "bSkidding", true);
    settings.handling.burnouts = document.GetBool("Vehicles", "bBurnouts", true);
    settings.handling.rolling = document.GetBool("Vehicles", "bRollingBurnouts", false);
    settings.handling.donuts = document.GetBool("Vehicles", "bDonuts", false);
    settings.handling.drifting = document.GetBool("Vehicles", "bDrifting", false);
    settings.handling.assist = within("fDriftAssist", 0.5, 0.0, 1.0);
    settings.handling.surfaces = document.GetBool("Vehicles", "bSurfaceTraction", false);
    settings.tyreMarks = document.GetBool("Vehicles", "bTyreMarks", true);
    settings.groundDust = document.GetBool("Vehicles", "bGroundDust", true);
    settings.tankSparks = document.GetBool("Vehicles", "bTankSparks", true);
    settings.searchlightSweep = document.GetBool("Vehicles", "bSearchlightSweep", true);
    settings.groundEffects = within("fGroundEffects", 1.0, 0.0, 2.0);
    settings.criticalFire = within("fCriticalFire", 0.25, 0.0, 1.0);
    settings.shelterRadiation = within("fShelterRadiation", 0.5, 0.0, 1.0);
    settings.drunkDriving = document.GetBool("Vehicles", "bDrunkDriving", false);
    settings.hornAlert = document.GetString("Vehicles", "sHornAlert", "loud");
    settings.riderLooseness = within("fRiderLooseness", 1.0, 0.0, 2.0);
    settings.headSway = document.GetBool("Vehicles", "bHeadSway", true);
    settings.camera = document.GetString("Vehicles", "sCamera", "free_look");
    settings.smoothCamera = document.GetBool("Vehicles", "bSmoothCamera", true);
    settings.steadyChase = document.GetBool("Vehicles", "bSteadyChaseCamera", true);
    settings.showReticle = document.GetBool("Vehicles", "bShowReticle", true);
    settings.reticleStyle = document.GetString("Vehicles", "sReticleStyle", "auto");
    settings.controlsPanel = document.GetString("Vehicles", "sControlsPanel", "always");
    settings.classicHud = document.GetBool("Vehicles", "bClassicHud", false);
    settings.compassMarkers = document.GetBool("Vehicles", "bCompassMarkers", true);
    settings.gamepadLayout = document.GetString("Vehicles", "sGamepadLayout", "triggers");
    for (auto mode : {bindings::Land, bindings::Air, bindings::Sea}) {
        settings.controls[mode] = ReadProfile(document, mode);
        triggerLayout[mode] = settings.controls[mode].layout.value_or(PadLayoutOf(settings.gamepadLayout)) == PadLayout::kTriggers;
    }
    settings.ramDamage = within("fRamDamage", 1.0, 0.0, 5.0);
    settings.restoreCost = static_cast<float>(document.GetFloat("Vehicles", "fRestoreCost", 1.0));
    settings.precombinedWrecks = document.GetBool("Vehicles", "bPrecombinedWrecks", true);
    settings.hidePrecombinedWrecks = document.GetBool("Vehicles", "bHidePrecombinedWrecks", false);
    settings.restoreWrecks = document.GetString("Vehicles", "sRestoreWrecks", "all");
    settings.lootWrecks = document.GetBool("Vehicles", "bLootWrecks", true);
    settings.adaptiveHighSpeedLoading = document.GetBool("Vehicles", "devAdaptiveHighSpeedLoading", kAdaptiveHighSpeedLoadingDefault);
    settings.gradualSceneryRestoration = document.GetBool("Vehicles", "devGradualSceneryRestoration", kGradualSceneryRestorationDefault);
    settings.riderStunts = document.GetBool("Vehicles", "devRiderStunts", kRiderStuntsDefault);
    settings.rideGun = document.GetBool("Vehicles", "bMountedShooting", kRideGunDefault);
    settings.raiderBikers = document.GetBool("Vehicles", "bRaiderEncounters", kRaiderBikersDefault);
    settings.raiderFlares = document.GetBool("Vehicles", "devRaiderFlares", false);
    settings.vehicleParts = document.GetBool("Vehicles", "bVehiclePartDamage", kVehiclePartsDefault);
    settings.trackRepair = document.GetString("Vehicles", "sTrackRepair", "both");
    settings.passengerGuns = document.GetBool("Vehicles", "bCompanionShooting", kPassengerGunsDefault);
    settings.followerVoice = document.GetBool("Vehicles", "bFollowerVoice", true);
    settings.vehicleHealthBar = document.GetBool("Vehicles", "bEnemyVehicleHealthBar", kVehicleHealthBarDefault);
    settings.invulnerableAirship = document.GetBool("Vehicles", "bInvulnerableAirship", false);
    settings.resistances = document.GetBool("Vehicles", "bDamageResistances", false);
    settings.turretLock = document.GetBool("Vehicles", "bTurretLock", false);
    return settings;
}

void SetLogLevel(const Document& document)
{
    // from_str answers off for a name it does not know.
    const auto level = document.GetString("General", "sLogLevel", "info");
    const auto parsed = spdlog::level::from_str(level);
    fusionframework::log::Init("B21_Vehicles", parsed == spdlog::level::off && level != "off" ? spdlog::level::info : parsed);
}

void RegisterPage()
{
    (void)Store().Load();  // writes the shipped TOML on first run
    cameraModels = CameraModels();
    fusionui::Register(page, { .name = "B21_VehiclesSettings", .settings = true, .settingsLabel = "Vehicles",
                               .settingsIcon = "\xEF\x82\xAD" /* f0ad wrench */, .settingsCategory = "Fusion",
                               .settingsReset = [] { Store().Reset(); ApplyLive(); } });
    page.Index();
}

void RegisterControls()
{
    MoveTomlKeys();
    const auto group = i18n::Text("Vehicles");
    for (auto mode : {bindings::Land, bindings::Air, bindings::Sea})
        for (const auto& slot : bindings::slots) {
            if (!bindings::Bound(slot, mode)) continue;
            fusionui::keys::RegisterHandledHotkey(kKeyProvider, group.c_str(),
                { bindings::HotkeyId(mode, slot), ControlLabel(slot, mode, triggerLayout[mode]), bindings::ToHotkey(slot.key) },
                [slot = &slot, mode](fusionui::keys::Binding& binding) {
                    binding.label = ControlLabel(*slot, mode, triggerLayout[mode]);
                    binding.contexts = { "Gameplay" };
                    binding.conditions = mode == bindings::Land  ? i18n::Text("While driving a land vehicle.")
                                       : mode == bindings::Air ? i18n::Text("While flying an aircraft or airship.")
                                                               : i18n::Text("While steering a boat.");
                });
        }
}

void ReadKeys(bindings::Profile& profile, bindings::Mode mode)
{
    for (std::size_t i = 0; i < bindings::slots.size(); ++i)
        if (bindings::Bound(bindings::slots[i], mode))
            profile.keys[i] = bindings::FromHotkey(fusionui::keys::CurrentHotkey(kKeyProvider, bindings::HotkeyId(mode, bindings::slots[i]).c_str()).first);
}

bool RayCastWheels() { return Store().Load().GetBool("Vehicles", "bRayCastWheels", true); }
bool PaintCost() { return Store().Load().GetBool("Vehicles", "bPaintCost", true); }
bool ModifyAnywhere() { return Store().Load().GetBool("Vehicles", "bModifyAnywhere", false); }

namespace {
std::atomic<bool> imperial{};
std::atomic<ui::Game> hudGame{ui::Game::kFallout4};
std::atomic<std::uint8_t> hudScheme{};
std::atomic<std::uint32_t> hudHighlight{};
std::atomic<bool> hudWhite{};

// ReadFile, not LoadPluginToml, which warns on every read while Fusion HUD is absent.
void ReadUnits()
{
    const auto text = fusionframework::config::ReadFile(fusionframework::config::PluginTomlPath("FusionHUD"));
    const auto doc = Document::TryParse(text ? std::string_view(*text) : std::string_view{});
    imperial = text && vehicles::ImperialUnits(doc.GetString("Status", "sDistanceUnits", "metric"));
}

// The HUD asks every frame.
void ReadFusionHud()
{
    static std::atomic<std::int64_t> next{};
    const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
    if (now < next.load(std::memory_order_relaxed)) return;
    next = now + std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::seconds(1)).count();
    // Reading a file can take a second while the disk is busy loading what the vehicle drives into.
    static std::atomic<bool> reading{};
    static std::atomic<std::uint64_t> seen{~0ull};
    const auto revision = fusionframework::config::Revision();
    if (seen != revision && !reading.exchange(true)) std::thread([revision] {
        seen = revision;
        ReadUnits();
        reading = false;
    }).detach();
    const auto style = fusionui::gamestyle::Saved();
    const auto family = fusionui::modern::appearance::FamilyName(fusionui::gamestyle::Current().family);
    if (const auto game = ui::GameOf(family); hudGame.exchange(game) != game)
        spdlog::info("vehicles: the game style is {}; the vehicle menu and HUD follow", family);
    hudScheme = ui::ParseScheme(style.colorScheme);
    hudHighlight = ui::ParseHighlight(style.highlight);
    hudWhite = fusionui::gamestyle::StarfieldScheme(style.colorScheme);
}
}

bool ImperialUnits()
{
    ReadFusionHud();
    return imperial;
}

ui::Look HudLook()
{
    ReadFusionHud();
    auto look = ui::LookOf(hudGame, hudScheme, hudHighlight);
    look.white = hudWhite;
    return look;
}
}
