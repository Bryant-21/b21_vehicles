#include "pch.h"

#include "VatsBridge.h"

#include "Armor.h"
#include "GameIDs.h"
#include "Gunfire.h"
#include "NiBasis.h"
#include "PartRules.h"
#include "UiText.h"
#include "Vehicles.h"

#include "fusionframework/FormLookup.h"
#include "fusionframework/Hooks.h"

#include <array>
#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <unordered_map>

// VATS only gathers actors and projectiles, so the vehicles in range are added beside the projectiles, through the
// engine's own add-target step, and a vehicle's parts beside the one PartInfo (its whole 3D) any non-actor gets. A
// proxy actor would have needed a race, AI and a skeleton made of each model's nodes. A hit's part is the one its path
// crossed (PartRules.h PathMiss), as most parts have no collision; one with a body of its own is hit when a shot strikes that.
namespace vehicles::vats {
namespace {
enum class TrackRepair { kBoth, kByHand, kTimed };
using parts::Kind;
using parts::Part;

constexpr std::uint32_t kRecord = 'VPRT';
// The vehicles round the player whose parts can be shot off (game units): beyond VATS's own range (fVATSMaxEngageDistance),
// which the add-target step checks.
constexpr float kNearby = 20000.0F;
// How often the vehicles round the player and their part nodes are looked up again, and parts shot off hidden again.
constexpr float kScanSeconds = 1.0F;
// Hits waiting for the main thread; a burst past it (a minigun's) adds nothing a frame later would not.
constexpr std::size_t kMostHits = 64;

// VATSMenuPrivate::PartInfo (56 bytes): an entry of the menu's part list. It holds a reference on `node` and on `effect`
// (a VatsEffectTarget, its refcount at +0); a null `part` means the target's whole 3D.
struct PartInfo {
    RE::BGSBodyPart* part;
    RE::NiAVObject* node;
    std::uint32_t* effect;
    std::int64_t unk18 = -1, unk20 = -1;
    float unk28 = -1, unk2C = -1;
    std::uint32_t unk30 = 0;
    std::uint16_t unk34 = 0;
};
static_assert(sizeof(PartInfo) == 56);

// VatsMenuObj's BSTArray<PartInfo, BSTSmallArrayHeapAllocator<896>>; capacity bit 31 marks the in-place buffer. Grown
// here, not through CommonLib's BSTArray: it never raises the capacity while the buffer stays in place.
struct PartArray {
    std::uint32_t capacity : 31;
    std::uint32_t local : 1;
    union {
        PartInfo* heap;
        std::byte stack[896];
    };
    std::uint32_t size;

    PartInfo* data() { return local ? reinterpret_cast<PartInfo*>(stack) : heap; }
    void Add(const PartInfo& info)
    {
        if (size == capacity) {
            const std::uint32_t grown = std::max(size + 1, capacity * 2);
            if (!local || grown * sizeof(PartInfo) > sizeof(stack)) {
                auto* moved = static_cast<PartInfo*>(RE::malloc(grown * sizeof(PartInfo)));
                std::memcpy(moved, data(), size * sizeof(PartInfo));
                if (!local) RE::free(heap);
                heap = moved;
                local = 0;
            }
            capacity = grown;
        }
        data()[size++] = info;
    }
};

// VatsMenuObj (the same on OG and AE): its targets, their order by heading ({target index, heading}), the selected one
// in that order, the part list and the one-part mode (a critical's: the first part alone).
constexpr std::ptrdiff_t kTargets = 544, kTargetCount = 560, kHeadings = 568, kHeadingCount = 584, kParts = 784, kSelected = 4656,
                         kOnePart = 5583;
static_assert(offsetof(PartArray, size) == 1688 - kParts);

template <class T>
T& At(void* menu, std::ptrdiff_t offset) { return *reinterpret_cast<T*>(static_cast<std::byte*>(menu) + offset); }

RE::TESObjectREFR* SelectedTarget(void* menu)
{
    const auto selected = At<std::uint32_t>(menu, kSelected);
    if (selected >= At<std::uint32_t>(menu, kHeadingCount)) return nullptr;
    const auto target = At<std::uint32_t*>(menu, kHeadings)[selected * 2];
    return target < At<std::uint32_t>(menu, kTargetCount) ? At<RE::TESObjectREFR**>(menu, kTargets)[target] : nullptr;
}

// Limbs VATS treats as plain parts: 1 and 5 bring the head shots' perks (CombatFormulas::GetVATSChanceToHit), 0x10 and
// 0x11 are the brain and the weapon.
RE::BGSBodyPartDefs::LIMB_ENUM LimbOf(Kind kind)
{
    using enum RE::BGSBodyPartDefs::LIMB_ENUM;
    switch (kind) {
    case Kind::kWheel: return kLeftLeg1;
    case Kind::kWing: return kLeftArm1;
    case Kind::kRotor: return kRightArm1;
    default: return kTorso;
    }
}

// A catalog entry's parts and a BGSBodyPart for each (its limb and to-hit chance, all VATS reads of a non-actor's part),
// made once and kept: the menu and its commands point at them.
struct Layout {
    std::vector<VatsPart> parts;
    std::vector<std::unique_ptr<std::array<std::byte, sizeof(RE::BGSBodyPart)>>> bodies;
    RE::BGSBodyPart* Body(std::size_t i) { return reinterpret_cast<RE::BGSBodyPart*>(bodies[i]->data()); }
};

struct Hit {
    std::uint32_t ref;
    std::uint8_t part;
    RE::ObjectRefHandle shooter;
    float damage;
};

// A part where the projectile threads can test shots against it, published every frame.
struct Target {
    std::uint32_t ref;
    std::uint8_t part;
    // Only compared with the node VATS aimed a shot at, never followed.
    std::uintptr_t node;
    parts::Bound bound;
    // A wheel's.
    std::optional<parts::Tyre> tyre;
    // Its own collision (a model's `solids`); compared, never followed.
    std::uintptr_t body = 0;
    // A track's, in the axes of the vehicle at `at`.
    std::optional<parts::TrackBox> track{};
    Basis axes{};
    Vec3 at{};
    Vec3 Local(Vec3 p) const { return axes.ApplyInverse(p - at); }
};

// A part that came off takes some of the vehicle's health with it (LossShare), so the vehicle can be repaired.
struct Loss {
    std::uint32_t ref;
    float damage;
    std::string node;
    Kind kind;
    std::optional<FormKey> explosion;
    RE::ObjectRefHandle shooter;
};

// A vehicle round the player, whether someone else drives it, and its part nodes, looked up every kScanSeconds.
struct Tracked {
    std::uint32_t ref;
    bool driven;
    struct Node {
        std::uint8_t part;
        RE::NiPointer<RE::NiAVObject> node;
        const Wheel* wheel;
    };
    std::vector<Node> nodes;
    // A tracked vehicle's sprockets and wheels, and their radius and half their width.
    struct Runs {
        RE::NiPointer<RE::NiAVObject> node;
        float radius, halfWidth;
    };
    RE::NiPointer<RE::NiAVObject> root;
    std::vector<Runs> runs;
    std::size_t firstTrack = 0;
};

// B21_Veh_TyreBurst and B21_Veh_PartBreak.
constexpr std::uint32_t kTyreBurst = 0xE32, kPartBreak = 0xE33;

// [Vehicles] bVehiclePartDamage, independent of the Gunner encounter's hull.
std::atomic<bool> enabled{false};
std::atomic<std::uint32_t> crewTarget{0};

// All below; the hit hook and the co-save handler run off the main thread.
std::mutex lock;
std::unordered_map<const Config*, Layout> layouts;
// Vehicle reference -> its damaged parts by node.
parts::Damage damaged;
std::vector<Hit> hits;
std::vector<Tracked> tracked;
struct Blast {
    Vec3 at;
    RE::ObjectRefHandle owner;
};
std::vector<Blast> blasts;
TrackRepair trackRepair = TrackRepair::kBoth;
float scan = 0;
// The wheel masks need publishing again (a part came off or back, a load).
bool dirty = false;

// Read without the lock: by the projectile threads, and by the wheel casts on Havok's threads (vehicle -> bit i: its
// config.wheels[i] is off).
std::atomic<std::shared_ptr<const std::vector<Target>>> targets;
std::atomic<std::shared_ptr<const std::unordered_map<std::uint32_t, std::uint32_t>>> wheelMasks;
std::atomic<std::shared_ptr<const std::unordered_map<std::uint32_t, std::uint8_t>>> trackMasks;

Layout& LayoutOf(const Config& config)
{
    auto [it, made] = layouts.try_emplace(&config);
    if (made) {
        it->second.parts = parts::PartsOf(config);
        for (const auto& part : it->second.parts) {
            auto* body = reinterpret_cast<RE::BGSBodyPart*>(
                it->second.bodies.emplace_back(std::make_unique<std::array<std::byte, sizeof(RE::BGSBodyPart)>>())->data());
            body->data.type = static_cast<std::uint8_t>(LimbOf(part.kind));
            body->data.toHitChance = static_cast<std::uint8_t>(part.chance);
        }
    }
    return it->second;
}

RE::TESObjectREFR* Lookup(std::uint32_t id) { return RE::TESForm::GetFormByID<RE::TESObjectREFR>(id); }

// A landing gear folded away is culled above its wheels.
bool Hidden(const RE::NiAVObject* node)
{
    for (; node; node = node->parent)
        if (node->GetAppCulled()) return true;
    return false;
}

// --- Targets ---

using CollectTargetsFn = std::uintptr_t (*)(bool);
using ForEachProjectileFn = bool (*)(void*, void**);
CollectTargetsFn originalCollectTargets = nullptr;
ForEachProjectileFn originalForEachProjectile = nullptr;

// The vehicles the collection under way adds (CollectPotentialTargets' thread), gathered before it takes the projectile
// manager's lock.
thread_local std::vector<RE::ObjectRefHandle> gathered;
thread_local bool collecting = false;

std::vector<RE::ObjectRefHandle> Gather()
{
    std::vector<RE::ObjectRefHandle> found;
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* tes = RE::TES::GetSingleton();
    if (!player || !tes) return found;
    tes->ForEachReferenceInRange(player->data.location, kNearby, [&](RE::TESObjectREFR* ref) {
        if (ref && VehicleConfig(*ref) && ref->Get3D() && !ref->IsDisabled() && !Wrecked(*ref))
            found.push_back(ref->GetHandle());
        return RE::BSContainer::ForEachResult::kContinue;
    });
    return found;
}

// Only a vehicle someone else drives: still, empty ones cluttered VATS (play test 2026-12-11).
std::uintptr_t CollectTargets(bool restricted)
{
    const auto crew = crewTarget.load();
    if (!enabled && !crew) return originalCollectTargets(restricted);
    gathered.clear();
    if (auto* ref = crew ? Lookup(crew) : nullptr; ref && !Wrecked(*ref)) gathered.push_back(ref->GetHandle());
    if (enabled) {
        const std::scoped_lock guard(lock);
        for (const auto& vehicle : tracked)
            if (auto* ref = vehicle.driven && vehicle.ref != crew ? Lookup(vehicle.ref) : nullptr) gathered.push_back(ref->GetHandle());
    }
    collecting = true;
    const auto result = originalCollectTargets(restricted);
    collecting = false;
    gathered.clear();
    return result;
}

// `each` holds {bool* restricted, the add-target step's context}.
bool ForEachProjectile(void* projectiles, void** each)
{
    const bool result = originalForEachProjectile(projectiles, each);
    if (!std::exchange(collecting, false)) return result;
    static REL::Relocation<bool (*)(RE::ObjectRefHandle&, bool)> valid{ids::VatsIsValidTarget};
    static REL::Relocation<void (*)(void*, RE::TESObjectREFR*)> add{ids::VatsAddTarget};
    auto* const* captures = static_cast<void* const*>(*each);
    for (auto handle : gathered) {
        auto ref = handle.get();
        auto* root = ref ? ref->Get3D() : nullptr;
        if (!root || !valid(handle, *static_cast<const bool*>(captures[0]))) continue;
        // Range and the sight ray go to a non-actor's location: a vehicle's origin is on the ground under it.
        const auto location = ref->data.location;
        static_cast<RE::NiPoint3&>(ref->data.location) = root->worldBound.center;
        add(captures[1], ref.get());
        ref->data.location = location;
    }
    return result;
}

// --- Parts ---

using CollectPartsFn = std::uintptr_t (*)(void*);
CollectPartsFn originalCollectParts = nullptr;

std::uintptr_t CollectParts(void* menu)
{
    const auto result = originalCollectParts(menu);
    if (!enabled && !crewTarget) return result;
    auto* ref = SelectedTarget(menu);
    const auto* config = ref ? VehicleConfig(*ref) : nullptr;
    auto* root = ref ? ref->Get3D() : nullptr;
    auto& list = At<PartArray>(menu, kParts);
    if (!config || !root || list.size != 1) return result;
    static REL::Relocation<std::uint32_t* (*)(void*, RE::NiAVObject*)> makeEffect{ids::VatsEffectTargetCtor};
    const std::scoped_lock guard(lock);
    auto& layout = LayoutOf(*config);
    list.data()[0].part = layout.Body(0);
    if (!enabled || At<bool>(menu, kOnePart)) return result;
    for (std::size_t i = 1; i < layout.parts.size(); ++i) {
        auto* node = root->GetObjectByName(RE::BSFixedString(layout.parts[i].node));
        if (!node || Hidden(node) || node->worldBound.fRadius <= 0) continue;
        auto* effect = makeEffect(RE::malloc(168), node);
        ++*effect;
        node->IncRefCount();
        list.Add({layout.Body(i), node, effect});
    }
    return result;
}

// --- Hits ---

using ProcessImpactsFn = bool (*)(RE::Projectile*);
ProcessImpactsFn originalProcessImpacts = nullptr;

// How far on from the chassis' collision, which may stand out as far as a track, a shot still reaches it (game units).
constexpr float kIntoTrack = 20.0F;

// The projectile's thread: each new impact's path, back from where it struck to where it was fired, against every
// part round the player; the part VATS aimed it at wins where it crossed it, else the one crossed nearest its middle.
// What lies behind an armor plate that stopped it is not hit.
void Struck(RE::Projectile& projectile, const std::vector<armor::Stopped>& stopped)
{
    const auto list = targets.load();
    if (!list || list->empty()) return;
    const auto shooter = projectile.shooter.get();
    const auto aimed = reinterpret_cast<std::uintptr_t>(projectile.targetLimbObj.get());
    Vec3 heading = ToVec(projectile.movementDirection);
    if (heading.Length() < 0.5F) heading = ToVec(projectile.velocity);
    if (heading.Length() < 1e-3F) return;
    heading = heading * (1.0F / heading.Length());
    std::optional<bool> breaksTrack;
    for (std::size_t i = 0; i < projectile.impacts.size(); ++i) {
        const auto& impact = projectile.impacts[static_cast<std::uint32_t>(i)];
        if (impact.processed) continue;
        const auto plate = std::ranges::find(stopped, i, &armor::Stopped::impact);
        const auto shielded = [&](std::uint32_t ref, Vec3 at) { return plate != stopped.end() && plate->ref == ref && Dot(at - plate->at, heading) > 0; };
        const Vec3 to = ToVec(impact.location);
        const float back = std::max(projectile.distanceMoved, shooter ? (to - ToVec(shooter->data.location)).Length() : 0.0F);
        const Vec3 from = to - heading * back;
        const auto struck = reinterpret_cast<std::uintptr_t>(impact.colObj.get());
        const Target* best = nullptr;
        float nearest = 1.0F;
        for (const auto& target : *list) {
            if (target.track) {
                // A shot past the track into the ground beside it crosses it as well.
                const auto enters = target.track->Enters(target.Local(from), target.Local(to + heading * kIntoTrack));
                if (!enters || shielded(target.ref, from + (to - from) * *enters)) continue;
                if (!breaksTrack) breaksTrack = armor::BreaksTrack(projectile, back);
                if (!*breaksTrack) continue;
                best = &target;
                break;
            }
            if (shielded(target.ref, target.bound.centre)) continue;
            // VATS has rolled its hit already, so a shot it aimed at a wheel needs only the bound.
            if ((target.node == aimed && parts::PathMiss(target.bound, from, to) <= 1.0F) || (target.body && target.body == struck)) {
                best = &target;
                break;
            }
            if (target.body) continue;
            const float miss = target.tyre ? parts::TyreMiss(*target.tyre, target.bound.centre, from, to) : parts::PathMiss(target.bound, from, to);
            if (miss <= nearest) {
                nearest = miss;
                best = &target;
            }
        }
        if (!best) continue;
        const std::scoped_lock guard(lock);
        if (hits.size() < kMostHits) hits.push_back({best->ref, best->part, projectile.shooter, projectile.power * projectile.damage});
    }
}

bool ProcessImpacts(RE::Projectile* projectile)
{
    if (!projectile) return originalProcessImpacts(projectile);
    const auto stopped = armor::Judge(*projectile);
    if (enabled) Struck(*projectile, stopped);
    const bool done = originalProcessImpacts(projectile);
    armor::PutBack(*projectile, stopped);
    return done;
}

std::int8_t SideOf(const RE::NiAVObject& root, const RE::NiAVObject& node)
{
    return Dot(ToVec(node.worldBound.center) - ToVec(root.world.translate), FromNi(root.world.rotate).c0) < 0 ? -1 : 1;
}

// Its own riders' shots and its own guns' never hit it.
bool Rides(const RE::ObjectRefHandle& shooter, RE::TESObjectREFR& vehicle)
{
    const auto who = shooter.get();
    auto* actor = who ? who->As<RE::Actor>() : nullptr;
    return who.get() == &vehicle || (actor && RiddenBy(*actor) == &vehicle);
}

// Every part that is off, and what goes with it, drawn or not.
void ShowLost(RE::TESObjectREFR& ref, const std::map<std::string, Part>& parts, bool shown)
{
    auto* root = ref.Get3D();
    const auto* config = VehicleConfig(ref);
    if (!root || !config) return;
    const auto show = [&](const std::string& node) {
        auto* object = root->GetObjectByName(RE::BSFixedString(node));
        if (!object) return;
        object->SetAppCulled(!shown);
        RE::bhkWorld::EnableCollision(object, shown, true, true);
    };
    for (const auto& part : LayoutOf(*config).parts) {
        const auto found = parts.find(part.node);
        if (found == parts.end() || !found->second.off) continue;
        show(part.node);
        for (const auto& node : part.with) show(node);
    }
}

// A reloaded 3D draws every part again.
void KeepHidden()
{
    for (const auto& [id, parts] : damaged) {
        auto* ref = Lookup(id);
        if (ref && !Wrecked(*ref)) ShowLost(*ref, parts, false);
    }
}

void Say(const std::string& text) { RE::SendHUDMessage::ShowHUDMessage(text.c_str(), nullptr, true, true); }

std::optional<Loss> Take(const Hit& hit)
{
    auto* ref = Lookup(hit.ref);
    const auto* config = ref ? VehicleConfig(*ref) : nullptr;
    auto* root = ref ? ref->Get3D() : nullptr;
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!config || !root || Wrecked(*ref) || (config->airship && InvulnerableAirship()) || (GodMode() && player && RiddenBy(*player) == ref) || Rides(hit.shooter, *ref)) return {};
    const auto& layout = LayoutOf(*config);
    if (hit.part >= layout.parts.size()) return {};
    const auto& part = layout.parts[hit.part];
    if (part.kind == Kind::kTrack) {
        auto& state = damaged[hit.ref][part.node];
        if (state.off) return {};
        const bool right = part.node == parts::kTrackNodes[1];
        state = {.damage = hit.damage, .off = true, .kind = part.kind, .side = static_cast<std::int8_t>(right ? 1 : -1)};
        KeepHidden();
        dirty = true;
        if (player && RiddenBy(*player) == ref) Say(right ? i18n::Text("Right track broken") : i18n::Text("Left track broken"));
        spdlog::info("vehicles: {:08X} lost its {} track", hit.ref, right ? "right" : "left");
        return Loss{hit.ref, 0, part.node, part.kind, part.explosion, hit.shooter};
    }
    auto* node = root->GetObjectByName(RE::BSFixedString(part.node));
    if (!node || Hidden(node)) return {};
    auto& state = damaged[hit.ref][part.node];
    const float takesOff = part.health * static_cast<float>(config->health);
    if (state.damage == 0) spdlog::info("vehicles: {:08X} {} hit ({:.0f} damage takes it off)", hit.ref, part.node, takesOff);
    state.kind = part.kind;
    state.damage += hit.damage / Durability();
    if (!parts::ShotOff(state.damage, part.health, config->health)) return {};
    state.off = true;
    state.side = SideOf(*root, *node);
    KeepHidden();
    dirty = true;
    spdlog::info("vehicles: {:08X} lost its {} after {:.0f} damage", hit.ref, part.node, state.damage);
    return Loss{hit.ref, parts::LossShare(part) * static_cast<float>(config->health), part.node, part.kind, part.explosion, hit.shooter};
}

// The vehicles round the player and their part nodes, for PublishTargets.
void Track()
{
    tracked.clear();
    // A deleted reference's id may be reused.
    std::erase_if(damaged, [](const auto& entry) {
        auto* ref = Lookup(entry.first);
        return ref && ref->IsDeleted();
    });
    for (const auto& handle : Gather()) {
        const auto ref = handle.get();
        const auto* config = ref ? VehicleConfig(*ref) : nullptr;
        auto* root = ref ? ref->Get3D() : nullptr;
        if (!config || !root) continue;
        const auto& layout = LayoutOf(*config);
        Tracked vehicle{ref->GetFormID(), DrivenByNpc(*ref), {}, {}, {}, 0};
        if (const auto track = std::ranges::find(layout.parts, Kind::kTrack, &VatsPart::kind); track != layout.parts.end()) {
            vehicle.root.reset(root);
            vehicle.firstTrack = static_cast<std::size_t>(track - layout.parts.begin());
            const auto add = [&](const std::string& name, float radius, float halfWidth) {
                if (auto* node = root->GetObjectByName(RE::BSFixedString(name))) vehicle.runs.push_back({RE::NiPointer<RE::NiAVObject>(node), radius, halfWidth});
            };
            for (const auto& wheel : config->wheels) add(wheel.node, wheel.radius * kHavokToGame, wheel.width * 0.5F * kHavokToGame);
            for (const auto& part : config->tracks) add(part.node, part.radius, parts::kLeastHalfWidth);
        }
        for (std::size_t i = 1; i < layout.parts.size(); ++i)
            if (auto* node = root->GetObjectByName(RE::BSFixedString(layout.parts[i].node))) {
                const auto wheel = std::ranges::find(config->wheels, layout.parts[i].node, &Wheel::node);
                vehicle.nodes.push_back({static_cast<std::uint8_t>(i), RE::NiPointer<RE::NiAVObject>(node), wheel != config->wheels.end() ? &*wheel : nullptr});
            }
        tracked.push_back(std::move(vehicle));
    }
}

// Where the parts are this frame.
void PublishTargets()
{
    auto list = std::make_shared<std::vector<Target>>();
    for (const auto& vehicle : tracked)
        for (const auto& [part, node, wheel] : vehicle.nodes) {
            if (Hidden(node.get()) || node->worldBound.fRadius <= 0) continue;
            Target target{vehicle.ref, part, reinterpret_cast<std::uintptr_t>(node.get()), {ToVec(node->worldBound.center), node->worldBound.fRadius}, {}};
            if (wheel)
                target.tyre = parts::Tyre{FromNi(node->world.rotate).c0, wheel->radius * kHavokToGame, std::max(wheel->width * 0.5F * kHavokToGame, parts::kLeastHalfWidth)};
            target.body = reinterpret_cast<std::uintptr_t>(node->collisionObject.get());
            list->push_back(std::move(target));
        }
    for (const auto& vehicle : tracked) {
        if (!vehicle.root) continue;
        const auto& world = vehicle.root->world;
        for (std::size_t side = 0; side < 2; ++side) {
            const auto part = static_cast<std::uint8_t>(vehicle.firstTrack + side);
            if (const auto found = damaged.find(vehicle.ref); found != damaged.end())
                if (const auto state = found->second.find(std::string(parts::kTrackNodes[side])); state != found->second.end() && state->second.off) continue;
            Target target{vehicle.ref, part, 0, {}, {}, 0, parts::TrackBox{}, FromNi(world.rotate), ToVec(world.translate)};
            for (const auto& run : vehicle.runs)
                if (const Vec3 centre = target.Local(ToVec(run.node->world.translate)); (centre.x > 0) == (side == 1)) target.track->Add(centre, run.radius, run.halfWidth);
            if (target.track->Any()) list->push_back(std::move(target));
        }
    }
    targets.store(std::move(list));
}

// Every kScanSeconds: broken tracks near the player mend by themselves, unless [Vehicles] sTrackRepair leaves the
// player's to them.
void MendTracks()
{
    for (auto& [id, parts] : damaged) {
        auto* ref = Lookup(id);
        if (!ref || Wrecked(*ref)) continue;
        const bool waits = trackRepair == TrackRepair::kByHand && !DrivenByNpc(*ref);
        for (auto it = parts.begin(); it != parts.end();) {
            auto& part = it->second;
            if (part.kind != Kind::kTrack || !part.off || (waits && part.mending > parts::kTrackByHandSeconds) || (part.mending -= kScanSeconds) > 0) {
                ++it;
                continue;
            }
            ShowLost(*ref, parts, true);
            spdlog::info("vehicles: {:08X} has its {} track back", id, part.side > 0 ? "right" : "left");
            it = parts.erase(it);
            dirty = true;
            if (auto* player = RE::PlayerCharacter::GetSingleton(); player && RiddenBy(*player) == ref) Say(i18n::Text("Track repaired"));
        }
    }
    std::erase_if(damaged, [](const auto& entry) { return entry.second.empty(); });
}

// Blasts that struck nothing themselves, against the tracks beside them.
void BlastTracks()
{
    const auto list = targets.load();
    for (const auto& blast : std::exchange(blasts, {}))
        if (list)
            for (const auto& target : *list)
                if (target.track && target.track->Distance(target.Local(blast.at)) <= ballistics::kTrackBlastReach && hits.size() < kMostHits)
                    hits.push_back({target.ref, target.part, blast.owner, 0});
}

void PublishWheels()
{
    auto lostTracks = std::make_shared<std::unordered_map<std::uint32_t, std::uint8_t>>();
    for (const auto& [id, parts] : damaged)
        for (const auto& [node, part] : parts)
            if (part.off && part.kind == Kind::kTrack) (*lostTracks)[id] |= part.side > 0 ? ballistics::kRightTrack : ballistics::kLeftTrack;
    trackMasks.store(std::move(lostTracks));
    auto masks = std::make_shared<std::unordered_map<std::uint32_t, std::uint32_t>>();
    for (const auto& [id, parts] : damaged) {
        auto* ref = Lookup(id);
        const auto* config = ref ? VehicleConfig(*ref) : nullptr;
        std::uint32_t lost = 0;
        for (std::size_t i = 0; config && i < config->wheels.size() && i < 32; ++i)
            if (const auto found = parts.find(config->wheels[i].node); found != parts.end() && found->second.off) lost |= 1u << i;
        if (lost) (*masks)[id] = lost;
    }
    wheelMasks.store(std::move(masks));
}

// --- Co-save ---

void Save(const F4SE::SerializationInterface* serial)
{
    const std::scoped_lock guard(lock);
    if (damaged.empty() || !serial->OpenRecord(kRecord, 1)) return;
    for (const auto& [id, nodes] : damaged)
        for (const auto& [node, part] : nodes) {
            if (node.empty() || node.size() > parts::kMaxNodeBytes) continue;
            const auto size = static_cast<std::uint32_t>(node.size());
            if (!serial->WriteRecordData(id) || !serial->WriteRecordData(size) || !serial->WriteRecordData(node.data(), size) ||
                !serial->WriteRecordData(part.damage) || !serial->WriteRecordData(part.off) || !serial->WriteRecordData(part.kind) ||
                !serial->WriteRecordData(part.side)) {
                spdlog::error("vehicles: failed to write VPRT damage for {:08X}", id);
                return;
            }
        }
}

bool Load(const F4SE::SerializationInterface* serial, std::uint32_t type, std::uint32_t version, std::uint32_t length)
{
    if (type != kRecord) return false;
    const std::scoped_lock guard(lock);
    // Off, the parts a save had lost are back.
    if (version != 1 || !enabled) return true;
    if (!parts::ReadDamage(*serial, length, damaged))
        spdlog::warn("vehicles: malformed VPRT co-save ({} bytes), kept complete entries before the error", length);
    dirty = true;
    return true;
}

void Revert()
{
    const std::scoped_lock guard(lock);
    damaged.clear();
    hits.clear();
    dirty = true;
}

const std::map<std::string, Part>* DamagedOf(const RE::TESObjectREFR& ref)
{
    const auto found = damaged.find(ref.GetFormID());
    return found == damaged.end() ? nullptr : &found->second;
}
}

void InstallImpacts()
{
    static bool installed = false;
    if (std::exchange(installed, true)) return;
    if (!fusionframework::hooks::Install(fusionframework::hooks::Hook{ids::ProjectileProcessImpacts, reinterpret_cast<void*>(&ProcessImpacts),
                                             reinterpret_cast<void**>(&originalProcessImpacts)},
            "vehicles: shots at parts and armor"))
        spdlog::error("vehicles: shots take no parts off and armor models stop nothing");
}

static void Install()
{
    static bool installed = false;
    if (std::exchange(installed, true)) return;
    using fusionframework::hooks::Hook;
    InstallImpacts();
    const std::array hooks{Hook{ids::VatsCollectPotentialTargets, reinterpret_cast<void*>(&CollectTargets), reinterpret_cast<void**>(&originalCollectTargets)},
        Hook{ids::VatsForEachProjectile, reinterpret_cast<void*>(&ForEachProjectile), reinterpret_cast<void**>(&originalForEachProjectile)},
        Hook{ids::VatsCollectTargetableParts, reinterpret_cast<void*>(&CollectParts), reinterpret_cast<void**>(&originalCollectParts)}};
    if (!fusionframework::hooks::Install(hooks, "vehicles: VATS"))
        spdlog::error("vehicles: VATS does not target vehicles");
}

void SetCrewTarget(std::uint32_t id)
{
    if (id) Install();
    crewTarget = id;
}

void SetEnabled(bool on)
{
    if (on) Install();
    if (enabled.exchange(on) && !on) ResetParts();
}

void ResetParts()
{
    const std::scoped_lock guard(lock);
    for (const auto& [id, parts] : damaged)
        if (auto* ref = Lookup(id)) ShowLost(*ref, parts, true);
    damaged.clear();
    hits.clear();
    tracked.clear();
    scan = 0;
    blasts.clear();
    targets.store(nullptr);
    wheelMasks.store(nullptr);
    trackMasks.store(nullptr);
}

fusionframework::cosave::Handler CoSave() { return {.save = Save, .load = Load, .revert = Revert}; }

void Frame(float delta)
{
    if (!enabled) return;
    std::vector<Loss> losses;
    {
        const std::scoped_lock guard(lock);
        BlastTracks();
        for (const auto& hit : std::exchange(hits, {}))
            if (const auto loss = Take(hit)) losses.push_back(*loss);
        if ((scan -= delta) <= 0) {
            scan = kScanSeconds;
            Track();
            MendTracks();
            KeepHidden();
        }
        PublishTargets();
        if (std::exchange(dirty, false)) PublishWheels();
    }
    for (const auto& loss : losses) {
        auto* ref = Lookup(loss.ref);
        if (!ref) continue;
        auto* root = ref->Get3D();
        // A track has no node of its own.
        auto* node = root && loss.kind == Kind::kTrack ? root : root ? root->GetObjectByName(RE::BSFixedString(loss.node)) : nullptr;
        auto* explosion = loss.explosion ? fusionframework::forms::LookupForm<RE::BGSExplosion>(loss.explosion->local, loss.explosion->plugin) : nullptr;
        auto* cell = ref->GetParentCell();
        if (explosion && node && cell)
            gunfire::Explode(*explosion, *cell, loss.shooter.get().get(), nullptr, ToVec(node->worldBound.center), FromNi(root->world.rotate));
        else gunfire::StartSound(fusionframework::forms::LookupForm<RE::BGSSoundDescriptorForm>(loss.kind == Kind::kWheel ? kTyreBurst : kPartBreak, "B21_Vehicles.esp"), node);
        // The vehicles' damage hook divides it again.
        if (loss.damage > 0) DamageUnresisted(*ref, loss.damage * Durability());
    }
}

void Repair(RE::TESObjectREFR& ref)
{
    const std::scoped_lock guard(lock);
    const auto found = damaged.find(ref.GetFormID());
    if (found == damaged.end()) return;
    ShowLost(ref, found->second, true);
    damaged.erase(found);
    dirty = true;
}

void Refit(RE::TESObjectREFR& ref)
{
    const std::scoped_lock guard(lock);
    if (const auto found = damaged.find(ref.GetFormID()); found != damaged.end()) ShowLost(ref, found->second, true);
    scan = 0;
}

std::uint32_t LostWheels(std::uint32_t ref)
{
    const auto masks = wheelMasks.load();
    if (!masks) return 0;
    const auto found = masks->find(ref);
    return found == masks->end() ? 0 : found->second;
}

std::uint8_t LostTracks(std::uint32_t ref)
{
    const auto masks = trackMasks.load();
    if (!masks) return 0;
    const auto found = masks->find(ref);
    return found == masks->end() ? 0 : found->second;
}

void SetTrackRepair(std::string_view how) { trackRepair = how == "hand" ? TrackRepair::kByHand : how == "timed" ? TrackRepair::kTimed : TrackRepair::kBoth; }

void Exploded(Vec3 at, RE::ObjectRefHandle owner)
{
    if (!enabled) return;
    const std::scoped_lock guard(lock);
    if (blasts.size() < kMostHits) blasts.push_back({at, owner});
}

bool TrackWaits(const RE::TESObjectREFR& ref)
{
    if (trackRepair == TrackRepair::kTimed) return false;
    const std::scoped_lock guard(lock);
    const auto* parts = DamagedOf(ref);
    return parts && std::ranges::any_of(*parts, [](const auto& entry) {
        return entry.second.off && entry.second.kind == Kind::kTrack && entry.second.mending > parts::kTrackByHandSeconds;
    });
}

void FixTracks(const RE::TESObjectREFR& ref)
{
    const std::scoped_lock guard(lock);
    if (const auto found = damaged.find(ref.GetFormID()); found != damaged.end())
        for (auto& [node, part] : found->second)
            if (part.kind == Kind::kTrack) part.mending = std::min(part.mending, parts::kTrackByHandSeconds);
}

plane::Wings WingsOf(const RE::TESObjectREFR& ref)
{
    const std::scoped_lock guard(lock);
    plane::Wings wings;
    if (const auto* parts = DamagedOf(ref))
        for (const auto& [node, part] : *parts)
            if (part.off && part.kind == Kind::kWing) (part.side < 0 ? wings.left : wings.right) = 0;
    return wings;
}

bool LostLift(const RE::TESObjectREFR& ref)
{
    const std::scoped_lock guard(lock);
    const auto* parts = DamagedOf(ref);
    return parts && std::ranges::any_of(*parts, [](const auto& entry) { return entry.second.off && (entry.second.kind == Kind::kRotor || entry.second.kind == Kind::kWing); });
}
}
