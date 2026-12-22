#include "pch.h"

#include "Fleet.h"

#include "Fuel.h"
#include "Garage.h"
#include "Owned.h"
#include "UiText.h"
#include "Vehicles.h"

#include "fusionhud/Abi.h"

#include <atomic>
#include <format>
#include <memory>
#include <string>
#include <vector>

namespace vehicles::fleet {
namespace {
constexpr std::string_view kTab = "fleet";

struct Line {
    std::string text;
    float meter = -1;
};
struct Row {
    std::uint32_t id;
    std::string name;
    std::vector<Line> lines;
};

// Fusion HUD polls on the UI thread. Only the game thread may resolve the player's vehicles.
std::atomic<std::shared_ptr<const std::vector<Row>>> snapshot;
std::atomic_flag pending;

std::string Location(const RE::TESObjectREFR& vehicle)
{
    if (Stored(vehicle)) return StoredWhere(vehicle);
    const auto* cell = vehicle.GetParentCell();
    if (!cell) return i18n::Text("Unknown");
    const auto where = WhereFrom(RE::PlayerCharacter::GetSingleton(), vehicle);
    const auto withDistance = [&](const char* name) {
        return name && *name && name != where ? std::format("{} ({})", name, where) : where;
    };
    for (const auto* place = vehicle.GetCurrentLocation(); place; place = place->parentLoc)
        if (const char* name = place->GetFullName(); name && *name) return withDistance(name);
    return withDistance(!cell->IsInterior() && cell->worldSpace ? cell->worldSpace->GetFullName() : cell->GetFullName());
}

Row Describe(RE::TESObjectREFR& vehicle, const Config& config)
{
    Row row{vehicle.GetFormID(), garage::DisplayName(vehicle), {}};
    if (row.name.empty()) row.name = i18n::Text("Vehicle");
    const auto add = [&](const std::string& label, const std::string& value, float meter = -1.0F) {
        row.lines.push_back({std::format("{}  {}", label, value), meter});
    };
    add(i18n::Text("Location"), Location(vehicle));
    if (const auto health = Condition(vehicle))
        add(i18n::Text("Condition"), *health > 0 ? i18n::Format("{:.0f}%", *health * 100) : IsCreature(config) ? i18n::Text("Downed") : i18n::Text("Wrecked"), *health);
    else add(i18n::Text("Condition"), i18n::Text("Off"));
    if (!config.fuel) add(i18n::Text("Fuel"), i18n::Text("None"));
    else if (const auto charge = fuel::Shown(vehicle))
        add(i18n::Text("Fuel"), std::format("{}  {:.0f}%", i18n::Text(fuel::MeterName(config)), *charge * 100), static_cast<float>(*charge));
    else add(i18n::Text("Fuel"), i18n::Text("Off"));
    if (config.trunk > 0) {
        const auto weight = vehicle.GetWeightInContainer();
        add(i18n::Text("Cargo"), std::format("{:.1f} / {:.0f}", weight, config.trunk), weight / config.trunk);
    } else add(i18n::Text("Cargo"), i18n::Text("None"));
    std::string crew;
    for (const auto& name : FleetCrew(vehicle)) {
        if (!crew.empty()) crew += ", ";
        crew += name;
    }
    add(i18n::Text("Crew"), crew.empty() ? i18n::Text("None") : crew);
    return row;
}

void RequestRefresh()
{
    if (pending.test_and_set()) return;
    F4SE::GetTaskInterface()->AddTask([] {
        auto rows = std::make_shared<std::vector<Row>>();
        for (const auto id : owned::Ids()) {
            auto* vehicle = RE::TESForm::GetFormByID<RE::TESObjectREFR>(id);
            if (vehicle && vehicle->IsDeleted()) continue;
            if (const auto* config = vehicle ? VehicleConfig(*vehicle) : nullptr) rows->push_back(Describe(*vehicle, *config));
            else rows->push_back({id, i18n::Text("Unknown vehicle"), {{i18n::Text("Vehicle details are unavailable.")}}});
        }
        for (const auto& [engine, config, state] : FleetTrains()) {
            Row row{engine->GetFormID(), garage::DisplayName(*engine), {}};
            row.lines.push_back({i18n::Format("Location  {}", Location(*engine))});
            row.lines.push_back({i18n::Format("Train cars  {}", state.cars)});
            if (state.fuel >= 0)
                row.lines.push_back({std::format("{}  {:.0f}%", i18n::Text(fuel::MeterName(*config)), state.fuel * 100), state.fuel});
            if (state.automatic) row.lines.push_back({i18n::Text("En route to station")});
            rows->push_back(std::move(row));
        }
        snapshot.store(std::move(rows));
        pending.clear();
    });
}

void Tabs(void*, FUSIONHUD_PipboyTabListSink* sink)
{
    const auto label = i18n::Text("FLEET");
    const FUSIONHUD_PipboyTab tab{sizeof(tab), kTab.data(), label.c_str(), FUSIONHUD_PIPBOY_TAB_STAT};
    sink->add(sink->host, &tab);
    RequestRefresh();
}

void Tab(void*, const char* tab, std::uint32_t selected, FUSIONHUD_PipboyTabSink* sink)
{
    if (!tab || tab != kTab) return;
    RequestRefresh();
    const auto rows = snapshot.load();
    const auto line = [&](const std::string& text, float meter = -1.0F) {
        // A separate value field truncates long values to the width of a percentage.
        const FUSIONHUD_PipboyTabLine detail{sizeof(detail), text.c_str(), meter, -1, nullptr};
        sink->line(sink->host, &detail);
    };
    if (!rows) return line(i18n::Text("Loading..."));
    if (rows->empty()) return line(i18n::Text("Drive a vehicle to add it to your fleet."));
    const Row* current = &rows->front();
    for (const auto& row : *rows) {
        const FUSIONHUD_PipboyTabRow entry{sizeof(entry), row.id, row.name.c_str()};
        sink->row(sink->host, &entry);
        if (row.id == selected) current = &row;
    }
    for (const auto& detail : current->lines) line(detail.text, detail.meter);
}
}

void Attach(FUSIONHUD_Provider& provider)
{
    provider.pipboyTabs = &Tabs;
    provider.pipboyTab = &Tab;
}

void Revert() { snapshot.store(nullptr); }
}
