#include "pch.h"
#include "Settings.h"
#include "Ammo.h"
#include "Fuel.h"
#include "RepairRules.h"
#include "UiText.h"
#include "UiLook.h"
#include "VehicleRules.h"
#include "Vehicles.h"

#include "fusionframework/Config.h"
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

// Durability, fuel, ammo, the first-person view and the gamepad layout change at once, on the main thread that reads them.
void ApplyLive()
{
    F4SE::GetTaskInterface()->AddTask([] {
        const auto d = Store().Load();
        SetDurability(static_cast<float>(d.GetFloat("Vehicles", "fDurability", 1.0)));
        fuel::SetEnabled(d.GetBool("Vehicles", "bFuel", true));
        fuel::SetUse(static_cast<float>(d.GetFloat("Vehicles", "fFuelUse", 1.0)));
        ammo::SetEnabled(d.GetBool("Vehicles", "bAmmo", true));
        SetFirstPerson(d.GetBool("Vehicles", "bHeadSway", true), d.GetString("Vehicles", "sCamera", "free_look"),
                       d.GetBool("Vehicles", "bSmoothCamera", true));
        SetGamepadLayout(d.GetString("Vehicles", "sGamepadLayout", "triggers"));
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
    if (const int picked = w::Segmented("##hornAlert", kLabels, selected); picked >= 0 && picked != selected)
        Store().Update([&](Document& doc) { doc.Set("Vehicles", "sHornAlert", std::string(kHornAlerts[static_cast<std::size_t>(picked)])); });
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
    if (ImGui::IsItemDeactivatedAfterEdit()) Store().Update([&](Document& doc) { doc.Set("Vehicles", "fRiderLooseness", shown); });
    w::Muted(i18n::Text("How riders' bodies lag, sway and bounce with the vehicle in third person (and the head, with head sway on): 1 is each vehicle's own (lively on the motorcycle and dirt bike, subtle in cars), 0 holds them stiff."));
}

void RamDamage(const Document& d)
{
    static float shown = 1.0F;
    if (!ImGui::IsAnyItemActive()) shown = static_cast<float>(d.GetFloat("Vehicles", "fRamDamage", 1.0));
    w::Muted(i18n::Text("Ram damage"));
    w::SliderFloat("##ramDamage", shown, 0.0F, 5.0F, "%.2fx");
    if (ImGui::IsItemDeactivatedAfterEdit()) Store().Update([&](Document& doc) { doc.Set("Vehicles", "fRamDamage", shown); });
    w::Muted(i18n::Text("How much running someone over hurts. At 1x a car hit from about 15 km/h does some harm and at 70 km/h takes all their health; heavier vehicles hit harder, bikes softer. 0 only knocks them down."));
}

void CriticalFire(const Document& d)
{
    // As a percentage; the file keeps the share.
    static float shown = 25.0F;
    if (!ImGui::IsAnyItemActive()) shown = static_cast<float>(d.GetFloat("Vehicles", "fCriticalFire", 0.25) * 100.0);
    w::Muted(i18n::Text("Vehicles burn below"));
    w::SliderFloat("##criticalFire", shown, 0.0F, 50.0F, "%.0f%%");
    if (ImGui::IsItemDeactivatedAfterEdit()) Store().Update([&](Document& doc) { doc.Set("Vehicles", "fCriticalFire", shown / 100.0F); });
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
    if (ImGui::IsItemDeactivatedAfterEdit()) Store().Update([&](Document& doc) { doc.Set("Vehicles", "fRestoreCost", shown); });
    w::Muted(i18n::Text("Restore on a burned-out wreck in the world turns it into that working vehicle for two and a half full repairs' scrap, times this (plus Fusion Cores for some). A wreck built into the game's precombined meshes stays, and the vehicle is set down beside it."));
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
    if (const int picked = w::Segmented("##restoreWrecks", kLabels, selected); picked >= 0 && picked != selected)
        Store().Update([&](Document& doc) { doc.Set("Vehicles", "sRestoreWrecks", std::string(kValues[static_cast<std::size_t>(picked)])); });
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
    if (const int picked = w::Segmented("##logLevel", kLevels, selected); picked >= 0 && picked != selected)
        Store().Update([&](Document& doc) { doc.Set("General", "sLogLevel", std::string(kLevels[static_cast<std::size_t>(picked)])); });
}

class Page final : public fusionui::Client
{
public:
    void Draw(const fusionui::FrameContext&) override
    {
        ImGui::SetCursorPos({ theme::Px(24), theme::Px(20) });
        ImGui::BeginChild("vehiclesSettings", { -theme::Px(24), -theme::Px(16) });
        w::Title(i18n::Text("Vehicles"));
        w::Muted(i18n::Text("Durability, fuel, ammo, the gamepad layout and the repaint cost change at once; the rest the next time Fallout 4 starts."));
        const auto d = Store().Load();
        w::Heading(i18n::Text("Driving"));
        Toggle(d, "bPassengers", i18n::Text("Companion passengers").c_str(),
               i18n::Text("Your companions ride along in a vehicle's seats, or in its back.").c_str());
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
        CriticalFire(d);
        RestoreWrecks(d);
        RestoreCost(d);
        Toggle(d, "bPaintCost", i18n::Text("Repainting costs materials").c_str(),
               i18n::Text("Changing a vehicle's paint in its Customize menu takes 2 adhesive and 2 oil (junk counts for what it scraps into), once a visit to the menu. Off, repainting is free.").c_str());
        Toggle(d, "bLootWrecks", i18n::Text("Loot wrecks").c_str(),
               i18n::Text("Wrecks in the world can be searched for loot. Off, a wreck that cannot be restored shows no prompt.").c_str());
        Toggle(d, "bPrecombinedWrecks", i18n::Text("Precombined wrecks").c_str(),
               i18n::Text("Wrecks built into the game's precombined meshes can be salvaged and looted, though they stay in place when restored. Off, they show no prompt.").c_str());
        w::Heading(i18n::Text("General"));
        LogLevel(d);
        ImGui::EndChild();
    }
};
Page page;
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
