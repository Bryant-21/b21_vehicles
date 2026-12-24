#pragma once

#include "VehicleRules.h"

#include <algorithm>
#include <map>
#include <numeric>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// Vehicle mods (VMODs, Data/F4SE/Plugins/B21_Vehicles/Mods/**/*.json), the engine-free half: what a file holds, which
// vehicles a mod fits, and the config of a vehicle with mods fitted. Mods.cpp is the engine's.
namespace vehicles::mods {

// Where a part hangs on a vehicle: a connect point of its model (BSConnectPoint::Parents, "P-Roof"), or, for a model
// without one, the file's `points` in `node`'s frame (empty: the model's root). A mount's spine can have any axis up.
struct Point {
    std::string node;
    Vec3 at;
    float yawDeg = 0, scale = 1.0F;
    bool wheelDrop = false;
    float pitchDeg = 0, rollDeg = 0;
};

// A model a mod adds: at `point`, or on the wheels in place of their own shapes (`wheelRadius` and `wheelWidth`, the
// model's, game units; its outer face on +X). `bike`: a wheel seen from both sides (WheelPart).
struct Part {
    std::string model, point;
    float wheelRadius = 0, wheelWidth = 0;
    bool bike = false;
};

// What a mod asks of a vehicle beyond its class.
enum class Needs : std::uint8_t {
    kNothing,
    kEngine,   // driven on its wheels by an engine that burns something
    kSprings,  // a car's suspension: four wheels or more, no leaning, no tracks, no trailer
    kWheels,   // it stands on wheels, whatever else it does: no boat, hover car or tracks
    kDogCart,  // it tows a dog cart
    kWheelie,  // a motorbike that can wheelie, while [Vehicles] devRiderStunts is on (Wheelies)
    kFuel,     // it burns something, whatever drives it
};

struct Mod {
    std::string id, slot, name, note, occupies;
    // `requires`: a plugin that must be loaded for the mod to be offered at all (Mods.cpp Load).
    std::string plugin;
    // It fits the vehicles of these classes and the ones named, but none of `except`.
    std::vector<BuildClass> classes;
    std::vector<FormKey> vehicles, except;
    // And every vehicle the files give each point its parts hang on (`fits.points`).
    bool byPoints = false;
    Needs needs = Needs::kNothing;
    // Multipliers.
    float power = 1, topSpeed = 1, fuelUse = 1, mass = 1, damage = 1, spring = 1, damping = 1, grip = 1, wheelRadius = 1, wheelWidth = 1;
    // Added: centimetres the body rides higher, and the weight the trunk holds.
    float liftCm = 0, trunk = 0;
    // Merged over the vehicle's catalog entry (RFC 7386: a null takes a key out), before the numbers above.
    nlohmann::json set;
    // Added to the vehicle's own lists, which a `set` would replace.
    nlohmann::json weapons = nlohmann::json::array(), gunners = weapons;
    std::vector<Part> parts;
    // Nodes of the vehicle's model it hides.
    std::vector<std::string> hides;
    // `costBySize`: for a vehicle whose repairs cost a car's (repair::kCarBill), more for a bigger one.
    repair::Bill cost{};
    bool costBySize = false;
    std::vector<std::pair<FormKey, std::uint32_t>> items;
    std::vector<BuildPerk> perks;
    // The loose part: fitted in place of `cost` and `perks`, and what taking the mod off gives back.
    std::optional<FormKey> item;
    // What orders a slot's rows: the loose part's caps (Mods.cpp Load), or without one how much scrap `cost` takes.
    std::uint32_t value = 0;
};

// `stock`: what the slot's first row is called, the vehicle with no mod in it.
struct Slot {
    std::string id, name, stock;
    int order = 0;
};

struct Library {
    std::vector<Slot> slots;  // by `order`
    std::map<std::string, Mod> mods;
    std::map<FormKey, std::map<std::string, Point>> points;
    std::size_t skipped = 0;
};

inline std::optional<BuildPerk> PerkNamed(std::string_view name)
{
    // In BuildPerk's order.
    static constexpr std::array<std::string_view, 16> kNames{"blacksmith_1", "blacksmith_2", "blacksmith_3", "science_2", "science_3", "science_4", "gun_nut_2",
        "gun_nut_4", "nuclear_physicist_1", "armorer_1", "armorer_2", "armorer_3", "nuclear_physicist_3", "robotics_expert_3", "gun_nut_1", "gun_nut_3"};
    const auto found = std::ranges::find(kNames, name);
    return found == kNames.end() ? std::nullopt : std::optional{static_cast<BuildPerk>(found - kNames.begin())};
}

namespace detail {
using vehicles::detail::Group;
using vehicles::detail::Json;
using vehicles::detail::Read;

inline bool Keys(const Json& from, const char* key, std::vector<FormKey>& out)
{
    const auto it = from.find(key);
    if (it == from.end()) return true;
    if (!it->is_array()) return false;
    for (const auto& row : *it) {
        const auto form = row.is_string() ? ParseKey(row.get<std::string>()) : std::nullopt;
        if (!form) return false;
        out.push_back(*form);
    }
    return true;
}

// The co-save keeps fitted mods by id, this long at the most (Mods.cpp).
inline constexpr std::size_t kLongestId = 256;

inline std::optional<Mod> ParseMod(const std::string& id, const Json& j)
{
    if (!j.is_object() || id.empty() || id.size() > kLongestId) return std::nullopt;
    Mod out{.id = id};
    Read(j, "slot", out.slot);
    Read(j, "name", out.name);
    Read(j, "note", out.note);
    Read(j, "occupies", out.occupies);
    Read(j, "requires", out.plugin);
    if (out.slot.empty() || out.name.empty()) return std::nullopt;
    const auto& fits = Group(j, "fits");
    if (const auto it = fits.find("classes"); it != fits.end() && it->is_array())
        for (const auto& row : *it) {
            const auto kind = row.is_string() ? ParseBuildClass(row.get<std::string>()) : BuildClass::kNone;
            if (kind == BuildClass::kNone) return std::nullopt;
            out.classes.push_back(kind);
        }
    if (!Keys(fits, "vehicles", out.vehicles) || !Keys(fits, "except", out.except)) return std::nullopt;
    Read(fits, "points", out.byPoints);
    std::string needs;
    Read(fits, "needs", needs);
    static const std::map<std::string, Needs> kinds{{"", Needs::kNothing}, {"engine", Needs::kEngine}, {"springs", Needs::kSprings}, {"wheels", Needs::kWheels}, {"dog_cart", Needs::kDogCart}, {"wheelie", Needs::kWheelie}, {"fuel", Needs::kFuel}};
    const auto kind = kinds.find(needs);
    if (kind == kinds.end()) return std::nullopt;
    out.needs = kind->second;
    const auto& stats = Group(j, "stats");
    for (const auto& [key, field] : std::initializer_list<std::pair<const char*, float*>>{{"power", &out.power}, {"top_speed", &out.topSpeed}, {"fuel_use", &out.fuelUse},
             {"mass", &out.mass}, {"damage_taken", &out.damage}, {"spring", &out.spring}, {"damping", &out.damping}, {"grip", &out.grip}, {"wheel_radius", &out.wheelRadius},
             {"wheel_width", &out.wheelWidth}}) {
        Read(stats, key, *field);
        // Each is divided by or sizes something: none may be nothing.
        if (!(*field > 0.0F)) return std::nullopt;
    }
    Read(stats, "lift_cm", out.liftCm);
    Read(stats, "trunk", out.trunk);
    if (const auto set = j.find("set"); set != j.end()) {
        if (!set->is_object()) return std::nullopt;
        out.set = *set;
    }
    for (const auto& [key, guns] : {std::pair{"weapons", &out.weapons}, std::pair{"gunners", &out.gunners}})
        if (const auto it = j.find(key); it != j.end()) *guns = *it;
    Config armed;
    vehicles::detail::ParseWeapons(j, armed);
    vehicles::detail::ParseGunners(j, armed);
    // A gun without muzzles would fire from a turret the vehicle may not have.
    if (!out.weapons.is_array() || !out.gunners.is_array() || armed.weapons.size() != out.weapons.size() || armed.gunners.size() != out.gunners.size() ||
        std::ranges::any_of(armed.weapons, [](const Weapon& gun) { return gun.muzzles.empty(); }))
        return std::nullopt;
    if (const auto parts = j.find("parts"); parts != j.end()) {
        if (!parts->is_array()) return std::nullopt;
        for (const auto& row : *parts) {
            Part part;
            if (row.is_object()) {
                Read(row, "model", part.model);
                Read(row, "point", part.point);
                Read(row, "wheel_radius", part.wheelRadius);
                Read(row, "wheel_width", part.wheelWidth);
                Read(row, "bike", part.bike);
            }
            if (part.model.empty() || part.point.empty() == (part.wheelRadius <= 0.0F)) return std::nullopt;
            out.parts.push_back(std::move(part));
        }
    }
    if (const auto hides = j.find("hides"); hides != j.end() && hides->is_array())
        for (const auto& node : *hides)
            if (node.is_string()) out.hides.push_back(node.get<std::string>());
    const auto& cost = Group(j, "cost");
    for (const auto& [key, value] : cost.items()) {
        if (!value.is_number_unsigned()) return std::nullopt;
        const auto count = value.get<std::uint32_t>();
        if (const auto part = std::ranges::find(repair::kPartNames, key); part != repair::kPartNames.end())
            out.cost[static_cast<std::size_t>(part - repair::kPartNames.begin())] = count;
        else if (const auto item = ParseKey(key)) out.items.emplace_back(*item, count);
        else return std::nullopt;
    }
    if (const auto bySize = j.find("cost_by_size"); bySize != j.end() && bySize->is_boolean()) out.costBySize = bySize->get<bool>();
    if (const auto perks = j.find("perks"); perks != j.end() && perks->is_array())
        for (const auto& row : *perks) {
            const auto perk = row.is_string() ? PerkNamed(row.get<std::string>()) : std::nullopt;
            if (!perk) return std::nullopt;
            out.perks.push_back(*perk);
        }
    if (const auto item = j.find("item"); item != j.end()) {
        out.item = item->is_string() ? ParseKey(item->get<std::string>()) : std::nullopt;
        if (!out.item) return std::nullopt;
    }
    for (const auto part : out.cost) out.value += part;
    return out;
}
}

// Adds one file to everything read so far: the first file to name a mod, a slot or a vehicle's point keeps it, as
// MergeCatalog. A malformed entry is left out and counted.
inline void AddFile(Library& all, const nlohmann::json& document)
{
    using namespace detail;
    for (const auto& [id, value] : Group(document, "slots").items()) {
        Slot slot{.id = id};
        if (value.is_object()) {
            Read(value, "name", slot.name);
            Read(value, "stock", slot.stock);
            if (const auto order = value.find("order"); order != value.end() && order->is_number_integer()) slot.order = order->get<int>();
        }
        if (slot.name.empty() || slot.stock.empty()) ++all.skipped;
        else if (std::ranges::find(all.slots, id, &Slot::id) == all.slots.end()) all.slots.push_back(std::move(slot));
    }
    std::ranges::stable_sort(all.slots, {}, &Slot::order);
    for (const auto& [id, value] : Group(document, "mods").items()) {
        auto mod = ParseMod(id, value);
        if (mod) all.mods.try_emplace(id, std::move(*mod));
        else ++all.skipped;
    }
    for (const auto& [key, points] : Group(document, "points").items()) {
        const auto form = ParseKey(key);
        if (!form || !points.is_object()) {
            ++all.skipped;
            continue;
        }
        for (const auto& [name, value] : points.items()) {
            Point point;
            if (value.is_object()) {
                Read(value, "node", point.node);
                Read(value, "at", point.at);
                Read(value, "yaw_deg", point.yawDeg);
                Read(value, "pitch_deg", point.pitchDeg);
                Read(value, "roll_deg", point.rollDeg);
                Read(value, "scale", point.scale);
                Read(value, "wheel_drop", point.wheelDrop);
            }
            all.points[*form].try_emplace(name, point);
        }
    }
    for (auto& [id, mod] : all.mods)
        if (mod.byPoints)
            for (const auto& [vehicle, points] : all.points)
                if (!std::ranges::contains(mod.vehicles, vehicle) && std::ranges::all_of(mod.parts, [&](const Part& part) { return points.contains(part.point); }))
                    mod.vehicles.push_back(vehicle);
}

inline bool Meets(const Config& c, Needs needs)
{
    const bool ground = !c.wheels.empty() && !c.plane && !c.rotor && !c.boat && !c.hover && !c.airship && !c.mech;
    switch (needs) {
    case Needs::kNothing: return true;
    case Needs::kFuel: return c.fuel;
    case Needs::kEngine: return ground && c.fuel && c.physics.maxTorque > 0.0F;
    case Needs::kDogCart: return c.trailer && c.trailer->dog;
    case Needs::kWheelie: return riderStunts && ground && c.fuel && !c.leanNode.empty() && !c.swing && Hops(c);
    case Needs::kWheels: return !c.wheels.empty() && !c.boat && !c.hover && !c.airship && !c.mech && c.tracks.empty() && !c.skidSteer;
    case Needs::kSprings: break;
    }
    if (!ground || c.wheels.size() < 4 || !c.leanNode.empty() || !c.tracks.empty() || c.skidSteer || c.trailer) return false;
    // shortcut: an arm or strut aimed at the hub rather than at a node would miss a dropped wheel; aim it in UpdateLinks if
    // a car with one is to take these.
    return !std::ranges::any_of(c.links, [](const Link& link) { return link.kind != LinkKind::Axle && link.target.empty(); });
}

// Ridden astride: it leans, is pedalled, or is a motorcycle with a sidecar.
inline bool IsBike(const Config& c)
{
    return !c.leanNode.empty() || c.rider.pedals || (c.wheels.size() == 3 && !c.plane && !c.rotor && c.rider.grips[0].Length() > 0.0F);
}

// How far a wheel's shape (its width for its radius) is from that of `wheel`.
inline float ShapeOff(float radius, float width, const Wheel& wheel) { return width > 0.0F ? std::abs(std::log(width / radius * wheel.radius / wheel.width)) : 0.0F; }

// The model `mod` puts in place of `wheel`: of those for a bike, or for anything else, the one nearest its shape. A trailer's
// are for what its vehicle is: `bike`, IsBike of that.
inline const Part* WheelPart(const Mod& mod, bool bike, const Wheel& wheel)
{
    const Part* best = nullptr;
    const auto off = [&](const Part& part) { return ShapeOff(part.wheelRadius, part.wheelWidth, wheel); };
    for (const auto& part : mod.parts)
        if (part.wheelRadius > 0.0F && part.bike == bike && (!best || off(part) < off(*best))) best = &part;
    return best;
}

// Which of its vehicle's own wheels a trailer's `wheel` becomes a copy of: the nearest its shape, one of its side if there is.
// `sides`: each wheel's, -1 the left, 1 the right, 0 one in the middle; none = the model shows no such wheel.
inline std::optional<std::size_t> WheelToCopy(const Config& vehicle, std::span<const std::optional<int>> sides, const Wheel& wheel, int side)
{
    std::optional<std::size_t> best;
    const auto off = [&](std::size_t i) { return ShapeOff(vehicle.wheels[i].radius, vehicle.wheels[i].width, wheel) + (*sides[i] == side ? 0.0F : 0.01F); };
    for (std::size_t i = 0; i < std::min(sides.size(), vehicle.wheels.size()); ++i)
        if (sides[i] && (!best || off(i) < off(*best))) best = i;
    return best;
}

// Whether `mod` is an engine for the fuel `vehicle` burns already: no swap.
inline bool SameFuel(const Mod& mod, const Config& vehicle)
{
    const auto type = mod.set.find("fuel_type");
    return type != mod.set.end() && type->is_string() && !ParseKey(type->get<std::string>()) && fuel::ParseType(type->get<std::string>()) == vehicle.fuelType;
}

// `vehicle`, here and below: the catalog's own, with nothing fitted.
inline bool Fits(const Mod& mod, const Config& vehicle)
{
    if (std::ranges::contains(mod.except, vehicle.key) || SameFuel(mod, vehicle)) return false;
    const bool wheels = std::ranges::any_of(mod.parts, [](const Part& part) { return part.wheelRadius > 0.0F; });
    if (wheels && !vehicle.wheels.empty() && !WheelPart(mod, IsBike(vehicle), vehicle.wheels.front())) return false;
    return (std::ranges::contains(mod.vehicles, vehicle.key) || std::ranges::contains(mod.classes, vehicle.buildClass)) && Meets(vehicle, mod.needs);
}

// Whether some mod gives `vehicle` a trunk or a bigger one.
inline bool AddsTrunk(const Library& all, const Config& vehicle)
{
    return std::ranges::any_of(all.mods, [&](const auto& entry) {
        const auto& mod = entry.second;
        return (mod.trunk > 0.0F || (mod.set.is_object() && mod.set.contains("trunk"))) && Fits(mod, vehicle);
    });
}

// The mods of a slot a vehicle can take, by name.
// Cheapest first, as the game's workbenches list an item's mods.
inline std::vector<const Mod*> Choices(const Library& all, std::string_view slot, const Config& vehicle)
{
    std::vector<const Mod*> out;
    for (const auto& [id, mod] : all.mods)
        if (mod.slot == slot && Fits(mod, vehicle)) out.push_back(&mod);
    std::ranges::stable_sort(out, {}, &Mod::value);
    return out;
}

// The slots with something to choose for a vehicle.
inline std::vector<const Slot*> SlotsOf(const Library& all, const Config& vehicle)
{
    std::vector<const Slot*> out;
    for (const auto& slot : all.slots)
        if (!Choices(all, slot.id, vehicle).empty()) out.push_back(&slot);
    return out;
}

// Different slots can claim the same space, e.g. a loaded rack and a roof turret.
inline const Mod* BlockedBy(const Mod& choice, std::span<const Mod* const> fitted)
{
    if (!choice.occupies.empty())
        for (const auto* mod : fitted)
            if (choice.slot != mod->slot && choice.occupies == mod->occupies) return mod;
    return nullptr;
}

// Keep the first valid choice for each slot and mounting space in a save.
inline std::vector<const Mod*> Fitted(const Library& all, std::span<const std::string> ids, const Config& vehicle)
{
    std::vector<const Mod*> out;
    for (const auto& id : ids) {
        const auto found = all.mods.find(id);
        if (found == all.mods.end() || !Fits(found->second, vehicle)) continue;
        if (std::ranges::find(out, found->second.slot, &Mod::slot) == out.end() && !BlockedBy(found->second, out)) out.push_back(&found->second);
    }
    return out;
}

// The parts of a vehicle's mods that go on its trailer too: those on a point the files also give `trailer`.
inline std::vector<const Part*> OnTrailer(const Library& all, std::span<const Mod* const> mods, const FormKey& trailer)
{
    std::vector<const Part*> out;
    const auto points = all.points.find(trailer);
    if (points == all.points.end()) return out;
    for (const auto* mod : mods)
        for (const auto& part : mod->parts)
            if (points->second.contains(part.point)) out.push_back(&part);
    return out;
}

// `ids` with `mod` in `slot` (empty: the slot's stock) in place of whatever was there.
inline std::vector<std::string> With(const Library& all, std::vector<std::string> ids, std::string_view slot, std::string_view mod)
{
    std::erase_if(ids, [&](const std::string& id) {
        const auto found = all.mods.find(id);
        return found != all.mods.end() && found->second.slot == slot;
    });
    if (!mod.empty()) ids.emplace_back(mod);
    return ids;
}

// How many times a car's repairs `vehicle`'s cost, for a mod that costs more on a bigger one; else 1.
inline float SizeFor(const Mod& mod, const Config& vehicle)
{
    if (!mod.costBySize) return 1.0F;
    const auto total = [](const repair::Bill& bill) { return std::accumulate(bill.begin(), bill.end(), 0.0F); };
    return total(vehicle.repairBill.value_or(repair::DefaultBill(vehicle.health))) / total(repair::kCarBill);
}

// How many of its loose part (Mod::item) `vehicle` takes.
inline std::uint32_t PartsFor(const Mod& mod, const Config& vehicle)
{
    return std::max(1u, static_cast<std::uint32_t>(std::lround(SizeFor(mod, vehicle))));
}

inline repair::Bill CostOf(const Mod& mod, const Config& vehicle)
{
    auto out = mod.cost;
    if (!mod.costBySize) return out;
    const float scale = SizeFor(mod, vehicle);
    for (auto& part : out)
        if (part) part = std::max(1u, static_cast<std::uint32_t>(std::lround(static_cast<float>(part) * scale)));
    return out;
}

inline void Tune(Config& c, const Mod& m, bool sprung)
{
    auto& p = c.physics;
    // `sprung`: the vehicle's own. A bike's stand, a big rig's trailer or an aircraft's gear has no room for a body that stands higher.
    const float growth = sprung ? m.wheelRadius : 1.0F, lift = sprung ? m.liftCm / 100.0F : 0.0F;
    p.maxTorque *= m.power;
    p.topSpeedKmh *= m.topSpeed;
    c.flight.topSpeed *= m.topSpeed;
    if (c.rotor) c.rotor->flight.cruise *= m.topSpeed, c.rotor->flight.boost *= m.topSpeed;
    if (c.airship) c.airship->cruise *= m.topSpeed, c.airship->boost *= m.topSpeed;
    if (c.boat) c.boat->topSpeedKmh *= m.topSpeed;
    if (c.hover) c.hover->topSpeedKmh *= m.topSpeed;
    // One the catalog gives outright is not worked out from the top speed.
    p.primaryTransmissionRatio /= m.topSpeed;
    p.mass *= m.mass;
    c.fuelRate *= m.fuelUse;
    c.damageTaken *= m.damage;
    c.trunk += m.trunk;
    float grown = 0;
    for (auto& w : c.wheels) {
        const float radius = w.radius * growth;
        grown = std::max(grown, radius - w.radius);
        // The wheel drops away from its arch by the lift and grows back towards it.
        w.archRise = std::max(0.0F, w.archRise + lift - (radius - w.radius));
        w.radius = radius;
        w.width *= m.wheelWidth;
        w.friction *= m.grip;
        w.maxFriction *= m.grip;
        // A stiffer spring settles less far: as much less sag keeps the body where the model has it.
        w.suspensionStrength *= m.spring;
        w.suspensionSag = std::min(w.suspensionSag / m.spring, w.suspensionLength);
        w.dampingCompression *= m.damping;
        w.dampingRelaxation *= m.damping;
    }
    c.wheelDrop += lift * kHavokToGame;
    c.stance += (lift + grown) * kHavokToGame;
}

// A mod's guns after those of the catalog entry `vehicle`.
inline void AddGuns(nlohmann::json& vehicle, const Mod& mod)
{
    if (!mod.weapons.empty() && !vehicle.contains("weapons")) {
        auto& list = vehicle["weapons"] = nlohmann::json::array();
        // The single form's meter and sound are in `turret` (ParseWeapons).
        if (const auto own = vehicle.find("weapon"); own != vehicle.end()) {
            auto gun = vehicles::detail::Group(vehicle, "turret");
            gun["weapon"] = *own;
            list.push_back(std::move(gun));
        }
    }
    for (const auto& [key, guns] : {std::pair{"weapons", &mod.weapons}, std::pair{"gunners", &mod.gunners}})
        for (const auto& gun : *guns) vehicle[key].push_back(gun);
}

// The point (Library::points) a trailer is hitched to when the mod that brings it names no `hitch`.
inline constexpr const char* kHitchPoint = "Hitch";

// `base` with `mods` fitted; `base` itself where what they set makes no vehicle of it. `points`: the vehicle's.
inline Config Fit(const Config& base, std::span<const Mod* const> mods, const std::map<std::string, Point>& points = {})
{
    Config out = base;
    auto entry = nlohmann::json();
    if (std::ranges::any_of(mods, [](const Mod* mod) { return !mod->set.is_null() || !mod->weapons.empty() || !mod->gunners.empty(); }))
        entry = nlohmann::json::parse(base.source, nullptr, false);
    if (entry.is_object()) {
        for (const auto* mod : mods)
            if (!mod->set.is_null()) entry.merge_patch(mod->set);
        for (const auto* mod : mods) AddGuns(entry, *mod);
        const auto hitch = points.find(kHitchPoint);
        if (const auto trailer = entry.find("trailer"); trailer != entry.end() && trailer->is_object() && !trailer->contains("hitch") && hitch != points.end())
            (*trailer)["hitch"] = {hitch->second.at.x, hitch->second.at.y, hitch->second.at.z};
    }
    if (entry.is_object())
        if (auto parsed = vehicles::detail::ParseVehicle(entry)) {
            // Other catalogs add to the paints (AddExtraPaints).
            parsed->paints = base.paints;
            parsed->source = base.source;
            parsed->key = base.key;
            out = std::move(*parsed);
        }
    for (const auto* mod : mods) Tune(out, *mod, Meets(base, Needs::kSprings));
    return out;
}

// The most stat rows a garage page shows: more leave its list fewer than five rows (FusionFramework's Workbench).
inline constexpr std::size_t kMostStats = 11;

// Past that, which wheels drive makes way, then the mass: what a vehicle's guns load is worth more.
inline void Trim(std::vector<Stat>& stats)
{
    for (const char* least : {"Drive", "Mass"})
        if (stats.size() > kMostStats) std::erase_if(stats, [label = i18n::Text(least)](const Stat& stat) { return stat.label == label; });
}

// A vehicle's stats with what a garage changes: VehicleStats less what no mod does, its engine, its armour and its ride.
// shortcut: a mod file that sets one of those shows no change for it; keep the row when a shipped mod does.
inline std::vector<Stat> ModStats(const Config& c)
{
    auto out = VehicleStats(c);
    for (const char* same : {"Seats", "Rider cover", "Drive"}) std::erase_if(out, [label = i18n::Text(same)](const Stat& stat) { return stat.label == label; });
    const auto whole = [](float v) { return static_cast<int>(std::lround(v)); };
    if (Meets(c, Needs::kEngine)) {
        out.insert(out.begin() + 1, {i18n::Text("Engine torque"), std::to_string(whole(c.physics.maxTorque)), c.physics.maxTorque});
    }
    if (Meets(c, Needs::kWheels)) out.push_back({i18n::Text("Grip"), i18n::Format("{:.2f}", c.wheels.front().friction), c.wheels.front().friction, true, 2});
    const float stopped = (1.0F - c.damageTaken) * 100.0F;
    out.push_back({i18n::Text("Armor"), i18n::Format("{}%", whole(stopped)), stopped});
    if (Meets(c, Needs::kSprings)) {
        const float raised = c.stance / kHavokToGame * 100.0F;
        out.push_back({i18n::Text("Ride height"), i18n::Format("{:+.0f} cm", raised), raised});
    }
    return out;
}

}
