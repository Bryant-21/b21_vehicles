#pragma once

#include "CoSaveReader.h"
#include "VehicleRules.h"

#include <format>
#include <limits>
#include <map>
#include <unordered_map>
#include <vector>

// What VATS targets on a vehicle and what a shot takes off it (VatsBridge.cpp). Pure rules.
namespace vehicles::parts {

using Kind = VatsPart::Kind;

// What a broken track takes to mend by itself, and once someone on foot has set to it with this much steel.
inline constexpr float kTrackSeconds = 60.0F, kTrackByHandSeconds = 5.0F;
inline constexpr std::uint32_t kTrackSteel = 5;

struct Part {
    float damage = 0;
    bool off = false;
    Kind kind = Kind::kBody;
    // Which side of the model it is on (-1 left, 1 right), set when it comes off.
    std::int8_t side = 0;
    // Seconds until a broken track is whole again; not saved, so a load starts it over.
    float mending = kTrackSeconds;
};

using Damage = std::unordered_map<std::uint32_t, std::map<std::string, Part>>;
inline constexpr std::uint32_t kMaxNodeBytes = 256;

inline bool ReadDamage(auto& serial, std::uint32_t length, Damage& damaged)
{
    CoSaveReader record{serial, length};
    while (record.remaining) {
        std::uint32_t id{}, size{};
        if (!record.Read(id, size) || !size || size > kMaxNodeBytes || size > record.remaining) return false;
        std::string node(size, '\0');
        std::uint8_t off{};
        Part part;
        if (!record.Bytes(node.data(), size) || !record.Read(part.damage, off, part.kind, part.side)) return false;
        if (node.contains('\0') || !std::isfinite(part.damage) || part.damage < 0 || off > 1 ||
            part.kind > Kind::kTrack || part.side < -1 || part.side > 1)
            return false;
        part.off = off != 0;
        if (const auto resolved = serial.ResolveFormID(id)) damaged[*resolved][node] = part;
    }
    return true;
}

// The VATS to-hit chance a kind starts from (BGSBodyPart cToHitChance; vanilla's vertibird: body 90, wings 70) and the
// share of the vehicle's catalog health that takes it off. The body is the vehicle itself: its health is the vehicle's.
struct Defaults {
    float chance, health;
};
inline constexpr Defaults DefaultsOf(Kind kind)
{
    switch (kind) {
    // One hit that can break it does (PenetrationRules.h BreaksTrack).
    case Kind::kTrack: return {0.0F, 0.0F};
    case Kind::kWheel: return {65.0F, 0.3F};
    case Kind::kWing: return {70.0F, 0.25F};
    case Kind::kRotor: return {65.0F, 0.2F};
    default: return {90.0F, 0.0F};
    }
}

// Names of parts, not nodes: a track is where its sprockets and wheels are (TrackBox), and takes its links with it.
inline constexpr std::string_view kTrackNodes[]{"B21Veh_LeftTrack", "B21Veh_RightTrack"};
inline bool Tracked(const Config& c) { return !c.tracks.empty() || !c.chains.empty(); }

// Everything VATS offers on a vehicle, the body (the whole model, node "") first: its wheels (not a boat's, hover
// car's, airship's or tracked vehicle's, which are hidden or under tracks, nor a monowheel's, which is all round its rider), a rotorcraft's rotors, a plane's wings (its
// ailerons' nodes, one a side) and the catalog's `vats` parts. A catalog part replaces a default on the same node, and
// any catalog wing replaces the ailerons.
inline std::vector<VatsPart> PartsOf(const Config& c)
{
    std::vector<VatsPart> parts{{"", Kind::kBody}};
    const auto add = [&](const std::string& node, Kind kind) {
        if (!node.empty() && std::ranges::none_of(parts, [&](const VatsPart& p) { return p.node == node; })) parts.push_back({node, kind});
    };
    if (!c.boat && !c.hover && !c.airship && !c.swing && c.tracks.empty())
        for (const auto& wheel : c.wheels) add(wheel.node, Kind::kWheel);
    if (c.rotor)
        for (const auto& rotor : c.rotor->rotors) add(rotor.node, Kind::kRotor);
    if (c.plane && std::ranges::none_of(c.vats, [](const VatsPart& p) { return p.kind == Kind::kWing; }))
        for (const auto& aileron : c.ailerons.parts) add(aileron.node, Kind::kWing);
    if (Tracked(c))
        for (const float side : {-1.0F, 1.0F}) {
            VatsPart track{std::string(kTrackNodes[side > 0]), Kind::kTrack};
            for (const auto& chain : c.chains)
                if (chain.x * side > 0)
                    for (int i = 0; i < chain.count; ++i) track.with.push_back(std::format("{}{:02d}", chain.node, i));
            parts.push_back(std::move(track));
        }
    for (const auto& part : c.vats) {
        std::erase_if(parts, [&](const VatsPart& p) { return p.node == part.node; });
        parts.push_back(part);
    }
    for (auto& part : parts) {
        const auto d = DefaultsOf(part.kind);
        if (part.chance < 0) part.chance = d.chance;
        if (part.health < 0) part.health = d.health;
        part.chance = std::clamp(part.chance, 0.0F, 100.0F);
    }
    return parts;
}

// A part's world bound (game units); radius 0: not there to hit (shot off, nothing drawn, or the body).
struct Bound {
    Vec3 centre;
    float radius = 0;
};

// A wheel's tyre in the world (game units): its axle's way and the tyre's own radius and half its width.
struct Tyre {
    Vec3 axle;
    float radius = 0, halfWidth = 0;
};
// A bicycle's tyre is thinner than a frame's error in where it is.
inline constexpr float kLeastHalfWidth = 5.0F;

// How near a shot's path from `from` to `to` (where it struck) passes the middle of a part's bound, against its radius:
// up to 1 it crossed the part. The models give their wheels, rotors and wings no collision (make_model.py: the chassis
// hull leaves them out), so a shot at one passes through it and strikes whatever is behind.
inline float PathMiss(const Bound& b, Vec3 from, Vec3 to)
{
    if (b.radius <= 0) return std::numeric_limits<float>::infinity();
    const Vec3 along = to - from;
    const float length = Dot(along, along);
    const float t = length > 0 ? std::clamp(Dot(b.centre - from, along) / length, 0.0F, 1.0F) : 1.0F;
    return (from + along * t - b.centre).Length() / b.radius;
}

// As PathMiss for a tyre about `centre`: only a path that goes through the tyre itself is up to 1. A wheel's bound is a ball
// as wide as the tyre is tall, which the fender over it and a shot going by beside it are in.
inline float TyreMiss(const Tyre& tyre, Vec3 centre, Vec3 from, Vec3 to)
{
    constexpr float kMissed = std::numeric_limits<float>::infinity();
    if (tyre.radius <= 0) return kMissed;
    const Vec3 start = from - centre, along = to - from;
    const float side = Dot(start, tyre.axle), sideways = Dot(along, tyre.axle);
    // The stretch of the path between the tyre's two faces.
    float enters = 0, leaves = 1;
    if (std::abs(sideways) < 1e-4F) {
        if (std::abs(side) > tyre.halfWidth) return kMissed;
    } else {
        const float a = (-tyre.halfWidth - side) / sideways, b = (tyre.halfWidth - side) / sideways;
        enters = std::max(enters, std::min(a, b));
        leaves = std::min(leaves, std::max(a, b));
        if (enters > leaves) return kMissed;
    }
    const Vec3 across = start - tyre.axle * side, way = along - tyre.axle * sideways;
    const float length = Dot(way, way);
    const float t = length > 1e-6F ? std::clamp(-Dot(across, way) / length, enters, leaves) : enters;
    return (across + way * t).Length() / tyre.radius;
}

// A track in the vehicle's own axes, round every sprocket and wheel it runs over.
struct TrackBox {
    Vec3 low{1e9F, 1e9F, 1e9F}, high{-1e9F, -1e9F, -1e9F};
    bool Any() const { return low.x <= high.x; }
    void Add(Vec3 centre, float radius, float halfWidth)
    {
        low = {std::min(low.x, centre.x - halfWidth), std::min(low.y, centre.y - radius), std::min(low.z, centre.z - radius)};
        high = {std::max(high.x, centre.x + halfWidth), std::max(high.y, centre.y + radius), std::max(high.z, centre.z + radius)};
    }
    float Distance(Vec3 p) const
    {
        const auto out = [](float at, float least, float most) { return std::max({least - at, at - most, 0.0F}); };
        return Vec3{out(p.x, low.x, high.x), out(p.y, low.y, high.y), out(p.z, low.z, high.z)}.Length();
    }
    // Where along from -> to (0..1) a shot enters it.
    std::optional<float> Enters(Vec3 from, Vec3 to) const
    {
        float in = 0, out = 1;
        for (const auto axis : {&Vec3::x, &Vec3::y, &Vec3::z}) {
            const float start = from.*axis, way = to.*axis - start;
            if (std::abs(way) < 1e-6F) {
                if (start < low.*axis || start > high.*axis) return std::nullopt;
                continue;
            }
            const float a = (low.*axis - start) / way, b = (high.*axis - start) / way;
            in = std::max(in, std::min(a, b));
            out = std::min(out, std::max(a, b));
        }
        return in <= out ? std::optional(in) : std::nullopt;
    }
};

// The share of the vehicle's health a part that comes off costs it: a wheel's is less than it took, or three would wreck it.
// A track costs none: it mends apart from the vehicle.
inline float LossShare(const VatsPart& part) { return part.kind == Kind::kWheel ? std::min(part.health, 0.1F) : part.health; }

// Whether `taken` damage takes off a part with `share` of a vehicle of `health`.
inline bool ShotOff(float taken, float share, std::uint32_t health) { return share > 0 && taken >= share * static_cast<float>(health); }

}
