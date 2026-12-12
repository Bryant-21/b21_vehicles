#include "pch.h"

#include "MapLink.h"
#include "Garage.h"
#include "UiText.h"

#include <nlohmann/json.hpp>

namespace vehicles::maplink {
namespace {
constexpr const char* kReceiver = "FusionMap";

// Fusion Map's route contract (RouteLink.h in Fusion Map): JSON in a 32-byte envelope; picks answer through `reply`.
constexpr std::uint32_t kRouteType = 0x42325254U, kRouteVersion = 1U;
using ReplyFn = void (*)(const char* json);
struct RouteMessage {
    std::uint32_t magic, version;
    const char* json;
    std::uint32_t length, accepted;
    ReplyFn reply;
};
static_assert(sizeof(RouteMessage) == 32);

std::string IdOf(std::uint32_t ship) { return std::format("B21Veh.{:08X}", ship); }

// The map refuses a message with a label over 95 bytes; cut at a UTF-8 character's start.
std::string Label(std::string text)
{
    constexpr std::size_t kMax = 95;
    if (text.size() <= kMax) return text;
    std::size_t cut = kMax;
    while (cut > 0 && (static_cast<unsigned char>(text[cut]) & 0xC0) == 0x80) --cut;
    text.resize(cut);
    return text;
}

bool Send(nlohmann::json json, ReplyFn reply = nullptr)
{
    auto* messaging = F4SE::GetMessagingInterface();
    if (!messaging || !Installed()) return false;
    json["version"] = kRouteVersion;
    // A name (a plugin's FULL, a translation) may not be valid UTF-8, which dump() otherwise throws on.
    const std::string text = json.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
    RouteMessage m{kRouteType, kRouteVersion, text.c_str(), static_cast<std::uint32_t>(text.size()), 0, reply};
    messaging->Dispatch(kRouteType, &m, sizeof(m), kReceiver);
    if (!m.accepted) spdlog::warn("vehicles: Fusion Map did not take {}", text);
    return m.accepted != 0;
}

std::uint32_t pickSequence = 0;
std::function<void(std::optional<Destination>)> pending;

void Picked(const std::string& json)
{
    const auto data = nlohmann::json::parse(json, nullptr, false);
    if (!data.is_object() || !pending) return;
    std::optional<Destination> picked;
    // value() throws on a key of another type: a malformed reply picks nothing.
    try {
        if (data.value("sequence", 0U) != pickSequence) return;
        if (data.value("op", std::string()) == "destinationPicked") {
            Destination to;
            to.world = data.value("world", 0U);
            to.x = data.value("x", 0.0F);
            to.y = data.value("y", 0.0F);
            if (const auto z = data.find("z"); z != data.end() && z->is_number()) to.z = z->get<float>();
            to.name = data.value("name", std::string());
            if (to.world != 0 && std::isfinite(to.x) && std::isfinite(to.y) && (!to.z || std::isfinite(*to.z))) picked = std::move(to);
        }
    } catch (const nlohmann::json::exception& e) {
        spdlog::warn("vehicles: Fusion Map's reply {} is malformed: {}", json, e.what());
    }
    std::exchange(pending, nullptr)(std::move(picked));
}

// The map answers on the game thread, from inside its own update: the pick is taken a frame later, outside it.
void OnReply(const char* json)
{
    F4SE::GetTaskInterface()->AddTask([text = std::string(json ? json : "")] { Picked(text); });
}
}

bool Installed() { return REX::W32::GetModuleHandleW(L"FusionMap.dll") != nullptr; }

void ShowRoute(const RE::TESObjectREFR& ship, const Destination& to)
{
    const auto* world = ship.GetWorldSpace();
    if (!world) return;
    const auto name = garage::DisplayName(ship);
    Send({{"op", "route"}, {"id", IdOf(ship.GetFormID())}, {"label", Label(name)},
        {"from", {{"world", world->GetFormID()}, {"x", ship.data.location.x}, {"y", ship.data.location.y}}},
        {"to", {{"world", to.world}, {"x", to.x}, {"y", to.y}}},
        {"toLabel", Label(to.name.empty() ? i18n::Format("{}'s destination", name) : to.name)}});
}

void HideRoute(std::uint32_t ship) { Send({{"op", "routeClear"}, {"id", IdOf(ship)}}); }

void PickDestination(std::string_view label, std::function<void(std::optional<Destination>)> chosen)
{
    if (auto old = std::exchange(pending, nullptr)) old(std::nullopt);
    pending = std::move(chosen);
    if (!Send({{"op", "pickDestination"}, {"sequence", ++pickSequence}, {"title", Label(i18n::Text("Plan route"))}, {"label", Label(std::string(label))}}, &OnReply)) {
        if (auto failed = std::exchange(pending, nullptr)) failed(std::nullopt);
    }
}
}
