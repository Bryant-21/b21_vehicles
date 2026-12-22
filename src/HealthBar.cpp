#include "pch.h"

#include "HealthBar.h"

#include "GameIDs.h"
#include "Garage.h"
#include "HealthBarRules.h"
#include "Settings.h"
#include "VehicleUi.h"
#include "Vehicles.h"

#include "fusionhud/Provider.h"
#include "fusionui/fo4/MenuRefs.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <utility>
#include <vector>

namespace vehicles::healthbar {
namespace {
using Value = Scaleform::GFx::Value;

bool enabled = false;
bool drawn = false;
std::optional<bool> takesVehicles;
std::uint32_t aimedHull = 0;

// Where FO4 keeps the enemy bar's target: HUDDataModel::TargetHealthModel (+0x5C0), its hCurrentHealthTarget (an optional
// handle, +0x98) and eCurrentTargetType (+0xA0; 3 = none). Read in OG 1.10.163's and AE 1.11.240's UpdateHUDModel.
struct TargetHealth {
    std::byte before[0x5C0 + 0x98];
    RE::ObjectRefHandle target;
    bool hasTarget;
    std::uint32_t type;
};
static_assert(offsetof(TargetHealth, target) == 0x658 && offsetof(TargetHealth, hasTarget) == 0x65C && offsetof(TargetHealth, type) == 0x660);

bool FusionHud()
{
    static const bool loaded = GetModuleHandleW(L"FusionHUD.dll") != nullptr;
    return loaded;
}

void LogDrawer()
{
    static std::optional<Drawer> logged;
    const auto drawer = DrawerOf(enabled, FusionHud(), takesVehicles);
    if (!enabled || (FusionHud() && !takesVehicles) || logged == drawer) return;
    logged = drawer;
    spdlog::info("vehicles: the vehicle health bar is {}", drawer == Drawer::kFusionHud ? "Fusion HUD's"
            : drawer == Drawer::kOurs                                                    ? "ours, under Fallout 4's enemy health bar"
                                                                                         : "not drawn: this Fusion HUD is too old for it");
}

RE::NiPointer<RE::Actor> Target()
{
    static REL::Relocation<const TargetHealth**> model{ids::HUDDataModel};
    const auto* health = *model;
    if (!health || !health->hasTarget || health->type == 3) return nullptr;
    const auto ref = health->target.get();
    return RE::NiPointer<RE::Actor>(ref ? ref->As<RE::Actor>() : nullptr);
}

float Number(const Value& clip, const char* name, float fallback)
{
    Value value;
    if (!clip.GetMember(name, &value)) return fallback;
    return value.IsNumber() ? static_cast<float>(value.GetNumber()) : value.IsInt() ? static_cast<float>(value.GetInt()) : fallback;
}

// The stock bar's bracket, whose corner is the bar's, wherever a HUD mod has put it.
std::optional<Place> StockBar()
{
    const auto menu = fusionui::fo4::menurefs::Get<RE::HUDMenu>();
    Value clip;
    if (!menu || !menu->uiMovie) return std::nullopt;
    if (!menu->uiMovie->GetVariable(&clip, "root.TopCenterGroup_mc.EnemyHealthMeter_mc.Bracket_mc") || !clip.IsDisplayObject()) return std::nullopt;
    std::vector<Clip> chain;
    for (int depth = 0; depth < 16 && clip.IsDisplayObject(); ++depth) {
        Value visible, parent;
        chain.push_back({Number(clip, "x", 0), Number(clip, "y", 0), Number(clip, "scaleX", 1), Number(clip, "scaleY", 1), Number(clip, "alpha", 1),
            !clip.GetMember("visible", &visible) || !visible.IsBoolean() || visible.GetBoolean()});
        if (!clip.GetMember("parent", &parent)) break;
        clip = parent;
    }
    return PlaceOf(chain);
}

// FO4's own for a hostile target's bar (HUDMenuUtils::GetHUDWarningColor): 238 86 55 unless the INI changes it.
std::uint32_t WarningInk()
{
    static const std::array settings{RE::GetINISetting("iHUDColorWarningR:Interface"), RE::GetINISetting("iHUDColorWarningG:Interface"),
        RE::GetINISetting("iHUDColorWarningB:Interface")};
    constexpr std::array fallback{238, 86, 55};
    std::uint32_t ink = 0xFF000000U;
    for (std::size_t i = 0; i < settings.size(); ++i)
        ink |= static_cast<std::uint32_t>(std::clamp(settings[i] ? static_cast<int>(settings[i]->GetInt()) : fallback[i], 0, 255)) << (8 * i);
    return ink;
}

std::optional<float> EnemyVehicleHealth(RE::Actor* target)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player || !target || target == player) return std::nullopt;
    const auto* vehicle = RiddenBy(*target);
    if (!vehicle || vehicle->GetFormID() == aimedHull || vehicle == RiddenBy(*player) || !target->GetHostileToActor(player)) return std::nullopt;
    return Condition(*vehicle);
}

std::optional<ui::TargetBar> Bar()
{
    if (DrawerOf(enabled, FusionHud(), takesVehicles) != Drawer::kOurs) return std::nullopt;
    if (const auto* hull = AimedEnemyVehicle())
        if (const auto share = Condition(*hull); share && *share > 0)
            return ui::TargetBar{540, 48, 1, 1, *share, WarningInk(), garage::DisplayName(*hull), settings::HudLook()};
    const auto target = Target();
    const auto share = EnemyVehicleHealth(target.get());
    const auto place = share ? StockBar() : std::nullopt;
    if (!place) return std::nullopt;
    return ui::TargetBar{place->x, place->y, place->scale, place->alpha, *share, WarningInk(), {}, settings::HudLook()};
}
}

void SetEnabled(bool on)
{
    enabled = on;
    if (!on) aimedHull = 0;
    if (!FusionHud()) LogDrawer();
}

void Encounters(void*, FUSIONHUD_EncounterSink* sink)
{
    if (!enabled || !sink || !sink->add) return;
    const auto* hull = AimedEnemyVehicle();
    const auto share = hull ? Condition(*hull) : std::nullopt;
    const auto id = share && *share > 0 ? hull->GetFormID() : 0;
    if (std::exchange(aimedHull, id) != id && id) spdlog::debug("vehicles: targeting hull {:08X} at {:.1f}%", id, *share * 100);
    if (!id) return;
    static std::string name;
    name = garage::DisplayName(*hull);
    const FUSIONHUD_Encounter row{sizeof(row), id, name.c_str(), *share, FUSIONHUD_ENCOUNTER_HOSTILE_TARGET};
    sink->add(sink->host, &row);
}

void VehicleHit()
{
    static const auto hit = [] {
        const auto hud = GetModuleHandleW(L"FusionHUD.dll");
        return hud ? reinterpret_cast<FUSIONHUD_VehicleHitFn>(GetProcAddress(hud, FUSIONHUD_VEHICLE_HIT)) : nullptr;
    }();
    if (hit) hit();
}

void Frame()
{
    if (!enabled && !drawn) return;
    const auto bar = Bar();
    drawn = bar.has_value();
    ui::ShowTargetBar(bar);
}

void Answer(void*, const void* actor, FUSIONHUD_Actor* out)
{
    if (!enabled || !actor || !out || actor == RE::PlayerCharacter::GetSingleton()) return;
    // An older Fusion HUD's struct ends before the field.
    takesVehicles = FUSIONHUD_HAS(FUSIONHUD_Actor, out, vehicleHealth);
    LogDrawer();
    if (!*takesVehicles) return;
    if (const auto share = EnemyVehicleHealth(const_cast<RE::Actor*>(static_cast<const RE::Actor*>(actor))))
        fusionhud::Claim(out, FUSIONHUD_ACTOR_VEHICLE, &FUSIONHUD_Actor::vehicleHealth, *share);
}
}
