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
    // -1 = missing: the whole turn of someone aiming a two-handed gun is at the waist.
    std::int32_t chest = -1;
    // The right collarbone; -1 = missing: that shoulder is not raised to the stock.
    std::int32_t collar = -1;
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
    built.chest = Find(tree, "Chest");
    built.collar = Find(tree, "RArm_Collarbone");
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

// Turns `root` and the bones under it that are of `part` (a twist bone and what hangs from it, not the posed hand; none =
// all of them) about `pivot`: this frame's worlds only, as Turn.
inline void TurnUnder(RE::BSFlattenedBoneTree& tree, const Rig& r, std::int32_t root, std::optional<Part> part, const Basis& turn, Vec3 pivot)
{
    std::vector<bool> under(static_cast<std::size_t>(tree.boneCount), false);
    for (std::int32_t index = root; index < tree.boneCount; ++index) {
        auto& bone = tree.bone[index];
        if (index != root && (bone.parent < root || !under[bone.parent])) continue;
        under[index] = true;
        if (part && r.part[index] != *part) continue;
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

// The fingers of a hand (`side`) shut on a tube of `radius` along `tube` whose middle under the palm is at `grip`.
inline void CloseFingers(RE::BSFlattenedBoneTree& tree, const Rig& r, std::size_t side, const Grasp& grasp, Vec3 tube, float radius, Vec3 grip)
{
    const auto& arm = r.arms[side];
    const float toPalm = side == 0 ? 1.0F : -1.0F;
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

// The hand's roll about the forearm goes a third onto each twist bone and what hangs from it (ForeArm3 carries the
// Pip-Boy's bone), as the animation spreads it: all of it at the wrist wrung the skin there.
inline void SpreadTwist(RE::BSFlattenedBoneTree& tree, const Rig& r, std::size_t side, const Basis& turned)
{
    const auto& arm = r.arms[side];
    if (arm.twists[0] < 0 || arm.twists[1] < 0) return;
    const Vec3 wrist = At(tree, arm.hand), along = Unit(wrist - At(tree, arm.elbow));
    if (const float roll = TwistAbout(turned, along); std::abs(roll) < kTwistMax) {
        for (const auto twist : arm.twists) TurnUnder(tree, r, twist, Fore(side), AxisRotation(along, roll / 3.0F), wrist);
    }
}

// The knuckles' way and their line, index finger to little finger, as the hand is now.
inline std::pair<Vec3, Vec3> Knuckles(const RE::BSFlattenedBoneTree& tree, const Arm& arm)
{
    const Vec3 forward = Unit(At(tree, arm.fingers[2][0]) - At(tree, arm.hand));
    const Vec3 line = At(tree, arm.fingers[4][0]) - At(tree, arm.fingers[1][0]);
    return {forward, Unit(line - forward * Dot(line, forward))};
}

// A two-handed gun's butt at the right shoulder, its barrel at `target`, both hands on it as `pose.stock` has them.
inline void ShoulderGun(RE::BSFlattenedBoneTree& tree, const Rig& r, const Pose& pose, Vec3 target)
{
    const auto& hold = *pose.stock;
    const auto& moved = pose.handling;
    const Vec3 up = Cross(pose.right, pose.forward);
    const auto pointed = [&](Vec3 from) {
        const Vec3 barrel = Unit(target - from), across = Unit(Cross(barrel, up));
        return Basis{across, barrel, Cross(across, barrel)};
    };
    if (r.collar >= 0) {
        const Vec3 collar = At(tree, r.collar), out = Unit(At(tree, r.arms[1].shoulder) - collar);
        TurnUnder(tree, r, r.collar, std::nullopt, ArcRotation(out, pointed(collar).Apply(longgun::kCollarOnGun)), collar);
    }
    const Vec3 shoulder = At(tree, r.arms[1].shoulder);
    // The barrel lies beside the shoulder, so its line to the target is found from where the last one put it.
    Basis level;
    Vec3 gun = shoulder;
    for (int pass = 0; pass < 3; ++pass) {
        level = pointed(gun);
        gun = shoulder + level.Apply(longgun::kWristFromShoulder - hold.right);
    }
    gun = gun + level.Apply(moved.gun);
    const Basis held = Compose(level, Compose(RotateZ(-moved.yaw), Compose(RotateX(moved.pitch), RotateY(moved.roll))));
    for (std::size_t side = 0; side < 2; ++side) {
        const auto& arm = r.arms[side];
        const Vec3 from = At(tree, arm.shoulder), elbow = At(tree, arm.elbow);
        const float upper = (elbow - from).Length(), lower = (At(tree, arm.hand) - elbow).Length();
        Vec3 wrist = gun + held.Apply(side == 0 ? hold.left + moved.left : hold.right);
        if (side == 0) wrist = longgun::OnForeEnd(from, wrist, held.c1, upper + lower);
        const auto reached = TwoBone(from, wrist, upper, lower, level.Apply(longgun::kElbows[side]));
        Turn(tree, r, ArcRotation(Unit(elbow - from), Unit(reached.elbow - from)), from, Out(Upper(side), side));
        Turn(tree, r, ArcRotation(Unit(At(tree, arm.hand) - reached.elbow), Unit(reached.hand - reached.elbow)), reached.elbow, Out(Fore(side), side));
        const Basis hand = side == 0 ? Compose(held, longgun::kLeftOnGun)
                                     : Compose(held, Transposed(hold.straight ? longgun::kStockInHand : ridegun::kGunInHand));
        const Basis turned = Compose(hand, Transposed(FromNi(tree.bone[arm.hand].world.rotate)));
        Turn(tree, r, turned, reached.hand, Out(Hand(side), side));
        SpreadTwist(tree, r, side, turned);
        if (!arm.closes) continue;
        const auto [forward, across] = Knuckles(tree, arm);
        const Grasp grasp{forward, across, Cross(across, forward) * (side == 0 ? 1.0F : -1.0F)};
        const float radius = side == 0 ? longgun::kForeEndRadius : ridegun::kGunGripRadius;
        const Vec3 grip = reached.hand + forward * ((At(tree, arm.fingers[2][0]) - reached.hand).Length() * kPalmAlong) + grasp.palm * (radius + kPalmFlesh);
        CloseFingers(tree, r, side, grasp, side == 0 ? held.c1 * -1.0F : across, radius, grip);
    }
    if (r.neck >= 0 && r.head >= 0) {
        const Vec3 neck = At(tree, r.neck);
        Turn(tree, r, ArcRotation(Unit(At(tree, r.head) - neck), level.Apply(longgun::kNeckOnGun)), neck, Bit(kHead));
        const Basis faced = Compose(Compose(level, longgun::kHeadOnGun), Transposed(FromNi(tree.bone[r.head].world.rotate)));
        TurnUnder(tree, r, r.head, std::nullopt, faced, At(tree, r.head));
    }
    if (r.weapon >= 0) {
        tree.bone[r.weapon].world.rotate = ToNi(held);
        tree.bone[r.weapon].world.translate = ToNi(gun);
    }
}

// `b` taken `share` of the way from `a`: the place along the line, the turn about its own axis.
inline RE::NiTransform Mixed(const RE::NiTransform& a, const RE::NiTransform& b, float share)
{
    RE::NiTransform out = a;
    out.translate = ToNi(ToVec(a.translate) + (ToVec(b.translate) - ToVec(a.translate)) * share);
    const Basis from = FromNi(a.rotate);
    out.rotate = ToNi(Compose(PartTurn(Compose(FromNi(b.rotate), Transposed(from)), share), from));
    return out;
}

inline void Apply(RE::BSFlattenedBoneTree& tree, const Rig& r, const Pose& pose)
{
    if (r.part.size() != static_cast<std::size_t>(tree.boneCount)) return;
    if (pose.aim && pose.raised < 1 && (pose.stock || pose.rise > 0)) {
        const auto worlds = [&] {
            std::vector<RE::NiTransform> out(static_cast<std::size_t>(tree.boneCount));
            for (std::int32_t index = 0; index < tree.boneCount; ++index) out[index] = tree.bone[index].world;
            return out;
        };
        const auto animated = worlds();
        Pose down = pose, up = pose;
        down.stock.reset();
        down.aim.reset();
        down.leftFree = false;
        // A pillion's hands go back to the driver's waist; a plain seat's keep the sit.
        down.grip = pose.steady;
        up.raised = 1;
        Apply(tree, r, down);
        const auto sat = worlds();
        for (std::int32_t index = 0; index < tree.boneCount; ++index) tree.bone[index].world = animated[index];
        Apply(tree, r, up);
        const float share = pose.raised * pose.raised * (3.0F - 2.0F * pose.raised);
        for (std::int32_t index = 0; index < tree.boneCount; ++index) tree.bone[index].world = Mixed(sat[index], tree.bone[index].world, share);
        return;
    }
    if (pose.aim && !pose.pedal && !pose.steady && r.pedals && (pose.stock || pose.rise > 0)) {
        // The hips turn and rise over feet that stay where the sit has them.
        Pose planted = pose;
        planted.pedal = true;
        for (std::size_t side = 0; side < 2; ++side) planted.feet[side] = At(tree, r.legs[side][2]) - ToVec(tree.world.translate);
        return Apply(tree, r, planted);
    }
    // First-person bone worlds are measured from the player, whatever the tree's own origin (its camera bone
    // reads eye height and nothing else).
    const Vec3 root = ToVec(tree.world.translate);
    const Vec3 origin = pose.firstPerson ? Vec3{} : pose.platformOrigin.value_or(root);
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
            const Vec3 hand = shoulder + toward * ((upper + lower) * ridegun::kAimStretch - pose.shot.back) + up * pose.shot.lift;
            return Hold{TwoBone(shoulder, hand, upper, lower, hint), {}};
        }
        if (!arm.closes || pose.powerBenchHips) return Hold{TwoBone(shoulder, grip, upper, lower, hint), {}};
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
        if (pose.platformOrigin) {
            const Basis facing{pose.right, pose.forward, up};
            Turn(tree, r, Compose(facing, Transposed(FromNi(tree.world.rotate))), root, kEveryPart, origin - root);
        } else {
            Turn(tree, r, pose.tilt, origin, kEveryPart);
        }
        if (pose.powerBenchHips && r.pedals) {
            const Vec3 left = At(tree, r.legs[0][0]), right = At(tree, r.legs[1][0]);
            const Vec3 hips = (left + right) * 0.5F;
            Turn(tree, r, ArcRotation(Unit(right - left), pose.right), hips, kEveryPart, origin + *pose.powerBenchHips - hips);
        }
        if (const float over = pose.waistTop ? Dot(At(tree, r.waist) - origin, up) - *pose.waistTop : 0.0F; over > 0)
            Turn(tree, r, {}, origin, kEveryPart, up * -over);
        if (pose.grip && pose.steady && !pose.stock) {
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
        const bool stock = pose.stock && pose.aim;
        if (pose.aim && pose.rise > 0) Turn(tree, r, {}, origin, kEveryPart, up * pose.rise);
        longgun::BodyTurn body;
        if (stock) {
            body = longgun::TurnFor(*pose.aim, pose.forward, pose.right, pose.pedal && !pose.steady);
            Turn(tree, r, AxisRotation(up, -body.hips), At(tree, r.waist), kEveryPart);
        }
        const float twist = pose.twist + (stock ? -body.back : pose.aim ? ridegun::AimTwist(*pose.aim, pose.forward, pose.right) : 0.0F);
        const float atWaist = stock && r.chest >= 0 ? twist * 0.5F : twist;
        Turn(tree, r, Compose(AxisRotation(pose.forward, pose.leanRoll), Compose(AxisRotation(pose.right, -pose.leanPitch), AxisRotation(up, atWaist))),
            At(tree, r.waist), kAboveWaist);
        if (atWaist != twist) TurnUnder(tree, r, r.chest, std::nullopt, AxisRotation(up, twist - atWaist), At(tree, r.chest));
        if (stock) {
            const Vec3 waist = At(tree, r.waist), over = up * (At(tree, r.arms[1].shoulder) - waist).Length();
            const Vec3 along = Unit(*pose.aim - up * Dot(*pose.aim, up));
            const Vec3 in = along * (longgun::kLeanIn - pose.handling.kick) + Cross(along, up) * longgun::kLeanRight;
            Turn(tree, r, ArcRotation(Unit(over), Unit(over + in)), waist, kAboveWaist);
        } else if (pose.aim && r.neck >= 0) {
            Turn(tree, r, ridegun::HeadLook(*pose.aim, pose.forward, pose.right, up, twist), At(tree, r.neck), Bit(kHead));
        }
        if (pose.bounce != 0) Turn(tree, r, {}, origin, kEveryPart, up * pose.bounce);
        if (pose.headroom && r.neck >= 0 && r.head >= 0) DuckUnderRoof(tree, r, pose, origin);
    }
    if ((pose.pedal || pose.floor) && !pose.firstPerson && r.pedals) {
        const Vec3 groundUp = pose.floor ? up : pose.groundUp;
        // The horse has 44 units between stirrups. The wider Brahmin needs the knees farther out to clear its sides.
        const float kneeOut = pose.straddle ? std::lerp(0.65F, 2.0F, std::clamp(((pose.feet[1] - pose.feet[0]).Length() - 44.0F) / 18.0F, 0.0F, 1.0F)) : 0.15F;
        for (std::size_t side = 0; side < 2; ++side) {
            const auto& leg = r.legs[side];
            const Vec3 hip = At(tree, leg[0]), knee = At(tree, leg[1]), ankle = At(tree, leg[2]);
            const float out = side == 0 ? -1.0F : 1.0F;
            Vec3 hint = pose.forward + up * (pose.straddle ? 0.0F : 0.3F) + pose.right * (kneeOut * out);
            float flat = side == 0 ? pose.footFlat : pose.rightFootFlat;
            const float upper = (knee - hip).Length(), lower = (ankle - knee).Length();
            Vec3 target = pose.pedal ? origin + pose.feet[side] : ankle;
            if (pose.floor) {
                // FlatFoot puts the soles of the male and female Vault 111 boots 6.44 and 6.74 below the ankle.
                constexpr float kBootDepth = 6.75F;
                const float lift = *pose.floor + kBootDepth * tree.bone[leg[2]].world.scale - Dot(target - origin, up);
                flat = pose.pedal ? 1.0F : std::clamp(1.0F + lift * 0.5F, 0.0F, 1.0F);
                if (flat <= 0) continue;
                target = target + up * std::max(0.0F, lift);
                if (!pose.pedal) {
                    // Slide forward as the seat gets lower. Carry the sit's knee bend with the leg so it never
                    // snaps sideways when the boot first touches during a bounce.
                    target = target + pose.forward * std::max(0.0F, lift);
                    hint = ArcRotation(Unit(ankle - hip), Unit(target - hip)).Apply(knee - hip);
                }
            }
            if (flat > 0) target = GroundReach(hip, target, groundUp, (upper + lower) * 0.99F);
            const auto reached = TwoBone(hip, target, upper, lower, hint);
            Turn(tree, r, ArcRotation(Unit(knee - hip), Unit(reached.elbow - hip)), hip, Run(Thigh(side), Foot(side)));
            Turn(tree, r, ArcRotation(Unit(At(tree, leg[2]) - reached.elbow), Unit(reached.hand - reached.elbow)), reached.elbow,
                Run(Calf(side), Foot(side)));
            if (flat > 0) {
                const Basis now = FromNi(tree.bone[leg[2]].world.rotate);
                const float pitch = pose.powerBenchHips ? 40.3F * kDegToRad : kFootPitch;
                const Basis planted = FlatFoot(groundUp, pose.forward, side, pitch);
                Turn(tree, r, PartTurn(Compose(planted, Transposed(now)), flat), At(tree, leg[2]), Bit(Foot(side)));
            }
        }
    }
    if (pose.stock && pose.aim) return ShoulderGun(tree, r, pose, origin + *pose.aim);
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
    if (pose.straddle && !pose.firstPerson && !pose.aim && r.neck >= 0 && r.head >= 0) {
        // Reaching down to the reins pitches the whole spine, including the rider's gaze.
        const Vec3 crown = FromNi(tree.bone[r.head].world.rotate).c0;
        const float down = std::atan2(Dot(crown, pose.forward), Dot(crown, up));
        const float lift = std::clamp(down - 4.0F * kDegToRad, 0.0F, 50.0F * kDegToRad);
        if (lift > 0) Turn(tree, r, AxisRotation(pose.right, lift), At(tree, r.neck), Bit(kHead));
    }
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
        Basis closing;
        if (aimed(side)) {
            // The hand turns so the gun in it (as every pistol clip holds it, RideGunRules.h kGunInHand) points its barrel
            // at the aim, upright in the rider's frame.
            const Vec3 barrel = Unit(origin + *pose.aim - wrist), level = up - barrel * Dot(up, barrel);
            const Vec3 gunUp = Unit(level.Length() > 0.1F ? level : Cross(pose.right, barrel));
            const Basis gun = Compose({Cross(barrel, gunUp), barrel, gunUp}, Compose(RotateX(pose.shot.pitch), RotateY(pose.shot.roll)));
            closing = Compose(Compose(gun, Transposed(ridegun::kGunInHand)), Transposed(FromNi(tree.bone[arm.hand].world.rotate)));
        } else {
            // The hand turns until its knuckles lie across the tube with the palm on it, the fingers close round the
            // tube from the far side and the thumb from the near one.
            const auto [forward, across] = Knuckles(tree, arm);
            const Basis open{forward, across, Cross(forward, across)}, closed{grasp.forward, grasp.across, Cross(grasp.forward, grasp.across)};
            closing = Compose(closed, Transposed(open));
        }
        Turn(tree, r, closing, wrist, Out(Hand(side), side));
        SpreadTwist(tree, r, side, closing);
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
            const auto [forward, across] = Knuckles(tree, arm);
            grasp = {forward, across, Cross(across, forward) * toPalm};
            radius = ridegun::kGunGripRadius;
            tube = across;
            grip = wrist + forward * palmOf(arm) + grasp.palm * (radius + kPalmFlesh);
        }
        CloseFingers(tree, r, side, grasp, tube, radius, grip);
    }
}

// A world in `frame`'s axes, and back. Scale is left out both ways: a bone's is its skeleton's.
inline RE::NiTransform Into(const RE::NiTransform& frame, const RE::NiTransform& world)
{
    const Basis axes = FromNi(frame.rotate);
    RE::NiTransform out = world;
    out.rotate = ToNi(Compose(Transposed(axes), FromNi(world.rotate)));
    out.translate = ToNi(axes.ApplyInverse(ToVec(world.translate) - ToVec(frame.translate)));
    return out;
}
inline RE::NiTransform OutOf(const RE::NiTransform& frame, const RE::NiTransform& local)
{
    const Basis axes = FromNi(frame.rotate);
    RE::NiTransform out = local;
    out.rotate = ToNi(Compose(axes, FromNi(local.rotate)));
    out.translate = ToNi(ToVec(frame.translate) + axes.Apply(ToVec(local.translate)));
    return out;
}

// Getting on or off (Pose::mounting): the clip as the pass left it and the seated pose Apply makes of it, mixed part by
// part. Each bone's turn from its parent is mixed by its part's weight (the body's, a hand's, a seat's), so an arm still
// the clip's rides a body already seated. Then each limb that is taken is reached again from where its shoulder or hip
// went: a hand's palm onto its grip, a foot to the mix of its own ankle, the spot it stood on and its peg, turned as much
// toward its seated turn. One pair of clips fits every two-wheeler this way.
inline void ApplyMount(RE::BSFlattenedBoneTree& tree, const Rig& r, const Pose& pose)
{
    const auto count = static_cast<std::size_t>(tree.boneCount);
    if (r.part.size() != count || !pose.mounting) return;
    const auto& w = *pose.mounting;
    std::vector<RE::NiTransform> clip(count), seated(count);
    for (std::size_t index = 0; index < count; ++index) clip[index] = tree.bone[index].world;
    Apply(tree, r, pose);
    for (std::size_t index = 0; index < count; ++index) seated[index] = tree.bone[index].world;
    const auto share = [&](std::int32_t index) {
        const auto part = r.part[index];
        for (std::size_t side = 0; side < 2; ++side) {
            // The grasp spreads its roll across both forearm twists. Taking them before the hand snaps the wrist.
            const auto& twists = r.arms[side].twists;
            if (part == Hand(side) || index == twists[0] || index == twists[1]) return w.hands[side] * w.body;
            // The left hand braces early. Split the elbow's move between contact and the torso settling.
            if (part == Upper(side) || part == Fore(side)) return w.hands[side] * (1.0F + w.body) * 0.5F;
            if (part >= Finger(side, 0, 0) && part <= Finger(side, 4, 2)) return w.hands[side];
            if (part >= Thigh(side) && part <= Foot(side)) return w.seats[side];
        }
        return w.body;
    };
    for (std::size_t index = 0; index < count; ++index) {
        const auto parent = tree.bone[index].parent;
        const float s = share(static_cast<std::int32_t>(index));
        if (parent < 0) {
            tree.bone[index].world = Mixed(clip[index], seated[index], s);
            continue;
        }
        const auto mixed = Mixed(Into(clip[parent], clip[index]), Into(seated[parent], seated[index]), s);
        tree.bone[index].world = OutOf(tree.bone[parent].world, mixed);
    }
    const Vec3 up = Cross(pose.right, pose.forward), origin = ToVec(tree.world.translate);
    // Two-bone reach of a limb (`joints`: its top, middle and end bone) to `target`, the middle joint bending the way the
    // mix of the clip's and the seated limb's bends (`share`), else `fallback`; then its end turned `turnShare` of the
    // way to `turned`.
    const auto reach = [&](const std::int32_t (&joints)[3], Vec3 target, float share, Vec3 fallback, std::uint64_t upper, std::uint64_t lower,
                           std::uint64_t end, const Basis& turned, float turnShare) {
        const Vec3 a = At(tree, joints[0]), b = At(tree, joints[1]), c = At(tree, joints[2]);
        const auto bendOf = [&](const std::vector<RE::NiTransform>& from) {
            return ToVec(from[joints[1]].translate) - (ToVec(from[joints[0]].translate) + ToVec(from[joints[2]].translate)) * 0.5F;
        };
        const Vec3 bend = b - (a + c) * 0.5F + (bendOf(seated) - (b - (a + c) * 0.5F)) * share;
        const auto to = TwoBone(a, target, (b - a).Length(), (c - b).Length(), bend.Length() > 0.5F ? bend : fallback);
        Turn(tree, r, ArcRotation(Unit(b - a), Unit(to.elbow - a)), a, upper);
        Turn(tree, r, ArcRotation(Unit(At(tree, joints[2]) - to.elbow), Unit(to.hand - to.elbow)), to.elbow, lower);
        // PartTurn takes a half turn whole whatever the share.
        if (turnShare <= 0) return;
        const Basis now = FromNi(tree.bone[joints[2]].world.rotate);
        Turn(tree, r, PartTurn(Compose(turned, Transposed(now)), turnShare), At(tree, joints[2]), end);
    };
    // A grip lower or further than the Motorcycle's is reached by bending from the waist, as Apply leans the seated body to
    // its grips; the body seated is Apply's already.
    for (int pass = 0; pass < kLeanPasses && w.body < 1; ++pass) {
        Vec3 shoulders[2], moves[2];
        for (std::size_t side = 0; side < 2; ++side) {
            const auto& arm = r.arms[side];
            shoulders[side] = At(tree, arm.shoulder);
            if (w.hands[side] <= 0) continue;
            const Vec3 elbow = At(tree, arm.elbow), wrist = At(tree, arm.hand);
            const Vec3 target = wrist + (ToVec(seated[arm.hand].translate) - wrist) * w.hands[side];
            moves[side] = ShortOfReach(shoulders[side], target, (elbow - shoulders[side]).Length() + (wrist - elbow).Length()) * (1.0F - w.body);
        }
        Vec3 move = BothReach(moves[0], moves[1]);
        if (move.Length() < 0.01F) break;
        if (move.Length() > kReachMove) move = Unit(move) * kReachMove;
        const Vec3 waist = At(tree, r.waist), between = (shoulders[0] + shoulders[1]) * 0.5F;
        Turn(tree, r, ArcRotation(Unit(between - waist), Unit(between + move - waist)), waist, kAboveWaist);
    }
    for (std::size_t side = 0; side < 2; ++side) {
        const auto& arm = r.arms[side];
        if (const float s = w.hands[side]; s > 0) {
            const std::int32_t joints[3]{arm.shoulder, arm.elbow, arm.hand};
            const Vec3 wrist = At(tree, arm.hand), held = ToVec(seated[arm.hand].translate), grip = origin + pose.hands[side];
            const Basis grasp = FromNi(seated[arm.hand].rotate);
            // The hand keeps the clip's straight wrist and lays its palm on the grip, the bar crossing it as the forearm
            // comes; it closes as seated only with the body. The seated grasp on a body still standing beside the bike
            // bent the wrist 87-104 degrees. Reached once for the hand's turn, then again for its palm on the grip (the
            // forearm's new way turns the hand: a few passes settle it).
            const Vec3 palm = grasp.ApplyInverse(grip - held);
            // Solve against one interpolated target. Blending toward the bar afresh on every pass snaps the release.
            const Vec3 start = wrist + FromNi(tree.bone[arm.hand].world.rotate).Apply(palm);
            const Vec3 target = start + (grip - start) * s;
            // Follow the blended elbow throughout. Pulling it back to the seated bend each pass fights the clip.
            reach(joints, wrist + (held - wrist) * s, 0.0F, up * -1.0F, Out(Upper(side), side), Out(Fore(side), side), Out(Hand(side), side), grasp,
                s * w.body);
            for (int pass = 0; pass < 3; ++pass) {
                const Vec3 off = target - (At(tree, arm.hand) + FromNi(tree.bone[arm.hand].world.rotate).Apply(palm));
                reach(joints, At(tree, arm.hand) + off, 0.0F, up * -1.0F, Out(Upper(side), side), Out(Fore(side), side), Out(Hand(side), side), grasp,
                    0.0F);
            }
        }
        const auto& leg = r.legs[side];
        const float pin = w.pins[side], seat = w.seats[side];
        if (!r.pedals || pin + seat <= 0) continue;
        const Vec3 ankle = At(tree, leg[2]);
        const Vec3 stood = ToVec(clip[leg[2]].translate) + pose.pinShift;
        const Vec3 target = ankle * (1.0F - pin - seat) + stood * pin + ToVec(seated[leg[2]].translate) * seat;
        reach(leg, target, seat, pose.forward, Run(Thigh(side), Foot(side)), Run(Calf(side), Foot(side)), Bit(Foot(side)), FromNi(seated[leg[2]].rotate), seat);
        // A foot standing on the ground keeps the clip's turn on it.
        if (pin > 0) {
            const Basis now = FromNi(tree.bone[leg[2]].world.rotate);
            Turn(tree, r, PartTurn(Compose(FromNi(clip[leg[2]].rotate), Transposed(now)), pin), At(tree, leg[2]), Bit(Foot(side)));
        }
    }
}

}  // namespace vehicles::pose::solve
