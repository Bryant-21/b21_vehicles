#include "pch.h"

#include "Ammo.h"
#include "Drink.h"
#include "Fire.h"
#include "Fuel.h"
#include "Garage.h"
#include "Loot.h"
#include "Mods.h"
#include "Owned.h"
#include "Pump.h"
#include "Repair.h"
#include "Settings.h"
#include "Shelter.h"
#include "Trajectory.h"
#include "UiText.h"
#include "VatsBridge.h"
#include "Vehicles.h"

#include "fusionframework/CoSave.h"
#include "fusionframework/Log.h"
#include "fusionframework/Require.h"
#include "fusionframework/Translations.h"
#include "fusionframework/WorkshopMenu.h"

extern "C" F4SE::PluginVersionData F4SEPlugin_Version;

namespace
{
    constexpr auto kName = "B21_Vehicles";

    vehicles::Settings settings;

    void ReadSettings()
    {
        // The level comes from the file itself, so its load is logged at info first.
        fusionframework::log::Init(kName);
        const auto document = vehicles::settings::Store().Load();
        settings = vehicles::settings::Read(document);
        vehicles::settings::SetLogLevel(document);
    }

    void OnMessage(F4SE::MessagingInterface::Message* a_message)
    {
        switch (a_message->type) {
        case F4SE::MessagingInterface::kGameDataReady:
            fusionframework::translations::Load("B21_Vehicles");
            if (a_message->data) {
                vehicles::settings::RegisterControls();
                vehicles::Load(settings);
                vehicles::shelter::Install();
                vehicles::drink::Install();
                if (!fusionframework::workshop::AddTab(0xC14, "B21_Vehicles.esp"))
                    spdlog::error("vehicles: no WorkshopMenuMain or Vehicles tab keyword; the workshop items have no tab");
                vehicles::settings::RegisterPage();
                vehicles::owned::Register();
                vehicles::repair::Register();
                vehicles::pump::Register();
                vehicles::loot::Register();
                vehicles::ammo::StockVendors();
                vehicles::pump::StockVendors();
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
        fusionframework::log::Init(kName);
        spdlog::error("{}", missing);
        return true;
    }
    vehicles::i18n::textSource = [](std::string_view english) { return fusionframework::translations::Text(english); };
    ReadSettings();
    vehicles::PublishApi();
    spdlog::info("{} {} loaded (runtime {:08X})", kName, REL::Version::unpack(F4SEPlugin_Version.pluginVersion).string(), a_f4se->RuntimeVersion().pack());
    fusionframework::cosave::Add(vehicles::fuel::CoSave());
    fusionframework::cosave::Add(vehicles::ammo::CoSave());
    fusionframework::cosave::Add(vehicles::LightsCoSave());
    fusionframework::cosave::Add(vehicles::VoyageCoSave());
    fusionframework::cosave::Add(vehicles::AirshipCoSave());
    fusionframework::cosave::Add(vehicles::InsideCoSave());
    fusionframework::cosave::Add(vehicles::FollowCoSave());
    fusionframework::cosave::Add(vehicles::GangCoSave());
    fusionframework::cosave::Add(vehicles::TeamOrdersCoSave());
    fusionframework::cosave::Add(vehicles::TraderCoSave());
    fusionframework::cosave::Add(vehicles::MooringsCoSave());
    fusionframework::cosave::Add(vehicles::FerriesCoSave());
    fusionframework::cosave::Add(vehicles::TowsCoSave());
    fusionframework::cosave::Add(vehicles::BerthsCoSave());
    fusionframework::cosave::Add(vehicles::owned::CoSave());
    fusionframework::cosave::Add(vehicles::garage::CoSave());
    fusionframework::cosave::Add(vehicles::mods::CoSave());
    fusionframework::cosave::Add(vehicles::fire::CoSave());
    fusionframework::cosave::Add(vehicles::shelter::CoSave());
    fusionframework::cosave::Add(vehicles::pump::CoSave());
    fusionframework::cosave::Add(vehicles::loot::CoSave());
    fusionframework::cosave::Add(vehicles::vats::CoSave());
    if (!fusionframework::cosave::Register('BVEH')) spdlog::error("no co-save: vehicles' fusion cores and paint jobs are not saved");
    auto* messaging = F4SE::GetMessagingInterface();
    if (!messaging || !messaging->RegisterListener(OnMessage)) spdlog::error("no MessagingInterface; Fusion Vehicles is inactive");
    return true;
}
