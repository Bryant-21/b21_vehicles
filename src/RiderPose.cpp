#include "pch.h"

#include "NiBasis.h"
#include "RiderPose.h"
#include "RiderRules.h"
#include "RiderSolve.h"

#include "fusionframework/BoneTree.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_set>
#include <vector>

namespace vehicles::pose {
namespace {

using namespace solve;

// A posed rider. `rig` and `asked` are written by the main thread and read by whichever thread updates the scene graph.
struct Rider {
    Rig rig;
    Pose asked;
    std::atomic<const RE::BSFlattenedBoneTree*> posed{nullptr};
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
        if (std::memcmp(&carried.object->world, &carried.after, sizeof(RE::NiTransform)) != 0) continue;
        carried.object->world = carried.before;
        carried.object->worldBound.center = carried.centre;
    }
}

// What hangs on a bone's node without being skinned to the skeleton (the Pip-Boy, a holstered weapon) took its
// place from that node before the bone was posed, so it is updated again from the posed node. Otherwise the Pip-Boy
// stays by the lap, where the sit animation holds the arm. Only the object on the bone is touched: the engine
// updates what is under it, as Classic Holstered Weapons swaps its holster models under WeaponRifleBone while a
// walk of our own read their freed children.
void Carry(RE::BSFlattenedBoneTree& tree, Rig& r, const RE::NiUpdateData& pass)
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
        if (!node || std::memcmp(&kept.before, &kept.after, sizeof(RE::NiTransform)) == 0) continue;
        for (auto& child : node->children) {
            if (!child || child->GetAppCulled() || skeleton.contains(child.get())) continue;
            Carried moved{child, child->world, {}, child->worldBound.center};
            child->UpdateDownwardPass(data, 0);
            moved.after = child->world;
            r.carried.push_back(std::move(moved));
            // Culling walks down the tree by its nodes' bounds, which the pass made round the un-posed place: in
            // first person that is behind the camera, and the Pip-Boy would not be drawn at all.
            for (RE::NiAVObject* above = node; above; above = above == &tree ? nullptr : above->parent) {
                const Ball grown = Enclosing({ToVec(above->worldBound.center), above->worldBound.fRadius}, {ToVec(child->worldBound.center), child->worldBound.fRadius});
                above->worldBound.center = ToNi(grown.centre);
                above->worldBound.fRadius = grown.radius;
            }
        }
    }
}

void BeforePass(RE::BSFlattenedBoneTree& tree, RE::NiUpdateData&, std::uint32_t)
{
    if (!Find(tree)) return;
    const std::scoped_lock guard(lock);
    if (auto* rider = Find(tree)) Unpose(tree, rider->rig);
}

void AfterPass(RE::BSFlattenedBoneTree& tree, RE::NiUpdateData& pass, std::uint32_t)
{
    if (!Find(tree)) return;
    const std::scoped_lock guard(lock);
    auto* rider = Find(tree);
    if (!rider) return;
    auto& [rig, asked, _] = *rider;
    const bool keeps = rig.kept.size() == static_cast<std::size_t>(tree.boneCount);
    for (std::int32_t index = 0; keeps && index < tree.boneCount; ++index) rig.kept[index].before = tree.bone[index].world;
    Apply(tree, rig, asked);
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
    if (keeps) Carry(tree, rig, pass);
}

}  // namespace

void Install()
{
    // The rider's body first (100); B21_DualWield poses its arms over it (200).
    fusionframework::bonetree::BeforePass(100, &BeforePass);
    fusionframework::bonetree::AfterPass(100, &AfterPass);
}

void Set(RE::Actor& rider, const Pose& pose, std::size_t slot)
{
    if (slot >= kSlots) return;
    auto& [rig, asked, posed] = riders[slot];
    const auto& biped = rider.GetBiped(pose.firstPerson);
    auto* root = biped ? biped->GetRoot() : nullptr;
    const auto* tree = root ? RE::BSUtilities::GetFlattenedBoneTree(root) : nullptr;
    const std::scoped_lock guard(lock);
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
    posed.store(tree, std::memory_order_relaxed);
}

void Clear(std::size_t slot)
{
    if (slot >= kSlots || !riders[slot].posed.exchange(nullptr, std::memory_order_relaxed)) return;
    const std::scoped_lock guard(lock);
    riders[slot].rig.carried.clear();
}

}
