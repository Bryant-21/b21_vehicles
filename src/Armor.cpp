#include "pch.h"

#include "Armor.h"

#include "ArmorRules.h"
#include "GameIDs.h"
#include "Gunfire.h"
#include "NiBasis.h"
#include "Vehicles.h"

#include "fusionframework/FormLookup.h"

#include <RE/B/BSModelDB.h>

#include <atomic>
#include <chrono>
#include <cstring>
#include <memory>
#include <mutex>
#include <unordered_map>

namespace vehicles::armor {
namespace {
using namespace ballistics;
using Clock = std::chrono::steady_clock;

// As VATS's vehicles (VatsBridge.cpp): farther ones are hit rarely, and take it on their health.
constexpr float kNearby = 20000.0F, kScanSeconds = 1.0F;

struct Rig {
    std::vector<Armor> plates;
    // Each plate's node at rest in the vehicle, undone.
    std::vector<ballistics::Frame> restBack;
};

// A vehicle where the projectile threads can test shots against it, published every frame.
struct Posed {
    std::uint32_t ref;
    std::shared_ptr<const Rig> rig;
    std::vector<ballistics::Frame> frames;
    Vec3 centre;
    float radius;
};

struct Tracked {
    std::uint32_t ref;
    std::shared_ptr<const Rig> rig;
    RE::NiPointer<RE::NiAVObject> root;
    std::vector<RE::NiPointer<RE::NiAVObject>> nodes;
};

struct Shot {
    Round round;
    // The share of its muzzle speed it set off with; under 1 it has glanced off a plate.
    float speed = 1.0F;
};

struct Ricochet {
    RE::TESObjectWEAP* weapon = nullptr;
    RE::BGSProjectile* projectile = nullptr;
    RE::BGSExplosion* explosion = nullptr;
    RE::ObjectRefHandle shooter, vehicle;
    Vec3 at, way, normal;
    float damage = 0, power = 1.0F;
    Shot shot;
    // A shell flies on; a bullet only sparks.
    bool flies = false;
};

// A shell's blast goes off a moment after its hit was judged and shares its fate.
struct Fate {
    std::uint32_t ref;
    const RE::BGSExplosion* explosion;
    Vec3 at;
    bool through;
    Clock::time_point when;
};
constexpr auto kFateLasts = std::chrono::milliseconds(1500);
constexpr float kFateReach = 200.0F;

std::atomic<bool> used{false};
std::atomic<std::shared_ptr<const std::vector<Posed>>> posed;
std::unordered_map<std::uint32_t, Round> known;

// Main thread.
std::map<const Config*, std::shared_ptr<const Rig>> rigs;
std::vector<Tracked> tracked;
float scan = 0;

std::mutex lock;
std::vector<std::pair<RE::ObjectRefHandle, Shot>> tagged;
std::vector<Ricochet> ricochets;
std::vector<Fate> fates;

ballistics::Frame FrameOf(const RE::NiTransform& t) { return {FromNi(t.rotate), ToVec(t.translate), t.scale}; }

// Where `node` stands under `root`, the root's own place left out.
ballistics::Frame RestOf(const RE::NiAVObject* node, const RE::NiAVObject* root)
{
    ballistics::Frame f;
    for (; node && node != root; node = node->parent) f = Within(FrameOf(node->local), f);
    return f;
}

RE::NiPointer<RE::NiNode> Model(const char* path)
{
    RE::NiPointer<RE::NiNode> model;
    if (!path || !*path) return model;
    RE::BSModelDB::DBTraits::ArgsType args{};
    args.prepareAfterLoad = true;
    args.performProcess = true;
    args.loadTextures = false;
    if (RE::BSModelDB::Demand(path, &model, args) != RE::BSResource::ErrorCode::kNone) model.reset();
    return model;
}

// A shape's triangles in the vehicle's frame, from the copy the engine keeps beside the graphics card's. Empty: not readable.
std::vector<Triangle> TrianglesOf(RE::BSTriShape& shape, const ballistics::Frame& frame)
{
    const auto* data = static_cast<const RE::BSGraphics::TriShape*>(shape.rendererData);
    if (!data || !data->vertexBuffer || !data->indexBuffer || !data->vertexBuffer->data || !data->indexBuffer->data) return {};
    auto desc = data->vertexDesc;
    const std::size_t stride = desc.GetSize(), count = shape.numVertices, indices = std::size_t{shape.numTriangles} * 3;
    const bool full = desc.HasFlag(RE::BSGraphics::Vertex::VF_FULLPREC);
    if (stride < (full ? 12U : 6U) || count * stride > data->vertexBuffer->dataSize || indices * 2 > data->indexBuffer->dataSize) return {};
    const auto* vertices = static_cast<const std::byte*>(data->vertexBuffer->data);
    const auto* index = static_cast<const std::uint16_t*>(data->indexBuffer->data);
    const auto at = [&](std::size_t i) {
        Vec3 v;
        if (full) std::memcpy(&v, vertices + i * stride, sizeof(v));
        else {
            std::uint16_t half[3];
            std::memcpy(half, vertices + i * stride, sizeof(half));
            v = {FromHalf(half[0]), FromHalf(half[1]), FromHalf(half[2])};
        }
        return frame.Apply(v);
    };
    std::vector<Triangle> out;
    out.reserve(shape.numTriangles);
    for (std::size_t i = 0; i + 2 < indices; i += 3) {
        if (index[i] >= count || index[i + 1] >= count || index[i + 2] >= count) return {};
        out.push_back({at(index[i]), at(index[i + 1]), at(index[i + 2])});
    }
    return out;
}

void ForShapes(RE::NiAVObject* object, auto&& each)
{
    if (!object) return;
    if (auto* shape = object->IsTriShape()) return each(*shape);
    if (auto* node = object->IsNode())
        for (auto& child : node->children) ForShapes(child.get(), each);
}

std::shared_ptr<const Rig> ReadRig(const Config& config, const char* vehicleModel)
{
    const auto& catalog = *config.ballistics;
    auto rig = std::make_shared<Rig>();
    for (const auto& mesh : catalog.malformed) spdlog::warn("vehicles: {}: armor plate {} has no thickness (mm); it is left out", config.editorId, mesh);
    const auto model = Model(catalog.model.c_str());
    if (!model) {
        spdlog::error("vehicles: {}: its armor model Meshes\\{} did not load; it takes every hit as a vehicle without armor", config.editorId, catalog.model);
        return rig;
    }
    // A mesh with several materials is several shapes under one node, so a plate's name may be either's.
    const auto plateOf = [&](const RE::NiAVObject* object) -> const Ballistics::Plate* {
        for (; object && object != model.get(); object = object->parent)
            for (const auto& plate : catalog.plates)
                if (object->name == std::string_view(plate.mesh)) return &plate;
        return nullptr;
    };
    const auto vehicle = Model(vehicleModel);
    std::map<const Ballistics::Plate*, std::size_t> at;
    ForShapes(model.get(), [&](RE::BSTriShape& shape) {
        const auto* plate = plateOf(&shape);
        if (!plate) return spdlog::warn("vehicles: {}: the armor model's mesh {} is not in its `plates`; it stops nothing", config.editorId, shape.name.c_str());
        const auto triangles = TrianglesOf(shape, RestOf(&shape, model.get()));
        if (triangles.empty()) return spdlog::error("vehicles: {}: armor plate {} could not be read; it stops nothing", config.editorId, plate->mesh);
        const auto [found, made] = at.try_emplace(plate, rig->plates.size());
        if (made) {
            auto* node = plate->node.empty() || !vehicle ? nullptr : vehicle->GetObjectByName(RE::BSFixedString(plate->node));
            if (!plate->node.empty() && !node)
                spdlog::warn("vehicles: {}: armor plate {}: the vehicle has no node {}; the plate stays with the hull", config.editorId, plate->mesh, plate->node);
            rig->plates.push_back({plate->mesh, plate->mm * plate->strength, node ? plate->node : "", {}});
            rig->restBack.push_back(node ? Invert(RestOf(node, vehicle.get())) : ballistics::Frame{});
        }
        auto& all = rig->plates[found->second].triangles;
        all.insert(all.end(), triangles.begin(), triangles.end());
    });
    for (const auto& plate : catalog.plates)
        if (!at.contains(&plate)) spdlog::warn("vehicles: {}: armor plate {} has no mesh in {}", config.editorId, plate.mesh, catalog.model);
    spdlog::info("vehicles: {}: {} armor plates", config.editorId, rig->plates.size());
    for (const auto& plate : rig->plates)
        spdlog::debug("vehicles: {}: plate {}: {:.0f} mm, {} triangles, {}", config.editorId, plate.name, plate.mm, plate.triangles.size(),
            plate.node.empty() ? "on the hull" : "on " + plate.node);
    return rig;
}

void Track()
{
    tracked.clear();
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* tes = RE::TES::GetSingleton();
    if (!player || !tes) return;
    std::vector<RE::NiPointer<RE::TESObjectREFR>> found;
    tes->ForEachReferenceInRange(player->data.location, kNearby, [&](RE::TESObjectREFR* ref) {
        const auto* config = ref ? VehicleConfig(*ref) : nullptr;
        if (config && config->ballistics && !ref->IsDisabled() && !Wrecked(*ref)) found.emplace_back(ref);
        return RE::BSContainer::ForEachResult::kContinue;
    });
    for (const auto& ref : found) {
        auto* root = ref->Get3D();
        const auto* config = VehicleConfig(*ref);
        const auto* base = ref->GetObjectReference();
        const auto* furniture = base ? base->As<RE::TESFurniture>() : nullptr;
        if (!root || !furniture) continue;
        auto& rig = rigs[config];
        if (!rig) rig = ReadRig(*config, furniture->GetModel());
        if (rig->plates.empty()) continue;
        Tracked vehicle{ref->GetFormID(), rig, RE::NiPointer<RE::NiAVObject>(root), {}};
        for (const auto& plate : rig->plates)
            vehicle.nodes.emplace_back(plate.node.empty() ? root : root->GetObjectByName(RE::BSFixedString(plate.node)));
        tracked.push_back(std::move(vehicle));
    }
}

void Publish()
{
    auto list = std::make_shared<std::vector<Posed>>();
    for (const auto& vehicle : tracked) {
        Posed p{vehicle.ref, vehicle.rig, {}, ToVec(vehicle.root->worldBound.center), vehicle.root->worldBound.fRadius};
        for (std::size_t i = 0; i < vehicle.nodes.size(); ++i) {
            const auto* node = vehicle.nodes[i] ? vehicle.nodes[i].get() : vehicle.root.get();
            p.frames.push_back(Within(FrameOf(node->world), vehicle.rig->restBack[i]));
        }
        list->push_back(std::move(p));
    }
    posed.store(std::move(list));
}

const Round* KnownRound(const RE::TESForm* form)
{
    const auto found = form ? known.find(form->GetFormID()) : known.end();
    return found != known.end() ? &found->second : nullptr;
}

const RE::BGSProjectile* BaseOf(const RE::Projectile& projectile)
{
    const auto* base = projectile.GetObjectReference();
    return base ? base->As<RE::BGSProjectile>() : nullptr;
}

Shot ShotOf(RE::Projectile& projectile)
{
    {
        const std::scoped_lock guard(lock);
        if (!tagged.empty())
            for (const auto handle = projectile.GetHandle(); const auto& [shot, own] : tagged)
                if (shot == handle) return own;
    }
    const auto* base = BaseOf(projectile);
    const auto* weapon = projectile.weaponSource.object;
    for (const RE::TESForm* form : std::initializer_list<const RE::TESForm*>{base, weapon, projectile.ammoSource})
        if (const auto* round = KnownRound(form)) return {*round};
    ballistics::Shot shot{.physical = projectile.damage, .blast = projectile.explosion ? projectile.explosion->data.damage : 0.0F,
        .flame = base && (base->data.flags & std::to_underlying(RE::BGSProjectile::BGSProjectileFlags::kMotionFlamethrower)) != 0};
    const auto* data = static_cast<const RE::TESObjectWEAP::InstanceData*>(projectile.weaponSource.instanceData.get());
    if (!data && weapon && weapon->Is(RE::ENUM_FORM_ID::kWEAP)) data = &static_cast<const RE::TESObjectWEAP*>(weapon)->weaponData;
    if (data && data->damageTypes)
        for (const auto& [type, value] : *data->damageTypes) shot.energy += static_cast<float>(value.i);
    return {Estimate(shot)};
}

const char* NameOf(Outcome outcome)
{
    return outcome == Outcome::kPenetrated ? "penetrated" : outcome == Outcome::kRicochet ? "ricochet" : "stopped";
}

const Posed* Find(const std::vector<Posed>& list, std::uint32_t ref)
{
    const auto found = std::ranges::find(list, ref, &Posed::ref);
    return found != list.end() ? &*found : nullptr;
}

// Whether something at `from` that goes through `mm` reaches the vehicle's middle.
bool Reaches(const Posed& vehicle, Vec3 from, float mm, const char* what)
{
    // From a little farther out: a blast on the hull may be just inside its plates.
    constexpr float kOutside = 100.0F;
    const Vec3 way = from - vehicle.centre;
    const float length = way.Length();
    if (length < 1.0F) return true;
    const auto plate = FirstPlate(vehicle.rig->plates, vehicle.frames, from + way * (kOutside / length), vehicle.centre);
    const bool through = !plate || mm >= vehicle.rig->plates[plate->plate].mm;
    spdlog::debug("vehicles: {:08X} {}: {}, goes through {:.1f} mm: {}", vehicle.ref, what,
        plate ? std::format("plate {} ({:.0f} mm)", vehicle.rig->plates[plate->plate].name, vehicle.rig->plates[plate->plate].mm) : "no plate in the way", mm,
        through ? "damaged" : "stopped");
    return through;
}

// FXBulletImpactRicochet3D, and FXBulletImpactMetalSolid under a shell's.
constexpr std::uint32_t kRicochetSound = 0x0482C5, kShellSound = 0x03285C;

void Glance(const Ricochet& r)
{
    const auto vehicle = r.vehicle.get();
    auto* cell = vehicle ? vehicle->GetParentCell() : nullptr;
    if (!cell) return;
    const auto sound = [&](std::uint32_t id) { gunfire::PlaySoundAt(fusionframework::forms::LookupForm<RE::BGSSoundDescriptorForm>(id, "Fallout4.esm"), ToNi(r.at)); };
    sound(kRicochetSound);
    SpawnSparks(*cell, r.normal, r.at, r.flies ? 3.0F : 1.0F);
    if (!r.flies) return;
    sound(kShellSound);
    const auto shooter = r.shooter.get();
    if (!shooter) return;
    // Clear of the hull's collision, which may stand out from its plates.
    constexpr float kClear = 40.0F;
    const auto shot = gunfire::Launch(*r.weapon, *r.projectile, *shooter, cell, r.at + r.normal * kClear, r.way, r.projectile->data.speed * kDeflectedSpeed);
    const auto flying = shot.get();
    if (auto* p = flying ? flying->As<RE::Projectile>() : nullptr) {
        p->damage = r.damage * kDeflectedDamage;
        p->power = r.power;
        p->explosion = r.explosion;
        const std::scoped_lock guard(lock);
        tagged.emplace_back(shot, Shot{r.shot.round, r.shot.speed * kDeflectedSpeed});
    }
}
}

void SetRounds(const std::map<FormKey, Round>& rounds)
{
    known.clear();
    for (const auto& [key, round] : rounds) {
        if (const auto id = fusionframework::forms::LookupFormID(key.local, key.plugin)) known.emplace(id, round);
        else spdlog::warn("vehicles: penetration: {}|{:06X} is not loaded", key.plugin, key.local);
    }
    for (const auto& [plugin, local, round] : kKnown)
        if (const auto id = fusionframework::forms::LookupFormID(local, plugin)) known.emplace(id, round);
}

void Use(const Config& config)
{
    if (config.ballistics) used = true;
}

void Frame(float delta)
{
    {
        const std::scoped_lock guard(lock);
        std::erase_if(tagged, [](const auto& entry) { return !entry.first.get(); });
    }
    if (!used) return;
    if ((scan -= delta) <= 0) {
        scan = kScanSeconds;
        Track();
    }
    Publish();
    std::vector<Ricochet> due;
    {
        const std::scoped_lock guard(lock);
        due = std::exchange(ricochets, {});
        std::erase_if(fates, [now = Clock::now()](const Fate& f) { return now - f.when > kFateLasts; });
    }
    for (const auto& r : due) Glance(r);
}

void Reset()
{
    rigs.clear();
    tracked.clear();
    scan = 0;
    posed.store(nullptr);
    const std::scoped_lock guard(lock);
    tagged.clear();
    ricochets.clear();
    fates.clear();
}

void Tag(RE::ObjectRefHandle shot, const Round& round)
{
    if (!shot) return;
    const std::scoped_lock guard(lock);
    tagged.emplace_back(shot, Shot{round});
}

bool BreaksTrack(RE::Projectile& projectile, float distance)
{
    const auto shot = ShotOf(projectile);
    return ballistics::BreaksTrack(shot.round, distance * kGameToHavok, projectile.explosion ? projectile.explosion->data.damage : 0.0F, shot.speed);
}

std::vector<Stopped> Judge(RE::Projectile& projectile)
{
    std::vector<Stopped> out;
    const auto list = used ? posed.load() : nullptr;
    if (!list || list->empty()) return out;
    Vec3 heading = ToVec(projectile.movementDirection);
    if (heading.Length() < 0.5F) heading = ToVec(projectile.velocity);
    if (heading.Length() < 1e-3F) return out;
    heading = heading * (1.0F / heading.Length());
    std::optional<Shot> shot;
    const auto shooter = projectile.shooter.get();
    for (std::size_t i = 0; i < projectile.impacts.size(); ++i) {
        auto& impact = projectile.impacts[static_cast<std::uint32_t>(i)];
        if (impact.processed) continue;
        const auto hit = impact.collidee.get();
        const auto* vehicle = hit ? Find(*list, hit->GetFormID()) : nullptr;
        if (!vehicle) continue;
        if (!shot) shot = ShotOf(projectile);
        const Vec3 at = ToVec(impact.location);
        const float flown = std::max(projectile.distanceMoved, shooter ? (at - ToVec(shooter->data.location)).Length() : 0.0F);
        // The collision may stand out from the plates or in from them.
        const float reach = vehicle->radius * 2.0F;
        const auto plate = FirstPlate(vehicle->rig->plates, vehicle->frames, at - heading * std::min(flown, reach), at + heading * reach);
        const auto* blast = projectile.explosion;
        const auto fate = [&](bool through) {
            if (!blast) return;
            const std::scoped_lock guard(lock);
            fates.push_back({vehicle->ref, blast, at, through, Clock::now()});
        };
        if (!plate) {
            spdlog::debug("vehicles: {:08X} hit where it has no plate", vehicle->ref);
            fate(true);
            continue;
        }
        const auto& armor = vehicle->rig->plates[plate->plate];
        auto verdict = ballistics::Judge(shot->round, armor.mm, plate->angleDeg, flown * kGameToHavok, shot->speed);
        spdlog::debug("vehicles: {:08X} plate {}: {:.0f} mm at {:.0f} degrees, {:.0f} m; goes through {:.1f} mm: {}", vehicle->ref, armor.name, armor.mm,
            plate->angleDeg, flown * kGameToHavok, verdict.penetration, NameOf(verdict.outcome));
        if (verdict.outcome == Outcome::kPenetrated) {
            fate(true);
            continue;
        }
        out.push_back({i, impact.collidee, vehicle->ref, plate->at});
        if (verdict.outcome == Outcome::kRicochet) {
            auto* weapon = projectile.weaponSource.object ? projectile.weaponSource.object->As<RE::TESObjectWEAP>() : nullptr;
            auto* base = const_cast<RE::BGSProjectile*>(BaseOf(projectile));
            // A shell glances off once, or two close plates would pass it between them for good.
            const bool flies = weapon && base && projectile.explosion && shot->speed >= 1.0F;
            const std::scoped_lock guard(lock);
            ricochets.push_back({weapon, base, projectile.explosion, projectile.shooter, impact.collidee, plate->at, Deflected(heading, plate->normal), plate->normal,
                projectile.damage, projectile.power, *shot, flies});
            // It goes off where it lands next (Projectile::CheckExplosion reads this after the impacts).
            if (flies) projectile.explosion = nullptr;
        }
        if (projectile.explosion) fate(false);
        impact.collidee.reset();
    }
    return out;
}

void PutBack(RE::Projectile& projectile, const std::vector<Stopped>& stopped)
{
    for (const auto& s : stopped)
        if (s.impact < projectile.impacts.size()) projectile.impacts[static_cast<std::uint32_t>(s.impact)].collidee = s.vehicle;
}

bool LetsBlast(const RE::TESObjectREFR& vehicle, const RE::Explosion& blast)
{
    const auto list = used ? posed.load() : nullptr;
    const auto* target = list ? Find(*list, vehicle.GetFormID()) : nullptr;
    const auto* object = target ? blast.GetObjectReference() : nullptr;
    const auto* base = object ? object->As<RE::BGSExplosion>() : nullptr;
    if (!base) return true;
    const Vec3 at = ToVec(blast.data.location);
    {
        const std::scoped_lock guard(lock);
        for (const auto& f : fates)
            if (f.ref == target->ref && f.explosion == base && (f.at - at).Length() <= kFateReach && Clock::now() - f.when <= kFateLasts) return f.through;
    }
    return Reaches(*target, at, base->data.damage * kBlastMmPerDamage, "blast");
}

bool LetsSwing(const RE::TESObjectREFR& vehicle, const RE::TESObjectREFR& attacker, float damage)
{
    const auto list = used ? posed.load() : nullptr;
    const auto* target = list ? Find(*list, vehicle.GetFormID()) : nullptr;
    // From the attacker's chest.
    return !target || Reaches(*target, ToVec(attacker.data.location) + kUp * 80.0F, damage * kMeleeMmPerDamage, "swing");
}
}
