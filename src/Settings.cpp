#include "pch.h"
#include "Settings.h"
#include "Ammo.h"
#include "Fuel.h"
#include "HealthBar.h"
#include "RepairRules.h"
#include "UiText.h"
#include "UiLook.h"
#include "VehicleRules.h"
#include "Vehicles.h"

#include "fusionframework/Config.h"
#include "fusionframework/Log.h"
#include "fusionframework/PluginToml.h"
#include "fusionui/FusionUI.h"
#include "fusionui/GameStyle.h"
#include "fusionui/modern/AppearanceCodec.h"
#include "fusionui/modern/Theme.h"
#include "fusionui/modern/Widgets.h"

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>

namespace vehicles::settings {
namespace {
namespace theme = fusionui::modern::theme;
namespace w = fusionui::modern::w;
using fusionframework::config::Document;

constexpr unsigned char kShipped[] = {
#include "B21_Vehicles.toml.h"
};
const std::string_view kShippedText{ reinterpret_cast<const char*>(kShipped), sizeof(kShipped) };

fusionframework::config::Store& Store()
{
    static fusionframework::config::Store store{ fusionframework::config::PluginTomlPath("B21_Vehicles"), kShippedText };
    return store;
}

// Health and shielding install their hooks at the start of the game; the rest changes at once, on the main thread that reads it.
void ApplyLive()
{
    F4SE::GetTaskInterface()->AddTask([] {
        const auto document = Store().Load();
        Apply(Read(document));
        SetLogLevel(document);
    });
}

void Toggle(const Document& d, const char* key, const char* label, const char* note, bool fallback = true)
{
    const bool on = d.GetBool("Vehicles", key, fallback);
    if (w::Switch(label, on)) {
        Store().Update([&](Document& doc) { doc.Set("Vehicles", key, !on); });
        ApplyLive();
    }
    w::Muted(note);
}

void HornAlert(const Document& d)
{
    constexpr std::array<const char*, kHornAlerts.size()> kLabels{ "Off", "Quiet", "Normal", "Loud", "Very loud" };
    const auto current = d.GetString("Vehicles", "sHornAlert", "loud");
    int selected = -1;
    for (int i = 0; i < static_cast<int>(kHornAlerts.size()); ++i)
        if (current == kHornAlerts[static_cast<std::size_t>(i)]) selected = i;
    w::Muted(i18n::Text("Horns alert enemies"));
    if (const int picked = w::Segmented("##hornAlert", kLabels, selected); picked >= 0 && picked != selected) {
        Store().Update([&](Document& doc) { doc.Set("Vehicles", "sHornAlert", std::string(kHornAlerts[static_cast<std::size_t>(picked)])); });
        ApplyLive();
    }
    w::Muted(i18n::Text("A honk is heard by hostiles near enough, as a gunshot is (Loud, most guns' level); Very loud carries further."));
}

void GamepadLayout(const Document& d)
{
    constexpr std::array<const char*, 2> kValues{ "standard", "triggers" };
    constexpr std::array<const char*, 2> kLabels{ "Standard", "Triggers" };
    const int selected = d.GetString("Vehicles", "sGamepadLayout", "triggers") == "standard" ? 0 : 1;
    w::Muted(i18n::Text("Gamepad layout"));
    if (const int picked = w::Segmented("##gamepadLayout", kLabels, selected); picked >= 0 && picked != selected) {
        Store().Update([&](Document& doc) { doc.Set("Vehicles", "sGamepadLayout", std::string(kValues[static_cast<std::size_t>(picked)])); });
        ApplyLive();
    }
    w::Muted(i18n::Text("Triggers: RT accelerates and LT brakes, then reverses (ground vehicles, boats, planes); in a vertibird or airship RT takes off and climbs, LT descends. Fire moves to RB, aim to LB, the handbrake to Y."));
}

void Camera(const Document& d)
{
    constexpr std::array<const char*, 3> kValues{ "free_cam", "fixed_cam", "free_look" };
    constexpr std::array<const char*, 3> kLabels{ "Free Cam", "Fixed Cam", "Free Look" };
    const int selected = static_cast<int>(CameraModeOf(d.GetString("Vehicles", "sCamera", "free_look")));
    w::Muted(i18n::Text("First-person camera"));
    if (const int picked = w::Segmented("##camera", kLabels, selected); picked >= 0 && picked != selected) {
        Store().Update([&](Document& doc) { doc.Set("Vehicles", "sCamera", std::string(kValues[static_cast<std::size_t>(picked)])); });
        ApplyLive();
    }
    w::Muted(i18n::Text("Free Cam: stays level and looks around freely. Fixed Cam: tilts with the vehicle and faces ahead; hold aim or fire to look around. Free Look: tilts with the vehicle and looks around freely."));
}

void RiderLooseness(const Document& d)
{
    // The slider edits its own copy and the file is written once, when it is let go.
    static float shown = 1.0F;
    if (!ImGui::IsAnyItemActive()) shown = static_cast<float>(d.GetFloat("Vehicles", "fRiderLooseness", 1.0));
    w::Muted(i18n::Text("Rider looseness"));
    w::SliderFloat("##riderLooseness", shown, 0.0F, 2.0F, "%.2f");
    if (ImGui::IsItemDeactivatedAfterEdit()) {
        Store().Update([&](Document& doc) { doc.Set("Vehicles", "fRiderLooseness", shown); });
        ApplyLive();
    }
    w::Muted(i18n::Text("How riders' bodies lag, sway and bounce with the vehicle in third person (and the head, with head sway on): 1 is each vehicle's own (lively on the motorcycle and dirt bike, subtle in cars), 0 holds them stiff."));
}

void RamDamage(const Document& d)
{
    static float shown = 1.0F;
    if (!ImGui::IsAnyItemActive()) shown = static_cast<float>(d.GetFloat("Vehicles", "fRamDamage", 1.0));
    w::Muted(i18n::Text("Ram damage"));
    w::SliderFloat("##ramDamage", shown, 0.0F, 5.0F, "%.2fx");
    if (ImGui::IsItemDeactivatedAfterEdit()) {
        Store().Update([&](Document& doc) { doc.Set("Vehicles", "fRamDamage", shown); });
        ApplyLive();
    }
    w::Muted(i18n::Text("How much running someone over hurts. At 1x a car hit from about 15 km/h does some harm and at 70 km/h takes all their health; heavier vehicles hit harder, bikes softer. 0 only knocks them down."));
}

void CriticalFire(const Document& d)
{
    // As a percentage; the file keeps the share.
    static float shown = 25.0F;
    if (!ImGui::IsAnyItemActive()) shown = static_cast<float>(d.GetFloat("Vehicles", "fCriticalFire", 0.25) * 100.0);
    w::Muted(i18n::Text("Vehicles burn below"));
    w::SliderFloat("##criticalFire", shown, 0.0F, 50.0F, "%.0f%%");
    if (ImGui::IsItemDeactivatedAfterEdit()) {
        Store().Update([&](Document& doc) { doc.Set("Vehicles", "fCriticalFire", shown / 100.0F); });
        ApplyLive();
    }
    w::Muted(i18n::Text("With vehicle health on, a vehicle this badly damaged catches fire, parked or driven, until it is repaired. Under 20% it burns down to a wreck. 0 turns the fires off."));
}

void Durability(const Document& d)
{
    static float shown = 1.0F;
    if (!ImGui::IsAnyItemActive()) shown = static_cast<float>(d.GetFloat("Vehicles", "fDurability", 1.0));
    w::Muted(i18n::Text("Durability"));
    w::SliderFloat("##durability", shown, 0.25F, 10.0F, "x%.2f");
    if (ImGui::IsItemDeactivatedAfterEdit()) {
        Store().Update([&](Document& doc) { doc.Set("Vehicles", "fDurability", shown); });
        ApplyLive();
    }
    w::Muted(i18n::Text("How much damage every vehicle stands: at x2.00 hits and crashes hurt it half as much. A vehicle on fire burns as fast either way."));
}

void RideHeight(const Document& d)
{
    static float shown = 0.0F;
    if (!ImGui::IsAnyItemActive()) shown = static_cast<float>(d.GetFloat("Vehicles", "fRideHeight", 0.0));
    w::Muted(i18n::Text("Ride height"));
    w::SliderFloat("##rideHeight", shown, 0.0F, kMaxRideHeightCm, "+%.0f cm");
    if (ImGui::IsItemDeactivatedAfterEdit()) {
        Store().Update([&](Document& doc) { doc.Set("Vehicles", "fRideHeight", shown); });
        ApplyLive();
    }
    w::Muted(i18n::Text("How many centimeters higher your car, truck or bus rides on its wheels, to clear rocks and curbs. The higher it rides, the easier it rolls over. Motorcycles, bicycles, tracked vehicles and trucks with a trailer stay as they are, and a parked vehicle sits at its normal height."));
}

void FuelUse(const Document& d)
{
    static float shown = 1.0F;
    if (!ImGui::IsAnyItemActive()) shown = static_cast<float>(d.GetFloat("Vehicles", "fFuelUse", 1.0));
    w::Muted(i18n::Text("Fuel use"));
    w::SliderFloat("##fuelUse", shown, 0.1F, 5.0F, "x%.2f");
    if (ImGui::IsItemDeactivatedAfterEdit()) {
        Store().Update([&](Document& doc) { doc.Set("Vehicles", "fFuelUse", shown); });
        ApplyLive();
    }
    w::Muted(i18n::Text("How fast every vehicle burns its fuel: x0.50 makes it last twice as long, x2.00 half as long."));
}

void RestoreCost(const Document& d)
{
    static float shown = 1.0F;
    if (!ImGui::IsAnyItemActive()) shown = static_cast<float>(d.GetFloat("Vehicles", "fRestoreCost", 1.0));
    w::Muted(i18n::Text("Wreck restore cost"));
    w::SliderFloat("##restoreCost", shown, repair::kMinRestoreScale, repair::kMaxRestoreScale, "x%.2f");
    if (ImGui::IsItemDeactivatedAfterEdit()) {
        Store().Update([&](Document& doc) { doc.Set("Vehicles", "fRestoreCost", shown); });
        ApplyLive();
    }
    w::Muted(i18n::Text("Restore on a burned-out wreck in the world turns it into that working vehicle for two full repairs' scrap, times this (plus Fusion Cores for some). A wreck built into the game's precombined meshes stays, and the vehicle is set down beside it."));
}

void RestoreWrecks(const Document& d)
{
    constexpr std::array<const char*, 3> kValues{ "all", "bikes", "none" };
    constexpr std::array<const char*, 3> kLabels{ "All", "Bikes only", "None" };
    const auto current = d.GetString("Vehicles", "sRestoreWrecks", "all");
    int selected = 0;
    for (int i = 0; i < static_cast<int>(kValues.size()); ++i)
        if (current == kValues[static_cast<std::size_t>(i)]) selected = i;
    w::Muted(i18n::Text("Wrecks that can be restored"));
    if (const int picked = w::Segmented("##restoreWrecks", kLabels, selected); picked >= 0 && picked != selected) {
        Store().Update([&](Document& doc) { doc.Set("Vehicles", "sRestoreWrecks", std::string(kValues[static_cast<std::size_t>(picked)])); });
        ApplyLive();
    }
    w::Muted(i18n::Text("Which burned-out wrecks in the world Restore turns into working vehicles: all, only the motorcycles, dirt bike, bicycles and tricycle, or none."));
}

void LogLevel(const Document& d)
{
    constexpr std::array<const char*, 6> kLevels{ "trace", "debug", "info", "warn", "error", "off" };
    const auto current = d.GetString("General", "sLogLevel", "info");
    int selected = -1;
    for (int i = 0; i < static_cast<int>(kLevels.size()); ++i)
        if (current == kLevels[static_cast<std::size_t>(i)]) selected = i;
    w::Muted(i18n::Text("Log level (B21_Vehicles.log)"));
    if (const int picked = w::Segmented("##logLevel", kLevels, selected); picked >= 0 && picked != selected) {
        Store().Update([&](Document& doc) { doc.Set("General", "sLogLevel", std::string(kLevels[static_cast<std::size_t>(picked)])); });
        ApplyLive();
    }
}

class Page final : public fusionui::Client
{
public:
    void Draw(const fusionui::FrameContext&) override
    {
        ImGui::SetCursorPos({ theme::Px(24), theme::Px(20) });
        ImGui::BeginChild("vehiclesSettings", { -theme::Px(24), -theme::Px(16) });
        w::Title(i18n::Text("Vehicles"));
        w::Muted(i18n::Text("Vehicle health and Vehicles shield riders change the next time Fallout 4 starts; everything else changes at once."));
        const auto d = Store().Load();
        w::Heading(i18n::Text("Driving"));
        Toggle(d, "bPassengers", i18n::Text("Companion passengers").c_str(),
               i18n::Text("Your companions ride along in a vehicle's seats, or in its back. Changes the next time you get in.").c_str());
        Toggle(d, "bDogCart", i18n::Text("Dogmeat's cart").c_str(),
               i18n::Text("A dog companion rides in a cart behind your motorcycle or moped. Off, it runs along and no cart is hitched. Changes the next time you get on.").c_str());
        Toggle(d, "bBikeAnimations", i18n::Text("Get on and off bikes with animations").c_str(),
               i18n::Text("You walk up to a motorcycle or bicycle, sit down and stand up again. Off, you are on or off it at once, as with every other vehicle.").c_str());
        Toggle(d, "bAutoGarageDoors", i18n::Text("Garage doors open by themselves").c_str(),
               i18n::Text("A garage's big door opens when someone comes near and shuts behind them. Off, you open and shut it yourself, on foot. It never shuts on a vehicle.").c_str());
        Toggle(d, "bHealth", i18n::Text("Vehicle health").c_str(),
               i18n::Text("Gunfire, explosions and hard crashes wear a vehicle down; at 0 it blows up.").c_str());
        Durability(d);
        Toggle(d, "bAbsorbDamage", i18n::Text("Vehicles shield riders").c_str(),
               i18n::Text("With vehicle health on, a vehicle takes the damage meant for you and your passenger: all of it in a closed cab, part of it on an open seat (a motorcycle, a jet ski).").c_str());
        Toggle(d, "bFuel", i18n::Text("Fuel").c_str(),
               i18n::Text("Vehicles run on Coolant from your inventory (the tank, APC, vertibirds and jets on a fusion core, the motorcycles, tractors and forklift on Oil); without it the engine is dead. Coolant pumps give some once a day. Off, no vehicle needs fuel.").c_str());
        FuelUse(d);
        Toggle(d, "bAmmo", i18n::Text("Limited ammo").c_str(),
               i18n::Text("Vehicle guns load rounds from your inventory (the APC's 5.56 and cannonballs, the tank's cannonballs). Off, every vehicle's guns have unlimited ammo.").c_str());
        Toggle(d, "bRollAssist", i18n::Text("Roll-over assist").c_str(),
               i18n::Text("Vehicles resist rolling over and level themselves in the air, so jumps land on the wheels.").c_str());
        RideHeight(d);
        Toggle(d, "bRayCastWheels", i18n::Text("Ray-cast wheels").c_str(),
               i18n::Text("One ray down from each hub instead of the whole tyre: rock faces and kerbs never push a wheel back. A vehicle's catalog can override it. Takes effect the next time you get in.").c_str());
        Toggle(d, "bTyreMarks", i18n::Text("Tyre marks").c_str(),
               i18n::Text("Skidding wheels leave marks: dark on roads, ruts on dirt; they fade after about a minute and a half.").c_str());
        HornAlert(d);
        GamepadLayout(d);
        RiderLooseness(d);
        RamDamage(d);
        Toggle(d, "bHeadSway", i18n::Text("First-person head sway").c_str(),
               i18n::Text("In first person your head lags, nods and leans a little with the vehicle's braking, speeding up, turns and bumps. Rider looseness sets how lively it is.").c_str(), true);
        Camera(d);
        Toggle(d, "bSmoothCamera", i18n::Text("Smooth first-person camera").c_str(),
               i18n::Text("In first person the camera follows hills and leans but not every small bump. Off, it moves exactly with the vehicle.").c_str());
        Toggle(d, "bShowReticle", i18n::Text("Aiming reticle").c_str(),
               i18n::Text("A mark shows where a vehicle's guns, or your raised pistol, will hit. Off, it never shows; the guns still aim where you look.").c_str());
        CriticalFire(d);
        RestoreWrecks(d);
        RestoreCost(d);
        Toggle(d, "bPaintCost", i18n::Text("Repainting costs materials").c_str(),
               i18n::Text("Changing a vehicle's paint at a garage takes 2 adhesive and 2 oil (junk counts for what it scraps into). Off, repainting is free.").c_str());
        Toggle(d, "bLootWrecks", i18n::Text("Loot wrecks").c_str(),
               i18n::Text("Wrecks in the world can be searched for loot. Off, a wreck that cannot be restored shows no prompt.").c_str());
        Toggle(d, "bPrecombinedWrecks", i18n::Text("Precombined wrecks").c_str(),
               i18n::Text("Wrecks built into the game's precombined meshes can be salvaged and looted, though they stay in place when restored. Off, they show no prompt.").c_str());
        w::Heading(i18n::Text("Early features"));
        Toggle(d, "bRideGun", i18n::Text("Shoot your own pistol while riding").c_str(),
               i18n::Text("Early and unfinished. On motorcycles, bicycles and other open seats, aim or fire to raise the pistol you carry and shoot it one-handed. Pistols only.").c_str(), kRideGunDefault);
        Toggle(d, "bPassengerGuns", i18n::Text("Companions shoot from their seats").c_str(),
               i18n::Text("Early and unfinished. In a fight, companions on open seats (motorcycles, sidecars, golf carts) shoot the pistol they have equipped at your enemies. Pistols only.").c_str(), kPassengerGunsDefault);
        Toggle(d, "bRaiderBikers", i18n::Text("Raider bikers").c_str(),
               i18n::Text("Early and unfinished. Now and then, outdoors in the Commonwealth and away from settlements, two to four raiders ride in on motorcycles and an armed monowheel and shoot at you.").c_str(), kRaiderBikersDefault);
        if (w::Button(i18n::Text("Spawn a bike gang").c_str(), d.GetBool("Vehicles", "bRaiderBikers", kRaiderBikersDefault)))
            F4SE::GetTaskInterface()->AddTask([] { SpawnGang(); });
        w::Muted(i18n::Text("Puts four raider bikers right in front of you once you close the menus, the last on the armed monowheel. Outdoors only, with Raider bikers on.").c_str());
        Toggle(d, "bVehicleParts", i18n::Text("Shoot vehicle parts off").c_str(),
               i18n::Text("Early and unfinished. Shots can take off wheels, wings and rotors, yours too, and VATS can target a vehicle someone else drives. A repair puts the parts back. Needs vehicle health on.").c_str(), kVehiclePartsDefault);
        Toggle(d, "bVehicleHealthBar", i18n::Text("Health bar for enemy vehicles").c_str(),
               i18n::Text("Early and unfinished. While an enemy's health bar shows and they are on a vehicle, its health shows under theirs. Needs vehicle health on.").c_str(), kVehicleHealthBarDefault);
        Toggle(d, "bOwnVehicleHealthBar", i18n::Text("Health bar for your own vehicle").c_str(),
               i18n::Text("The health of the vehicle you drive or ride also shows under your own health bar. Needs Fusion HUD and vehicle health on.").c_str(), kOwnVehicleHealthBarDefault);
        w::Heading(i18n::Text("General"));
        LogLevel(d);
        ImGui::EndChild();
    }
};
Page page;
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
    settings.health = document.GetBool("Vehicles", "bHealth", true);
    settings.durability = static_cast<float>(document.GetFloat("Vehicles", "fDurability", 1.0));
    settings.rideHeight = within("fRideHeight", 0.0, 0.0, 30.0);
    settings.absorb = document.GetBool("Vehicles", "bAbsorbDamage", true);
    settings.fuel = document.GetBool("Vehicles", "bFuel", true);
    settings.fuelUse = static_cast<float>(document.GetFloat("Vehicles", "fFuelUse", 1.0));
    settings.ammo = document.GetBool("Vehicles", "bAmmo", true);
    settings.rollAssist = document.GetBool("Vehicles", "bRollAssist", true);
    settings.tyreMarks = document.GetBool("Vehicles", "bTyreMarks", true);
    settings.criticalFire = within("fCriticalFire", 0.25, 0.0, 1.0);
    settings.hornAlert = document.GetString("Vehicles", "sHornAlert", "loud");
    settings.riderLooseness = within("fRiderLooseness", 1.0, 0.0, 2.0);
    settings.headSway = document.GetBool("Vehicles", "bHeadSway", true);
    settings.camera = document.GetString("Vehicles", "sCamera", "free_look");
    settings.smoothCamera = document.GetBool("Vehicles", "bSmoothCamera", true);
    settings.showReticle = document.GetBool("Vehicles", "bShowReticle", true);
    settings.gamepadLayout = document.GetString("Vehicles", "sGamepadLayout", "triggers");
    settings.ramDamage = within("fRamDamage", 1.0, 0.0, 5.0);
    settings.restoreCost = static_cast<float>(document.GetFloat("Vehicles", "fRestoreCost", 1.0));
    settings.precombinedWrecks = document.GetBool("Vehicles", "bPrecombinedWrecks", true);
    settings.restoreWrecks = document.GetString("Vehicles", "sRestoreWrecks", "all");
    settings.lootWrecks = document.GetBool("Vehicles", "bLootWrecks", true);
    settings.rideGun = document.GetBool("Vehicles", "bRideGun", kRideGunDefault);
    settings.raiderBikers = document.GetBool("Vehicles", "bRaiderBikers", kRaiderBikersDefault);
    settings.vehicleParts = document.GetBool("Vehicles", "bVehicleParts", kVehiclePartsDefault);
    settings.passengerGuns = document.GetBool("Vehicles", "bPassengerGuns", kPassengerGunsDefault);
    settings.vehicleHealthBar = document.GetBool("Vehicles", "bVehicleHealthBar", kVehicleHealthBarDefault);
    settings.ownVehicleHealthBar = document.GetBool("Vehicles", "bOwnVehicleHealthBar", kOwnVehicleHealthBarDefault);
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
    fusionui::Register(page, { .name = "B21_VehiclesSettings", .settings = true, .settingsLabel = "Vehicles",
                               .settingsIcon = "\xEF\x82\xAD" /* f0ad wrench */, .settingsCategory = "B21",
                               .settingsReset = [] { Store().Reset(); ApplyLive(); } });
}

bool RayCastWheels() { return Store().Load().GetBool("Vehicles", "bRayCastWheels", true); }
bool PaintCost() { return Store().Load().GetBool("Vehicles", "bPaintCost", true); }

namespace {
std::atomic<bool> imperial{};
std::atomic<ui::Game> hudGame{ui::Game::kFallout4};
std::atomic<std::uint8_t> hudScheme{};
std::atomic<std::uint32_t> hudHighlight{};
std::atomic<bool> hudWhite{};

// The HUD asks every frame. ReadFile, not LoadPluginToml, which warns on every read while Fusion HUD is absent.
void ReadFusionHud()
{
    static std::atomic<std::int64_t> next{};
    const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
    if (now < next.load(std::memory_order_relaxed)) return;
    next = now + std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::seconds(1)).count();
    // A stat a second: the file is read and parsed only when it changed (gamestyle::Saved keeps its own cache).
    static std::atomic<std::int64_t> readAt{};
    const auto path = fusionframework::config::PluginTomlPath("FusionHUD");
    std::error_code error;
    const auto written = std::filesystem::last_write_time(path, error).time_since_epoch().count();
    if (error) {
        readAt = 0;
        imperial = false;
    } else if (readAt.exchange(written) != written) {
        const auto text = fusionframework::config::ReadFile(path);
        const auto doc = Document::TryParse(text ? std::string_view(*text) : std::string_view{});
        imperial = text && vehicles::ImperialUnits(doc.GetString("Status", "sDistanceUnits", "metric"));
    }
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
