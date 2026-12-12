#include "pch.h"

#include "Ammo.h"
#include "Fire.h"
#include "Fuel.h"
#include "Garage.h"
#include "Loot.h"
#include "Owned.h"
#include "Pump.h"
#include "Repair.h"
#include "Settings.h"
#include "Trajectory.h"
#include "UiText.h"
#include "Vehicles.h"

#include "fusionframework/CoSave.h"
#include "fusionframework/Log.h"
#include "fusionframework/PluginToml.h"
#include "fusionframework/Require.h"
#include "fusionframework/Translations.h"
#include "fusionframework/WorkshopMenu.h"

extern "C" F4SE::PluginVersionData F4SEPlugin_Version;

namespace
{
    constexpr auto kName = "B21_Vehicles";

    vehicles::Settings settings;

    void InitLog(std::string_view level)
    {
        // from_str answers off for a name it does not know.
        const auto parsed = spdlog::level::from_str(std::string(level));
        fusionframework::log::Init(kName, parsed == spdlog::level::off && level != "off" ? spdlog::level::info : parsed);
    }

    void ReadSettings()
    {
        // The level comes from the file itself, so its load is logged at info first.
        InitLog("info");
        const auto document = fusionframework::config::LoadPluginToml(kName);
        // TOML has nan and inf, which std::clamp passes through.
        const auto within = [&](const char* key, double fallback, double lo, double hi) {
            const double value = document.GetFloat("Vehicles", key, fallback);
            return static_cast<float>(std::isfinite(value) ? std::clamp(value, lo, hi) : fallback);
        };
        settings.passengers = document.GetBool("Vehicles", "bPassengers", true);
        settings.health = document.GetBool("Vehicles", "bHealth", true);
        settings.durability = static_cast<float>(document.GetFloat("Vehicles", "fDurability", 1.0));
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
        settings.gamepadLayout = document.GetString("Vehicles", "sGamepadLayout", "triggers");
        settings.ramDamage = within("fRamDamage", 1.0, 0.0, 5.0);
        settings.restoreCost = static_cast<float>(document.GetFloat("Vehicles", "fRestoreCost", 1.0));
        settings.precombinedWrecks = document.GetBool("Vehicles", "bPrecombinedWrecks", true);
        settings.restoreWrecks = document.GetString("Vehicles", "sRestoreWrecks", "all");
        settings.lootWrecks = document.GetBool("Vehicles", "bLootWrecks", true);
        InitLog(document.GetString("General", "sLogLevel", "info"));
    }

    void OnMessage(F4SE::MessagingInterface::Message* a_message)
    {
        switch (a_message->type) {
        case F4SE::MessagingInterface::kGameDataReady:
            fusionframework::translations::Load("B21_Vehicles");
            if (a_message->data) {
                vehicles::Load(settings);
                if (!fusionframework::workshop::AddTab(0xC14, "B21_Vehicles.esp"))
                    spdlog::error("vehicles: no WorkshopMenuMain or Vehicles tab keyword; the workshop items have no tab");
                vehicles::settings::RegisterPage();
                vehicles::owned::Register();
                vehicles::repair::Register();
                vehicles::pump::Register();
                vehicles::loot::Register();
            }
            break;
        case F4SE::MessagingInterface::kPreSaveGame:
            vehicles::Park();
            break;
        case F4SE::MessagingInterface::kPreLoadGame:
            vehicles::Reset();
            break;
        case F4SE::MessagingInterface::kNewGame:
            vehicles::Reset();
            vehicles::trajectory::Hide();
            break;
        default:
            break;
        }
    }
}

// Old-gen (1.10.163) loader path; AE F4SE reads the version data instead.
F4SE_EXPORT bool F4SEAPI F4SEPlugin_Query(const F4SE::QueryInterface* a_f4se, F4SE::PluginInfo* a_info)
{
    if (!a_f4se || !a_info || a_f4se->IsEditor()) return false;
    if (a_f4se->RuntimeVersion() != F4SE::RUNTIME_1_10_163) return false;
    a_info->infoVersion = F4SE::PluginInfo::kVersion;
    a_info->name = kName;
    a_info->version = F4SEPlugin_Version.pluginVersion;
    return true;
}

F4SE_PLUGIN_LOAD(const F4SE::LoadInterface* a_f4se)
{
    F4SE::Init(a_f4se, {.log = false});
    // Nothing else is registered when FusionFramework.dll is missing or too old.
    if (const auto missing = fusionframework::require::Check("Fusion Vehicles", {fusionframework::require::kFramework});
        !missing.empty()) {
        InitLog("info");
        spdlog::error("{}", missing);
        return true;
    }
    vehicles::i18n::textSource = [](std::string_view english) { return fusionframework::translations::Text(english); };
    ReadSettings();
    spdlog::info("{} {} loaded (runtime {:08X})", kName, REL::Version::unpack(F4SEPlugin_Version.pluginVersion).string(), a_f4se->RuntimeVersion().pack());
    fusionframework::cosave::Add(vehicles::fuel::CoSave());
    fusionframework::cosave::Add(vehicles::ammo::CoSave());
    fusionframework::cosave::Add(vehicles::LightsCoSave());
    fusionframework::cosave::Add(vehicles::VoyageCoSave());
    fusionframework::cosave::Add(vehicles::AirshipCoSave());
    fusionframework::cosave::Add(vehicles::InsideCoSave());
    fusionframework::cosave::Add(vehicles::MooringsCoSave());
    fusionframework::cosave::Add(vehicles::BerthsCoSave());
    fusionframework::cosave::Add(vehicles::owned::CoSave());
    fusionframework::cosave::Add(vehicles::garage::CoSave());
    fusionframework::cosave::Add(vehicles::fire::CoSave());
    fusionframework::cosave::Add(vehicles::pump::CoSave());
    fusionframework::cosave::Add(vehicles::loot::CoSave());
    if (!fusionframework::cosave::Register('BVEH')) spdlog::error("no co-save: vehicles' fusion cores and paint jobs are not saved");
    auto* messaging = F4SE::GetMessagingInterface();
    if (!messaging || !messaging->RegisterListener(OnMessage)) spdlog::error("no MessagingInterface; Fusion Vehicles is inactive");
    return true;
}
