#include "pch.h"

#include "NiBasis.h"
#include "RideGun.h"
#include "RiderPose.h"
#include "RiderRules.h"
#include "RiderSolve.h"

#include "fusionframework/BoneTree.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <format>
#include <mutex>
#include <string>
#include <unordered_set>
#include <vector>

namespace vehicles::pose {
namespace {

using namespace solve;

// A moving part of the held gun and its place in the gun's own model.
struct GunPart {
    RE::NiPointer<RE::NiAVObject> node;
    RE::NiTransform rest;
    float slideScale;
};

// A posed rider. `rig`, `asked` and `parts` are written by the main thread and read by whichever thread updates the
// scene graph; `gun` (the raised gun's 3D, which `parts` are of) only by the main thread.
struct Rider {
    Rig rig;
    Pose asked;
    std::atomic<const RE::BSFlattenedBoneTree*> posed{nullptr};
    RE::NiPointer<RE::NiAVObject> gun;
    std::vector<GunPart> parts;
    // The tree's world at the last pose, and the pose HoldLast kept from it (each bone from the tree's world).
    RE::NiTransform drawn;
    std::vector<RE::NiTransform> held;
};
std::mutex lock;
std::array<Rider, kSlots> riders;

Rider* Find(const RE::BSFlattenedBoneTree& tree)
{
    const auto found = std::ranges::find_if(riders, [&](const Rider& r) { return r.posed.load(std::memory_order_relaxed) == &tree; });
    return found == riders.end() ? nullptr : &*found;
}


// A bone with a node of its own takes its world from that node (the pass copies it into the bone array), and a
// pass that does not update the node, as a second one in a frame, hands back the world this file wrote. Posing
// that again would double the tilt and the lean (a rider rolled 60 degrees on a bike leaned 30). So before a pass
// each such node gets back the world the engine last gave it.
void Unpose(RE::BSFlattenedBoneTree& tree, Rig& r)
{
    if (r.kept.size() != static_cast<std::size_t>(tree.boneCount)) return;
    for (std::int32_t index = 0; index < tree.boneCount; ++index) {
        auto* node = tree.bone[index].node.get();
        const auto& kept = r.kept[index];
        if (node && kept.posed && std::memcmp(&node->world, &kept.after, sizeof(RE::NiTransform)) == 0) node->world = kept.before;
    }
    for (const auto& carried : r.carried) {
        auto* held = tree.bone[carried.bone].node.get();
        auto* node = held ? held->IsNode() : nullptr;
        if (!node) continue;
        for (auto& child : node->children) {
            if (child.get() != carried.object || std::memcmp(&child->world, &carried.after, sizeof(RE::NiTransform)) != 0) continue;
            child->world = carried.before;
            child->worldBound.center = carried.centre;
        }
    }
}

// Culling walks down the tree by its nodes' bounds, which the pass made round the un-posed place: in first person that
// is behind the camera, and the Pip-Boy would not be drawn at all. `node` and all above it are grown round `child`.
void Enclose(RE::BSFlattenedBoneTree& tree, RE::NiAVObject* node, const RE::NiAVObject& child)
{
    for (RE::NiAVObject* above = node; above; above = above == &tree ? nullptr : above->parent) {
        const Ball grown = Enclosing({ToVec(above->worldBound.center), above->worldBound.fRadius}, {ToVec(child.worldBound.center), child.worldBound.fRadius});
        above->worldBound.center = ToNi(grown.centre);
        above->worldBound.fRadius = grown.radius;
    }
}

bool Under(const RE::BSFlattenedBoneTree& tree, std::int32_t index, std::int32_t root)
{
    for (; index >= 0; index = tree.bone[index].parent) {
        if (index == root) return true;
    }
    return false;
}

// What hangs on a bone's node without being skinned to the skeleton (the Pip-Boy, a holstered weapon) took its
// place from that node before the bone was posed, so it is updated again from the posed node. Otherwise the Pip-Boy
// stays by the lap, where the sit animation holds the arm. Only the object on the bone is touched: the engine
// updates what is under it, as Classic Holstered Weapons swaps its holster models under WeaponRifleBone while a
// walk of our own read their freed children. Not what hangs under `placed` (PlaceGun's).
void Carry(RE::BSFlattenedBoneTree& tree, Rig& r, const RE::NiUpdateData& pass, std::int32_t placed)
{
    r.carried.clear();
    std::unordered_set<const RE::NiAVObject*> skeleton;
    for (std::int32_t index = 0; index < tree.boneCount; ++index) {
        // A node another mod inserts between two bones (Uneducated Shooter's PelvisInserted, Spine1Inserted...) has
        // the skeleton's own bones under it, posed already: updated again they folded the rider flat across the seat.
        for (const RE::NiAVObject* up = tree.bone[index].node.get(); up && up != &tree; up = up->parent) skeleton.insert(up);
    }
    RE::NiUpdateData data = pass;
    data.flags &= ~1u;  // no controllers: they ran in the pass
    for (std::int32_t index = 0; index < tree.boneCount; ++index) {
        const auto& kept = r.kept[index];
        auto* held = tree.bone[index].node.get();
        auto* node = held ? held->IsNode() : nullptr;
        if (!node || std::memcmp(&kept.before, &kept.after, sizeof(RE::NiTransform)) == 0 || Under(tree, index, placed)) continue;
        for (auto& child : node->children) {
            if (!child || child->GetAppCulled() || skeleton.contains(child.get())) continue;
            Carried moved{index, child.get(), child->world, {}, child->worldBound.center};
            child->UpdateDownwardPass(data, 0);
            moved.after = child->world;
            r.carried.push_back(moved);
            Enclose(tree, node, *child);
        }
    }
}

// The right hand's weapon, with the model its 3D was made from.
const RE::BIPOBJECT* HeldGun(const RE::BipedAnim& biped)
{
    for (auto slot = std::to_underlying(RE::BIPED_OBJECT::kEditorTotal); slot < std::to_underlying(RE::BIPED_OBJECT::kTotal); ++slot) {
        const auto& object = biped.object[slot];
        if (object.partClone && object.part && object.parent.object && object.parent.object->Is(RE::ENUM_FORM_ID::kWEAP)) return &object;
    }
    return nullptr;
}

// The bolt is stationary in most pistol clips, including the revolvers. Travel relative to the 10mm's WPNFireSingleReady.
float SlideScale(const RE::BGSObjectInstance& pistol)
{
    const auto* keywords = static_cast<const RE::BGSKeywordForm*>(pistol.object->As<RE::TESObjectWEAP>());
    const auto has = [&](std::uint32_t id) {
        const auto* keyword = RE::TESForm::GetFormByID<RE::BGSKeyword>(id);
        return keyword && keywords->HasKeyword(keyword, pistol.instanceData.get());
    };
    if (has(0x04C7EA)) return 1.0F;  // AnimsFP10mm
    if (has(0x0DC8E8)) return 0.72F;  // AnimsDeliverer
    if (has(0x0723A1) && !has(0x03F89B)) return 1.14F;  // AnimsReceiverHandmadePipeSA, without AnimsLargeMag
    return 0;
}

// A gun's moving parts (WeaponBolt, WeaponMagazine, WeaponTrigger...) hang under nodes whose locals the character graph
// writes, from the skeleton's bones of those names. A seated rider with the weapon holstered plays no clip of it, and
// the graph gives them the skeleton's own rest instead: the bolt and magazine a hand's width off and the trigger turned
// round, the 10mm drawn in pieces (play test 2026-12-09). While the gun is up its parts take their places in its own
// model, as a dropped weapon shows them.
std::vector<GunPart> PartsOf(const RE::BIPOBJECT& gun)
{
    std::vector<GunPart> parts;
    RE::BSModelDB::DBTraits::ArgsType args{};
    args.prepareAfterLoad = true;
    args.performProcess = true;
    args.loadTextures = true;
    std::vector<RE::NiPointer<RE::NiNode>> models;
    const auto add = [&](const char* path) {
        RE::NiPointer<RE::NiNode> model;
        if (path && *path && RE::BSModelDB::Demand(path, &model, args) == RE::BSResource::ErrorCode::kNone && model)
            models.push_back(std::move(model));
    };
    // The 10mm's base is a dummy. Its fitted receiver supplies the moving nodes, as on other modular pistols.
    if (gun.modExtra && gun.modExtra->values) {
        for (const auto& entry : gun.modExtra->GetIndexData()) {
            if (entry.disabled) continue;
            if (const auto* mod = RE::TESForm::GetFormByID<RE::BGSMod::Attachment::Mod>(entry.objectID)) add(mod->GetModel());
        }
    }
    add(gun.part->GetModel());
    RE::BSVisit::TraverseScenegraphObjects(gun.partClone.get(), [&](RE::NiAVObject* object) {
        if (object != gun.partClone.get() && std::string_view(object->name.c_str()).starts_with("Weapon")) {
            for (const auto& model : models) {
                const auto* rest = model->GetObjectByName(object->name);
                if (!rest) continue;
                parts.push_back({RE::NiPointer<RE::NiAVObject>(object), rest->local, object->name == "WeaponBolt" ? SlideScale(gun.parent) : 0.0F});
                break;
            }
        }
        return RE::BSVisitControl::kContinue;
    });
    spdlog::debug("vehicles: {:08X} rider gun, {} models, {} moving nodes", gun.parent.object->GetFormID(), models.size(), parts.size());
    return parts;
}

// A node with a collision object (a gun's root, receiver and magazine) whose body is not keyframed takes its place from
// its parent only while kResetPos is set, and that update clears it: the next one leaves the node with the body
// (bhkNPCollisionObject::UpdateWorldData). So a second pass sets it again, as Actor::MoveHavok does, or the gun stays
// where its bone was before the pose.
void FollowNodes(RE::NiAVObject& object)
{
    RE::BSVisit::TraverseScenegraphObjects(&object, [](RE::NiAVObject* under) {
        if (auto* collision = netimmerse_cast<RE::bhkNPCollisionObject*>(under->collisionObject.get()))
            collision->flags.flags |= std::to_underlying(RE::bhkNPCollisionObjectBase::Flag::kResetPos);
        return RE::BSVisitControl::kContinue;
    });
}

// The gun gets there through a node pass from the WEAPON node, given the local of its posed world for that pass only,
// as B21_DualWield places its guns: that pass also places the parts from their model's locals. Each node keeps the
// previous world the engine's pass gave it, or the motion vectors smear the gun under TAA (B21_DualWield's SecondPass).
void PlaceGun(RE::BSFlattenedBoneTree& tree, const Rig& r, const std::vector<GunPart>& parts, float slide, RE::NiUpdateData data, std::uint32_t flags)
{
    auto* node = r.weapon >= 0 ? tree.bone[r.weapon].node.get() : nullptr;
    auto* parent = node ? node->parent : nullptr;
    if (!parent) return;
    std::vector<std::pair<RE::NiAVObject*, RE::NiTransform>> previous;
    const auto keep = [&](const auto& self, RE::NiAVObject& object) -> void {
        previous.emplace_back(&object, object.previousWorld);
        if (auto* inner = object.IsNode()) {
            for (auto& child : inner->children) {
                if (child) self(self, *child);
            }
        }
    };
    keep(keep, *node);
    const RE::NiTransform animated = node->local;
    const Basis axes = FromNi(parent->world.rotate);
    const float scale = parent->world.scale != 0.0F ? parent->world.scale : 1.0F;
    node->local.rotate = ToNi(Compose(Transposed(axes), FromNi(node->world.rotate)));
    node->local.translate = ToNi(axes.ApplyInverse(ToVec(node->world.translate) - ToVec(parent->world.translate)) * (1.0F / scale));
    node->local.scale = node->world.scale / scale;
    for (const auto& part : parts) {
        part.node->local = part.rest;
        part.node->local.translate.y -= slide * part.slideScale;
    }
    FollowNodes(*node);
    data.flags &= ~1u;
    node->UpdateDownwardPass(data, flags);
    node->local = animated;
    // Bit for bit the posed world, which is how the next pass's Unpose knows it as this file's.
    node->world = tree.bone[r.weapon].world;
    for (const auto& [object, world] : previous) object->previousWorld = world;
    Enclose(tree, parent, *node);
}

void BeforePass(RE::BSFlattenedBoneTree& tree, RE::NiUpdateData&, std::uint32_t)
{
    if (!Find(tree)) return;
    const std::scoped_lock guard(lock);
    if (auto* rider = Find(tree)) Unpose(tree, rider->rig);
}

void AfterPass(RE::BSFlattenedBoneTree& tree, RE::NiUpdateData& data, std::uint32_t flags)
{
    if (!Find(tree)) return;
    const std::scoped_lock guard(lock);
    auto* rider = Find(tree);
    if (!rider) return;
    auto& [rig, asked, _, gunOf, parts, drawnPose, heldPose] = *rider;
    // The raised Pip-Boy is on the first-person arm: hands kept on the controls would hold it out of view.
    if (asked.firstPerson && PipboyUp()) return;
    const bool keeps = rig.kept.size() == static_cast<std::size_t>(tree.boneCount);
    for (std::int32_t index = 0; keeps && index < tree.boneCount; ++index) rig.kept[index].before = tree.bone[index].world;
    if (asked.mounting) ApplyMount(tree, rig, asked);
    else Apply(tree, rig, asked);
    if (const float held = asked.mounting ? asked.mounting->held : 0.0F; held > 0 && rider->held.size() == static_cast<std::size_t>(tree.boneCount)) {
        for (std::int32_t index = 0; index < tree.boneCount; ++index)
            tree.bone[index].world = Mixed(tree.bone[index].world, OutOf(tree.world, rider->held[index]), held);
    }
    rider->drawn = tree.world;
    // The nodes get the finished pose in one write each: the player's Havok Cloth job (CBBE's physics body, the cloth
    // tails of modded races) reads them from another thread, and caught between the solve's turns it drew those
    // meshes twisted across the seat.
    for (std::int32_t index = 0; rig.part.size() == static_cast<std::size_t>(tree.boneCount) && index < tree.boneCount; ++index) {
        if (auto* node = tree.bone[index].node.get()) node->world = tree.bone[index].world;
    }
    for (std::int32_t index = 0; keeps && index < tree.boneCount; ++index) {
        rig.kept[index].after = tree.bone[index].world;
        rig.kept[index].posed = true;
    }
    const bool gun = asked.aim && rig.weapon >= 0;
    if (keeps) Carry(tree, rig, data, gun ? rig.weapon : -1);
    if (gun) PlaceGun(tree, rig, parts, asked.shot.slide, data, flags);
}

}  // namespace

bool PipboyUp()
{
    // The camera's own flag is only set when the Pip-Boy took it out of third person.
    const auto* camera = RE::PlayerCamera::GetSingleton();
    auto* pipboy = RE::PipboyManager::GetSingleton();
    return (camera && camera->pipboyMode) || (pipboy && (pipboy->pipboyOpening || pipboy->pipboyClosing || pipboy->QPipboyActive()));
}

void Install()
{
    // The rider's body first (100); B21_DualWield poses its arms over it (200).
    fusionframework::bonetree::BeforePass(100, &BeforePass);
    fusionframework::bonetree::AfterPass(100, &AfterPass);
}

void Set(RE::Actor& rider, const Pose& pose, std::size_t slot)
{
    if (slot >= kSlots) return;
    auto& [rig, asked, posed, gun, parts, drawnPose, heldPose] = riders[slot];
    const auto& biped = rider.GetBiped(pose.firstPerson);
    auto* root = biped ? biped->GetRoot() : nullptr;
    const auto* tree = root ? RE::BSUtilities::GetFlattenedBoneTree(root) : nullptr;
    const auto* held = pose.aim && biped ? HeldGun(*biped) : nullptr;
    // Held, the 3D keeps its address from being another gun's.
    RE::NiPointer<RE::NiAVObject> raised(held ? held->partClone.get() : nullptr);
    const bool regun = raised != gun;
    auto heldParts = regun && held ? PartsOf(*held) : std::vector<GunPart>{};
    const std::scoped_lock guard(lock);
    if (regun) {
        gun = std::move(raised);
        parts = std::move(heldParts);
    }
    // The skeleton is rebuilt when the rider's 3D is (equipment, a load). A swap from one posed skeleton to another is
    // counted and logged at most every ten seconds: a swap every frame would leave every other frame unposed.
    if (const auto* was = posed.load(std::memory_order_relaxed); tree != was) {
        static std::int64_t logged = 0;
        static int swaps = 0;
        const auto now = std::chrono::steady_clock::now().time_since_epoch() / std::chrono::seconds(1);
        if (was && tree && ++swaps && now - logged >= 10) {
            spdlog::info("vehicles: the rider's skeleton changed {} times (now {} person)", std::exchange(swaps, 0), pose.firstPerson ? "first" : "third");
            logged = now;
        }
        rig = tree ? Build(*tree) : Rig{};
    }
    asked = pose;
    if (pose.aim) {
        asked.shot = ridegun::Motion(rider, pose.firstPerson);
        asked.stock = ridegun::Stock(rider);
        asked.handling = ridegun::Handling(rider);
    }
    posed.store(tree, std::memory_order_relaxed);
}

void LogWorn(const RE::Actor& driver)
{
    // It walks models other mods may swap at any time: never for a player who did not ask for it.
    if (!spdlog::should_log(spdlog::level::debug)) return;
    static const RE::BSFlattenedBoneTree* logged = nullptr;
    static std::chrono::steady_clock::time_point next;
    const auto now = std::chrono::steady_clock::now();
    const std::scoped_lock guard(lock);
    const auto& rig = riders[0].rig;
    const auto* tree = riders[0].posed.load(std::memory_order_relaxed);
    if (!tree) logged = nullptr;
    const auto& biped = driver.GetBiped(false);
    if (!tree || !biped || !biped->GetRoot() || RE::BSUtilities::GetFlattenedBoneTree(biped->GetRoot()) != tree || now < next) return;
    if (rig.kept.size() != static_cast<std::size_t>(tree->boneCount) || !std::ranges::any_of(rig.kept, &Kept::posed)) return;
    next = now + std::chrono::seconds(1);

    // How far an object is from where its parent has it.
    const auto off = [](const RE::NiAVObject& object) {
        if (!object.parent) return 0.0F;
        const auto& up = object.parent->world;
        return (ToVec(object.world.translate) - ToVec(up.translate) - FromNi(up.rotate).Apply(ToVec(object.local.translate)) * up.scale).Length();
    };
    std::string lines;
    bool astray = false;
    for (const auto& object : biped->object) {
        auto* part = object.partClone.get();
        if (!part) continue;
        std::string path;
        std::int32_t bone = -1;
        const RE::NiAVObject* hung = part;
        for (const RE::NiAVObject* up = part; up && up != tree && bone < 0; up = up->parent) {
            path += std::format("{}{}", path.empty() ? "" : " < ", up->name.c_str());
            for (std::int32_t index = 0; index < tree->boneCount && bone < 0; ++index)
                if (tree->bone[index].node.get() == up) bone = index;
            if (bone < 0) hung = up;
        }
        // Its own flag is not enough: the engine hides a sheathed weapon by the hand's node.
        bool hidden = false;
        for (const RE::NiAVObject* up = part; up; up = up->parent) hidden |= up->GetAppCulled();
        if (hidden) continue;
        float worst = 0;
        bool rigid = false, body = false;
        std::string at;
        const auto measure = [&](const auto& self, RE::NiAVObject& under) -> void {
            auto* shape = under.IsGeometry();
            if (under.GetAppCulled() || (shape && shape->skinInstance)) return;
            rigid |= shape != nullptr;
            body |= under.collisionObject != nullptr;
            if (const float miss = off(under); miss > worst) worst = miss, at = under.name.c_str();
            if (auto* node = under.IsNode())
                for (auto& child : node->children)
                    if (child) self(self, *child);
        };
        measure(measure, *part);
        if (!rigid) continue;
        const bool carried = std::ranges::any_of(rig.carried, [&](const Carried& c) { return c.object == hung; });
        const float bent = bone < 0 ? 0.0F : (ToVec(tree->bone[bone].node->world.translate) - ToVec(tree->bone[bone].world.translate)).Length();
        const float posed = bone < 0 ? 0.0F : (ToVec(rig.kept[bone].after.translate) - ToVec(rig.kept[bone].before.translate)).Length();
        astray |= worst > 1.0F || bent > 1.0F;
        lines += std::format("\n  {:08X} slot {}: {}{}; carried {}, collision {}, its bone moved {:.1f} by the pose and {:.1f} from its node; off by {:.1f}{}",
            object.parent.object ? object.parent.object->GetFormID() : 0, &object - biped->object, path, bone < 0 ? " (no bone)" : "", carried, body,
            posed, bent, worst, at.empty() ? "" : " at " + at);
    }
    if (logged == tree && !astray) return;
    logged = tree;
    next = now + std::chrono::seconds(10);
    spdlog::debug("vehicles: the rider wears{}", lines);
}

void Clear(std::size_t slot)
{
    if (slot >= kSlots || !riders[slot].posed.exchange(nullptr, std::memory_order_relaxed)) return;
    const std::scoped_lock guard(lock);
    riders[slot].rig.carried.clear();
    riders[slot].parts.clear();
    riders[slot].gun.reset();
}

void HoldLast(std::size_t slot)
{
    if (slot >= kSlots) return;
    const std::scoped_lock guard(lock);
    auto& rider = riders[slot];
    rider.held.clear();
    for (const auto& kept : rider.rig.kept) {
        if (!kept.posed) return rider.held.clear();
        rider.held.push_back(Into(rider.drawn, kept.after));
    }
}

}
