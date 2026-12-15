#pragma once

// The seated rider's skeleton posing: which bone is which part, and Apply, which poses a flattened bone tree's worlds
// for a Pose. Game types come from the plugin's pch, or from preview/rider/RiderShim.h for the host preview
// (preview/rider/RiderPosePreview.cpp, tools/render_rider.py), which runs this same code on FO4's skeleton.

#include "NiBasis.h"
#include "RideGunRules.h"
#include "RiderPose.h"
#include "RiderRules.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <string>
#include <vector>

namespace vehicles::pose::solve {

// The joint a bone hangs under, nearest first: the body, the spine, then for each arm its upper arm, forearm, hand
// and finger joints (thumb to little finger, knuckle first), numbered in that order so a joint and all that hangs
// from it is a run of parts.
using Part = std::uint8_t;
constexpr Part kBody = 0, kSpine = 1, kArmParts = 18, kHead = 2 + 2 * kArmParts;
constexpr Part Upper(std::size_t side) { return static_cast<Part>(2 + side * kArmParts); }
constexpr Part Fore(std::size_t side) { return static_cast<Part>(Upper(side) + 1); }
constexpr Part Hand(std::size_t side) { return static_cast<Part>(Upper(side) + 2); }
constexpr Part Finger(std::size_t side, std::size_t finger, std::size_t joint) { return static_cast<Part>(Upper(side) + 3 + finger * 3 + joint); }
constexpr std::uint64_t Bit(Part part) { return 1ULL << part; }
constexpr std::uint64_t Run(Part first, Part last) { return ((Bit(static_cast<Part>(last - first + 1)) - 1) << first); }
// A joint of an arm and everything out to its fingertips.
constexpr std::uint64_t Out(Part joint, std::size_t side) { return Run(joint, Finger(side, 4, 2)); }
// Each leg's thigh, calf and foot (toes with it), after the head; they hang under the pelvis, not the waist.
constexpr Part Thigh(std::size_t side) { return static_cast<Part>(kHead + 1 + side * 3); }
constexpr Part Calf(std::size_t side) { return static_cast<Part>(Thigh(side) + 1); }
constexpr Part Foot(std::size_t side) { return static_cast<Part>(Thigh(side) + 2); }
constexpr std::uint64_t kLegs = Run(Thigh(0), Foot(1));
constexpr std::uint64_t kEveryPart = ~0ULL, kAboveWaist = ~(Bit(kBody) | kLegs);

struct Arm {
    std::int32_t shoulder = -1, elbow = -1, hand = -1;
    // The forearm's twist bones from the elbow out (ForeArm2, ForeArm3); -1 = missing.
    std::int32_t twists[2]{-1, -1};
    // Thumb to little finger, knuckle first.
    std::int32_t fingers[5][3]{};
    // False = the skeleton lacks a finger bone: the hand keeps its animation, its wrist on the grip.
    bool closes = false;
};

// A bone's world as a pass left it and as this file then posed it.
struct Kept {
    RE::NiTransform before, after;
    bool posed = false;
};

// Something hung on the node of `bone`, moved with the bone: its world before and after, and its bound's centre before.
// `object` is only compared with that node's children, never read through, and must not become an NiPointer: Classic
// Holstered Weapons releases its model once too often when it takes it off, which frees it under any other holder.
struct Carried {
    std::int32_t bone;
    const RE::NiAVObject* object;
    RE::NiTransform before, after;
    RE::NiPoint3 centre;
};

// Indexes into BSFlattenedBoneTree::bone.
struct Rig {
    std::int32_t waist = -1;
    // -1 = missing: the head does not duck under a roof.
    std::int32_t neck = -1, head = -1;
    // The right hand's WEAPON bone, what a held gun hangs from; -1 = missing: an aiming hand turns, but no gun with it.
    std::int32_t weapon = -1;
    Arm arms[2];
    // Hip (thigh), knee (calf) and ankle (foot); `pedals` false = a leg joint is missing and the legs keep their
    // animation (the first-person skeleton has none).
    std::int32_t legs[2][3]{{-1, -1, -1}, {-1, -1, -1}};
    bool pedals = false;
    // Empty = the skeleton lacks a joint and keeps its animation.
    std::vector<Part> part;
    // One per bone; used for the bones that have a node of their own.
    std::vector<Kept> kept;
    std::vector<Carried> carried;
};

inline std::int32_t Find(const RE::BSFlattenedBoneTree& tree, const std::string& name)
{
    const auto found = tree.boneMap.find(RE::BSFixedString(name.c_str()));
    return found == tree.boneMap.end() ? -1 : found->second;
}

inline Rig Build(const RE::BSFlattenedBoneTree& tree)
{
    Rig built;
    built.kept.resize(static_cast<std::size_t>(tree.boneCount));
    built.waist = Find(tree, "SPINE1");
    built.neck = Find(tree, "Neck");
    built.head = Find(tree, "HEAD");
    built.weapon = Find(tree, "WEAPON");
    std::vector<std::pair<std::int32_t, Part>> joints{{built.waist, kSpine}, {built.neck, kHead}};
    bool whole = built.waist >= 0;
    for (std::size_t side = 0; side < 2; ++side) {
        auto& arm = built.arms[side];
        const std::string prefix = side == 0 ? "LArm_" : "RArm_";
        arm.shoulder = Find(tree, prefix + "UpperArm");
        arm.elbow = Find(tree, prefix + "ForeArm1");
        arm.hand = Find(tree, prefix + "Hand");
        arm.twists[0] = Find(tree, prefix + "ForeArm2");
        arm.twists[1] = Find(tree, prefix + "ForeArm3");
        whole &= arm.shoulder >= 0 && arm.elbow >= 0 && arm.hand >= 0;
        joints.insert(joints.end(), {{arm.shoulder, Upper(side)}, {arm.elbow, Fore(side)}, {arm.hand, Hand(side)}});
        arm.closes = true;
        for (std::size_t finger = 0; finger < 5; ++finger) {
            for (std::size_t joint = 0; joint < 3; ++joint) {
                const auto index = Find(tree, prefix + "Finger" + std::to_string(finger + 1) + std::to_string(joint + 1));
                arm.fingers[finger][joint] = index;
                arm.closes &= index >= 0;
                joints.emplace_back(index, Finger(side, finger, joint));
            }
        }
    }
    built.pedals = true;
    for (std::size_t side = 0; side < 2; ++side) {
        const std::string prefix = side == 0 ? "LLeg_" : "RLeg_";
        const char* names[3]{"Thigh", "Calf", "Foot"};
        for (std::size_t joint = 0; joint < 3; ++joint) {
            const auto index = Find(tree, prefix + names[joint]);
            built.legs[side][joint] = index;
            built.pedals &= index >= 0;
            joints.emplace_back(index, static_cast<Part>(Thigh(side) + joint));
        }
    }
    if (!whole) {
        spdlog::warn("vehicles: the rider's skeleton lacks a spine or arm joint; it keeps its animation");
        return built;
    }
    std::vector<Part> part(static_cast<std::size_t>(tree.boneCount), kBody);
    for (std::int32_t index = 0; index < tree.boneCount; ++index) {
        const auto parent = tree.bone[index].parent;
        // Parents come first in the array (a turn is carried down it in one pass); a tree that breaks that is left alone.
        if (parent >= index) return built;
        const auto joint = std::ranges::find(joints, index, &std::pair<std::int32_t, Part>::first);
        if (joint != joints.end()) part[index] = joint->second;
        else if (parent >= 0) part[index] = part[parent];
    }
    built.part = std::move(part);
    return built;
}

inline Vec3 At(const RE::BSFlattenedBoneTree& tree, std::int32_t index) { return ToVec(tree.bone[index].world.translate); }

// Turns the bones of `parts` about `pivot`, then shifts them: this frame's worlds only. The locals stay the
// animation's, so the engine's next pass starts from them again and nothing builds up frame over frame. Only the bone
// array: RiderPose.cpp's AfterPass copies the finished pose to the bones' nodes.
inline void Turn(RE::BSFlattenedBoneTree& tree, const Rig& r, const Basis& turn, Vec3 pivot, std::uint64_t parts, Vec3 shift = {})
{
    for (std::int32_t index = 0; index < tree.boneCount; ++index) {
        if (!(parts & Bit(r.part[index]))) continue;
        auto& bone = tree.bone[index];
        bone.world.translate = ToNi(pivot + shift + turn.Apply(ToVec(bone.world.translate) - pivot));
        bone.world.rotate = ToNi(Compose(turn, FromNi(bone.world.rotate)));
    }
}

// Turns `root` and the bones under it that are of `part` (a twist bone and what hangs from it, not the posed hand) about
// `pivot`: this frame's worlds only, as Turn.
inline void TurnUnder(RE::BSFlattenedBoneTree& tree, const Rig& r, std::int32_t root, Part part, const Basis& turn, Vec3 pivot)
{
    std::vector<bool> under(static_cast<std::size_t>(tree.boneCount), false);
    for (std::int32_t index = root; index < tree.boneCount; ++index) {
        auto& bone = tree.bone[index];
        if (index != root && (bone.parent < root || !under[bone.parent])) continue;
        under[index] = true;
        if (r.part[index] != part) continue;
        bone.world.translate = ToNi(pivot + turn.Apply(ToVec(bone.world.translate) - pivot));
        bone.world.rotate = ToNi(Compose(turn, FromNi(bone.world.rotate)));
    }
}

// Under a roof the top of the head is kept kHeadMargin below it: the rider sinks, slouches and bows (DuckUnder). The
// arms reach the grips afterwards, from where the shoulders went.
inline void DuckUnderRoof(RE::BSFlattenedBoneTree& tree, const Rig& r, const Pose& pose, Vec3 origin)
{
    const Vec3 up = Cross(pose.right, pose.forward);
    const auto& head = tree.bone[r.head].world;
    const Vec3 top = ToVec(head.translate) + FromNi(head.rotate).c0 * kHeadTop;
    const Vec3 waist = At(tree, r.waist), neck = At(tree, r.neck);
    const auto duck = DuckUnder(Dot(top - origin, up) + kHeadMargin - *pose.headroom, Dot(top - waist, pose.forward), Dot(top - waist, up),
        Dot(top - neck, pose.forward), Dot(top - neck, up));
    if (duck.sink > 0) Turn(tree, r, {}, origin, kEveryPart, up * -duck.sink);
    if (duck.slouch > 0) Turn(tree, r, AxisRotation(pose.right, -duck.slouch), At(tree, r.waist), kAboveWaist);
    if (duck.nod > 0) Turn(tree, r, AxisRotation(pose.right, -duck.nod), At(tree, r.neck), Bit(kHead));
}

inline void Apply(RE::BSFlattenedBoneTree& tree, const Rig& r, const Pose& pose)
{
    if (r.part.size() != static_cast<std::size_t>(tree.boneCount)) return;
    // First-person bone worlds are measured from the player, whatever the tree's own origin (its camera bone
    // reads eye height and nothing else).
    const Vec3 origin = pose.firstPerson ? Vec3{} : ToVec(tree.world.translate);
    // From the wrist to where the tube crosses the palm.
    const auto palmOf = [&](const Arm& arm) { return arm.closes ? (At(tree, arm.fingers[2][0]) - At(tree, arm.hand)).Length() * kPalmAlong : 0.0F; };
    const Vec3 up = Cross(pose.right, pose.forward);
    // The forearm line each hand is closed for (third person's steady grips set theirs below).
    Vec3 lines[2]{pose.lines[0], pose.lines[1]};
    // The right hand off its grip, pointing its pistol at `pose.aim`; it pulls no body toward a grip.
    constexpr std::size_t kGunHand = 1;
    const auto aimed = [&](std::size_t side) { return pose.aim && side == kGunHand; };
    const auto unheld = [&](std::size_t side) { return pose.leftFree && side != kGunHand; };
    const auto hold = [&](std::size_t side) {
        const auto& arm = r.arms[side];
        const Vec3 shoulder = At(tree, arm.shoulder), elbow = At(tree, arm.elbow), wrist = At(tree, arm.hand);
        const Vec3 grip = origin + pose.hands[side];
        const float upper = (elbow - shoulder).Length(), lower = (wrist - elbow).Length();
        // Elbows hang down and a little out to their own side (on a steering wheel's rim, HoldRim's).
        const float out = pose.firstPerson ? 0.5F : 1.0F;
        const Vec3 hint = pose.right * (side == 0 ? -out : out) - up;
        if (aimed(side)) {
            const Vec3 toward = Unit(origin + *pose.aim - shoulder);
            return Hold{TwoBone(shoulder, shoulder + toward * ((upper + lower) * ridegun::kAimStretch), upper, lower, hint), {}};
        }
        if (!arm.closes) return Hold{TwoBone(shoulder, grip, upper, lower, hint), {}};
        if (pose.rimHeld[side] >= 0) {
            const RimHand rim{pose.palms[side], lines[side], pose.rimHeld[side]};
            return HoldRim(shoulder, grip, upper, lower, pose.right, up, pose.grips[side], side, palmOf(arm), pose.gripRadius, rim);
        }
        // First person does not sway (StepSway is skipped), so the hand follows its own forearm and the wrist stays flat.
        return HoldGrip(shoulder, grip, upper, lower, hint, pose.grips[side], side, palmOf(arm), pose.gripRadius, pose.palms[side],
            pose.firstPerson ? Vec3{} : lines[side]);
    };
    // Where the wrist goes for the palm to close on the grip.
    const auto wristAt = [&](std::size_t side, const Grasp& grasp) {
        const auto& arm = r.arms[side];
        return origin + pose.hands[side] - (arm.closes ? grasp.forward * palmOf(arm) + grasp.palm * (pose.gripRadius + kPalmFlesh) : Vec3{});
    };
    // No arm is left straight or short of its grip (kReachShare; first person, which does not sway, the catalog's
    // armReach): third person leans the body from the waist toward the grips, first person moves its unseen body. At
    // most kReachMove a step.
    const auto reach = [&]() {
        const float share = pose.firstPerson ? pose.armReach : kReachShare;
        for (int pass = 0; pass < (pose.firstPerson ? kReachPasses : kLeanPasses); ++pass) {
            Vec3 shoulders[2], moves[2];
            for (std::size_t side = 0; side < 2; ++side) {
                const auto& arm = r.arms[side];
                const Vec3 elbow = At(tree, arm.elbow);
                shoulders[side] = At(tree, arm.shoulder);
                if (aimed(side) || unheld(side)) continue;
                const float length = (elbow - shoulders[side]).Length() + (At(tree, arm.hand) - elbow).Length();
                moves[side] = ShortOfReach(shoulders[side], wristAt(side, hold(side).grasp), length, share);
            }
            Vec3 move = BothReach(moves[0], moves[1]);
            if (move.Length() < 0.01F) break;
            if (move.Length() > kReachMove) move = Unit(move) * kReachMove;
            const Vec3 between = (shoulders[0] + shoulders[1]) * 0.5F;
            if (pose.firstPerson) {
                Turn(tree, r, {}, between, kAboveWaist, move);
            } else {
                const Vec3 waist = At(tree, r.waist);
                Turn(tree, r, ArcRotation(Unit(between - waist), Unit(between + move - waist)), waist, kAboveWaist);
            }
        }
    };
    Vec3 chest;
    if (pose.firstPerson) {
        const Vec3 left = At(tree, r.arms[0].shoulder), right = At(tree, r.arms[1].shoulder), elbow = At(tree, r.arms[0].elbow);
        const float arm = (elbow - left).Length() + (At(tree, r.arms[0].hand) - elbow).Length();
        const float gap = ((pose.hands[1] - pose.hands[0]).Length() - (right - left).Length()) * 0.5F;
        chest = origin + FirstPersonChest(pose.chest, up, pose.forward, arm, gap, palmOf(r.arms[0]), pose.armReach);
        // The camera bone hangs under the root, not the waist, so the view stays where it is.
        const Vec3 between = (left + right) * 0.5F;
        Turn(tree, r, pose.tilt, between, kAboveWaist, chest - between);
    } else {
        Turn(tree, r, pose.tilt, origin, kEveryPart);
        if (const float over = pose.waistTop ? Dot(At(tree, r.waist) - origin, up) - *pose.waistTop : 0.0F; over > 0)
            Turn(tree, r, {}, origin, kEveryPart, up * -over);
        if (pose.grip && pose.steady) {
            // The body seated still (no lean, twist or bounce) reaches its grips once, and each hand on a catalog grip is
            // closed for that forearm: the hand stays put on its grip as the body sways and the wrist takes the sway.
            // A line from a fixed shoulder over the seat bends the wrists 30-89 degrees on bars and yokes, against 6-10.
            std::vector<RE::NiTransform> still(static_cast<std::size_t>(tree.boneCount));
            for (std::int32_t index = 0; index < tree.boneCount; ++index) still[index] = tree.bone[index].world;
            for (std::size_t side = 0; side < 2; ++side) {
                if (pose.rimHeld[side] < 0) lines[side] = {};
            }
            if (pose.headroom && r.neck >= 0 && r.head >= 0) DuckUnderRoof(tree, r, pose, origin);
            reach();
            for (std::size_t side = 0; side < 2; ++side) {
                if (pose.rimHeld[side] < 0 && r.arms[side].closes && !aimed(side)) lines[side] = Unit(origin + pose.hands[side] - hold(side).reach.elbow);
            }
            for (std::int32_t index = 0; index < tree.boneCount; ++index) tree.bone[index].world = still[index];
        }
        const float twist = pose.twist + (pose.aim ? ridegun::AimTwist(*pose.aim, pose.forward, pose.right) : 0.0F);
        Turn(tree, r, Compose(AxisRotation(pose.forward, pose.leanRoll), Compose(AxisRotation(pose.right, -pose.leanPitch), AxisRotation(up, twist))),
            At(tree, r.waist), kAboveWaist);
        if (pose.aim && r.neck >= 0) Turn(tree, r, ridegun::HeadLook(*pose.aim, pose.forward, pose.right, up, twist), At(tree, r.neck), Bit(kHead));
        if (pose.bounce != 0) Turn(tree, r, {}, origin, kEveryPart, up * pose.bounce);
        if (pose.headroom && r.neck >= 0 && r.head >= 0) DuckUnderRoof(tree, r, pose, origin);
    }
    if (pose.pedal && !pose.firstPerson && r.pedals) {
        // Each leg reaches its pedal as an arm its grip, the knee bending forward and a little out.
        for (std::size_t side = 0; side < 2; ++side) {
            const auto& leg = r.legs[side];
            const Vec3 hip = At(tree, leg[0]), knee = At(tree, leg[1]), ankle = At(tree, leg[2]);
            const Vec3 hint = pose.forward + up * 0.3F + pose.right * (side == 0 ? -0.15F : 0.15F);
            const auto reached = TwoBone(hip, origin + pose.feet[side], (knee - hip).Length(), (ankle - knee).Length(), hint);
            Turn(tree, r, ArcRotation(Unit(knee - hip), Unit(reached.elbow - hip)), hip, Run(Thigh(side), Foot(side)));
            Turn(tree, r, ArcRotation(Unit(At(tree, leg[2]) - reached.elbow), Unit(reached.hand - reached.elbow)), reached.elbow,
                Run(Calf(side), Foot(side)));
            if (side == 0 && pose.footFlat > 0) {
                const Basis now = FromNi(tree.bone[leg[2]].world.rotate);
                Turn(tree, r, PartTurn(Compose(FlatFoot(pose.groundUp, pose.forward), Transposed(now)), pose.footFlat), At(tree, leg[2]),
                    Bit(Foot(side)));
            }
        }
    }
    if (!pose.grip) return;
    if (pose.firstPerson) {
        // These arms hang down and back, a quarter turn from where they must point, and their meshes end at the
        // shoulder in polygons that such a turn pulls into spikes. The unseen body is pitched until the arms
        // point at their elbows' places, which leaves the shoulders little to do.
        Vec3 hang, aim;
        for (std::size_t side = 0; side < 2; ++side) {
            if (aimed(side)) continue;
            const Vec3 shoulder = At(tree, r.arms[side].shoulder);
            hang = hang + Unit(At(tree, r.arms[side].elbow) - shoulder);
            aim = aim + Unit(hold(side).reach.elbow - shoulder);
        }
        Turn(tree, r, ArcRotation(Unit(hang), Unit(aim)), chest, kAboveWaist);
    }
    reach();
    for (std::size_t side = 0; side < 2; ++side) {
        if (unheld(side)) continue;
        const auto& arm = r.arms[side];
        const Vec3 shoulder = At(tree, arm.shoulder), elbow = At(tree, arm.elbow);
        auto [reached, grasp] = hold(side);
        const Vec3 wanted = wristAt(side, grasp);
        if (const float shy = (wanted - reached.hand).Length(); shy > 3.0F && !aimed(side)) {
            // At most once every ten seconds: hands that cannot reach their grips (by the hips on a motorcycle) leave no
            // other trace.
            static std::atomic<std::int64_t> logged{0};
            const auto now = std::chrono::steady_clock::now().time_since_epoch() / std::chrono::seconds(1);
            if (auto last = logged.load(); now - last >= 10 && logged.compare_exchange_strong(last, now))
                spdlog::info("vehicles: the rider's {} hand is {:.0f} short of its grip ({} person)", side == 0 ? "left" : "right", shy, pose.firstPerson ? "first" : "third");
        }
        Turn(tree, r, ArcRotation(Unit(elbow - shoulder), Unit(reached.elbow - shoulder)), shoulder, Out(Upper(side), side));
        Turn(tree, r, ArcRotation(Unit(At(tree, arm.hand) - reached.elbow), Unit(reached.hand - reached.elbow)), reached.elbow, Out(Fore(side), side));
        if (!aimed(side) && (!arm.closes || grasp.palm.Length() < 0.5F)) continue;

        const Vec3 wrist = At(tree, arm.hand);
        // The knuckles' way and their line, index finger to little finger, as the hand is now.
        const auto knuckled = [&]() {
            const Vec3 forward = Unit(At(tree, arm.fingers[2][0]) - wrist);
            const Vec3 knuckles = At(tree, arm.fingers[4][0]) - At(tree, arm.fingers[1][0]);
            return std::pair{forward, Unit(knuckles - forward * Dot(knuckles, forward))};
        };
        Basis closing;
        if (aimed(side)) {
            // The hand turns so the gun in it (as every pistol clip holds it, RideGunRules.h kGunInHand) points its barrel
            // at the aim, upright in the rider's frame.
            const Vec3 barrel = Unit(origin + *pose.aim - wrist), level = up - barrel * Dot(up, barrel);
            const Vec3 gunUp = Unit(level.Length() > 0.1F ? level : Cross(pose.right, barrel));
            const Basis gun{Cross(barrel, gunUp), barrel, gunUp};
            closing = Compose(Compose(gun, Transposed(ridegun::kGunInHand)), Transposed(FromNi(tree.bone[arm.hand].world.rotate)));
        } else {
            // The hand turns until its knuckles lie across the tube with the palm on it, the fingers close round the
            // tube from the far side and the thumb from the near one.
            const auto [forward, across] = knuckled();
            const Basis open{forward, across, Cross(forward, across)}, closed{grasp.forward, grasp.across, Cross(grasp.forward, grasp.across)};
            closing = Compose(closed, Transposed(open));
        }
        Turn(tree, r, closing, wrist, Out(Hand(side), side));
        // The hand's roll about the forearm goes a third onto each twist bone and what hangs from it (ForeArm3 carries
        // the Pip-Boy's bone), as the animation spreads it: all of it at the wrist wrung the skin there.
        if (arm.twists[0] >= 0 && arm.twists[1] >= 0) {
            const Vec3 along = Unit(wrist - At(tree, arm.elbow));
            if (const float roll = TwistAbout(closing, along); std::abs(roll) < kTwistMax) {
                for (const auto twist : arm.twists) TurnUnder(tree, r, twist, Fore(side), AxisRotation(along, roll / 3.0F), wrist);
            }
        }
        const float toPalm = side == 0 ? 1.0F : -1.0F;
        Vec3 tube = pose.grips[side], grip = origin + pose.hands[side];
        float radius = pose.gripRadius;
        if (aimed(side)) {
            // The sit animation holds the WEAPON bone wherever it likes; the gun goes where the pistol clips put it.
            if (r.weapon >= 0) {
                auto& weapon = tree.bone[r.weapon];
                const auto& hand = tree.bone[arm.hand].world;
                const Basis held = FromNi(hand.rotate);
                weapon.world.rotate = ToNi(Compose(held, ridegun::kGunInHand));
                weapon.world.translate = ToNi(ToVec(hand.translate) + held.Apply(pose.firstPerson ? ridegun::kGunInHandFirst : ridegun::kGunInHandThird) * hand.scale);
            }
            if (!arm.closes) continue;
            // The fingers close round the pistol's grip, which runs down the knuckles' line through the palm.
            const auto [forward, across] = knuckled();
            grasp = {forward, across, Cross(across, forward) * toPalm};
            radius = ridegun::kGunGripRadius;
            tube = across;
            grip = wrist + forward * palmOf(arm) + grasp.palm * (radius + kPalmFlesh);
        }
        // Each finger is laid round the tube where it crosses the finger's own plane (square to the knuckles), whatever
        // curl the animation's hand had (FingerRound); the last bone runs on along its joint's +X, as FO4's bones do.
        for (std::size_t finger = 1; finger < 5; ++finger) {
            const auto& f = arm.fingers[finger];
            const Vec3 knuckle = At(tree, f[0]);
            const float middle = (At(tree, f[2]) - At(tree, f[1])).Length();
            // shortcut: the fingertip past the last joint is taken as 0.85 of the bone before it; measure a hand's tips if they show through.
            auto way = FingerRound(grasp, tube, radius, knuckle - grip, {(At(tree, f[1]) - knuckle).Length(), middle, middle * 0.85F});
            if (finger == 1) for (auto& w : way) w *= kIndexClose;
            for (std::size_t joint = 0; joint < 3; ++joint) {
                const Vec3 at = At(tree, f[joint]);
                const Vec3 now = joint < 2 ? Unit(At(tree, f[joint + 1]) - at) : FromNi(tree.bone[f[joint]].world.rotate).c0;
                const Vec3 to = grasp.forward * std::cos(way[joint]) + grasp.palm * std::sin(way[joint]);
                Turn(tree, r, ArcRotation(now, to), at, Run(Finger(side, finger, joint), Finger(side, finger, 2)));
            }
        }
        const Vec3 base = At(tree, arm.fingers[0][0]);
        const Vec3 under = grip + ThumbAt(grasp, tube, radius);
        Turn(tree, r, ArcRotation(Unit(At(tree, arm.fingers[0][2]) - base), Unit(under - base)), base, Run(Finger(side, 0, 0), Finger(side, 0, 2)));
        Turn(tree, r, AxisRotation(grasp.across, -toPalm * kThumbTip), At(tree, arm.fingers[0][2]), Bit(Finger(side, 0, 2)));
    }
}

}  // namespace vehicles::pose::solve
