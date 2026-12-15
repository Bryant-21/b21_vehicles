#pragma once

#include <cstring>
#include <span>

#include "RiderRules.h"

// A mech (catalog `mech`): a walker posed bone by bone from vanilla's own clips, which tools/make_mech.py samples into a
// file beside the catalog. A clip's own steps carry it, so a planted foot stays planted. Model space is the NIF root's:
// +Y ahead, +Z up, game units; headings and turns are clockwise seen from above, as the game's.
namespace vehicles::mech {

using Quat = std::array<float, 4>;  // x, y, z, w

struct BonePose {
    Quat turn{0, 0, 0, 1};
    Vec3 at;
};

struct RootPose {
    float x = 0, y = 0, heading = 0;
};

struct Clip {
    std::string name;
    float fps = 30.0F;
    std::vector<std::pair<float, std::string>> events;
    std::vector<RootPose> root;
    // frames x bones, each in its parent's frame.
    std::vector<BonePose> poses;

    float Seconds() const { return static_cast<float>(root.size() - 1) / fps; }
};

struct Bone {
    std::string name;
    int parent = -1;  // -1: the root; else an earlier bone
};

struct Leg {
    int thigh = -1, knee = -1, ankle = -1;
};

struct Rig {
    std::vector<Bone> bones;
    std::vector<Clip> clips;
    // By name from the catalog (Bind).
    int spine = -1, neck = -1, head = -1;
    std::vector<Leg> legs;

    int Find(std::string_view name) const
    {
        const auto at = std::ranges::find(bones, name, &Bone::name);
        return at == bones.end() ? -1 : static_cast<int>(at - bones.begin());
    }
    const Clip* Named(std::string_view name) const
    {
        const auto at = std::ranges::find(clips, name, &Clip::name);
        return at == clips.end() ? nullptr : &*at;
    }
};

// The gaits', by Gait, then the throw, which the body above the waist plays over any of them, and the fall (Fall).
inline constexpr std::array<const char*, 9> kClips{"idle", "start", "walk", "back", "left", "right", "stomp", "throw", "death"};

inline Quat Unit(Quat q)
{
    const float length = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    if (!(length > 1e-6F)) return {0, 0, 0, 1};
    for (auto& v : q) v /= length;
    return q;
}

// The short way round, straight: clip frames and blended poses lie close together.
inline Quat Lerp(Quat a, const Quat& b, float t)
{
    const float side = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3] < 0 ? -1.0F : 1.0F;
    for (std::size_t i = 0; i < 4; ++i) a[i] = a[i] * (1.0F - t) + b[i] * side * t;
    return Unit(a);
}

inline BonePose Lerp(const BonePose& a, const BonePose& b, float t) { return {Lerp(a.turn, b.turn, t), a.at * (1.0F - t) + b.at * t}; }

inline Basis BasisOf(const Quat& q)
{
    const auto [x, y, z, w] = q;
    return {{1 - 2 * (y * y + z * z), 2 * (x * y + z * w), 2 * (x * z - y * w)}, {2 * (x * y - z * w), 1 - 2 * (x * x + z * z), 2 * (y * z + x * w)},
        {2 * (x * z + y * w), 2 * (y * z - x * w), 1 - 2 * (x * x + y * y)}};
}

// The clip file; nothing for one that is cut short, has a bad bone order or lacks a clip of kClips.
inline std::optional<Rig> ParseRig(std::string_view bytes)
{
    constexpr std::uint32_t kMostBones = 1024, kMostClips = 64, kMostFrames = 100000, kMostEvents = 1024;
    std::size_t at = 0;
    bool good = true;
    const auto take = [&]<typename T>(T& into) {
        if (!good || bytes.size() - at < sizeof(T)) return void(good = false);
        std::memcpy(&into, bytes.data() + at, sizeof(T));
        at += sizeof(T);
    };
    const auto text = [&] {
        std::uint8_t length = 0;
        take(length);
        if (!good || bytes.size() - at < length) {
            good = false;
            return std::string();
        }
        at += length;
        return std::string(bytes.substr(at - length, length));
    };
    if (!bytes.starts_with("B21M")) return std::nullopt;
    at = 4;
    std::uint32_t version = 0, bones = 0, clips = 0;
    take(version);
    take(bones);
    if (!good || version != 1 || bones == 0 || bones > kMostBones) return std::nullopt;
    Rig rig;
    for (std::uint32_t i = 0; i < bones; ++i) {
        std::int16_t parent = -1;
        auto name = text();
        take(parent);
        if (!good || parent < -1 || parent >= static_cast<int>(i)) return std::nullopt;
        rig.bones.push_back({std::move(name), parent});
    }
    take(clips);
    if (!good || clips > kMostClips) return std::nullopt;
    for (std::uint32_t i = 0; i < clips; ++i) {
        Clip clip;
        std::uint32_t frames = 0, events = 0;
        clip.name = text();
        take(clip.fps);
        take(frames);
        take(events);
        if (!good || !(clip.fps > 0.1F && clip.fps < 1000.0F) || frames < 2 || frames > kMostFrames || events > kMostEvents) return std::nullopt;
        for (std::uint32_t e = 0; e < events; ++e) {
            float when = 0;
            take(when);
            clip.events.emplace_back(when, text());
        }
        constexpr std::size_t kBoneBytes = 4 * sizeof(std::int16_t) + 3 * sizeof(float), kRootBytes = 3 * sizeof(float);
        if (!good || bytes.size() - at < frames * (kRootBytes + kBoneBytes * bones)) return std::nullopt;
        clip.root.resize(frames);
        for (auto& pose : clip.root) {
            take(pose.x);
            take(pose.y);
            take(pose.heading);
        }
        clip.poses.resize(std::size_t{frames} * bones);
        for (auto& pose : clip.poses) {
            std::array<std::int16_t, 4> q{};
            take(q);
            take(pose.at.x);
            take(pose.at.y);
            take(pose.at.z);
            pose.turn = Unit({float(q[0]), float(q[1]), float(q[2]), float(q[3])});
        }
        rig.clips.push_back(std::move(clip));
    }
    if (!good || at != bytes.size() || !std::ranges::all_of(kClips, [&](const char* name) { return rig.Named(name) != nullptr; })) return std::nullopt;
    return rig;
}

// The catalog's bones in the rig; false if one is missing or a leg's are not one under the other.
inline bool Bind(Rig& rig, const Mech& m)
{
    rig.spine = rig.Find(m.spine), rig.neck = rig.Find(m.neck), rig.head = rig.Find(m.head);
    const auto under = [&](int bone, int above) {
        for (; bone >= 0; bone = rig.bones[static_cast<std::size_t>(bone)].parent)
            if (bone == above) return true;
        return false;
    };
    rig.legs.clear();
    for (const auto& names : m.legs) {
        const Leg leg{rig.Find(names[0]), rig.Find(names[1]), rig.Find(names[2])};
        if (leg.thigh < 0 || leg.knee < 0 || leg.ankle < 0 || leg.knee == leg.thigh || leg.ankle == leg.knee || !under(leg.knee, leg.thigh) || !under(leg.ankle, leg.knee)) return false;
        rig.legs.push_back(leg);
    }
    return rig.spine >= 0 && rig.neck >= 0 && rig.head >= 0 && under(rig.head, rig.neck) && under(rig.neck, rig.spine) && rig.legs.size() == 2;
}

struct Wish {
    float ahead = 0;  // 1 ahead, -1 back
    float turn = 0;   // 1 right
    bool run = false;
    bool stomp = false, hurl = false;  // begin one
};

enum class Gait : std::uint8_t { kIdle, kStart, kWalk, kBack, kLeft, kRight, kStomp };

// What a step moved it by, in its own axes as the step began, and the clip's events it passed.
struct Motion {
    Vec3 move;
    float turn = 0;
    std::vector<std::string_view> events;
};

inline constexpr float kBlendSeconds = 0.5F;
// How much of a full turning speed the legs turn at while it walks.
inline constexpr float kWalkTurnSeconds = 0.6F;

struct Walker {
    Gait gait = Gait::kIdle;
    float at = 0;         // seconds into the gait's clip
    float blended = 1.0F; // how far in from `from`, 0..1
    std::vector<BonePose> from, shown;
    // Units a second in its own axes, and radians a second: what it did as the gait changed, and does now.
    Vec3 fromSpeed, speed;
    float fromTurn = 0, turning = 0;
    float walkTurn = 0;  // radians a second, on top of the clip's own
    float torso = 0;     // the torso's turn against the legs, radians
    std::optional<float> hurl;  // seconds into the throw
    std::array<float, 2> lift{};
};

inline const Clip& ClipOf(const Rig& rig, Gait gait) { return *rig.Named(kClips[std::to_underlying(gait)]); }

inline float Smooth(float t) { return t * t * (3.0F - 2.0F * t); }

inline RootPose RootAt(const Clip& clip, float seconds)
{
    const float frame = std::clamp(seconds * clip.fps, 0.0F, static_cast<float>(clip.root.size() - 1));
    const auto i = std::min(static_cast<std::size_t>(frame), clip.root.size() - 2);
    const float t = frame - static_cast<float>(i);
    const auto &a = clip.root[i], &b = clip.root[i + 1];
    return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.heading + (b.heading - a.heading) * t};
}

inline void PoseAt(const Clip& clip, float seconds, std::vector<BonePose>& into)
{
    const auto bones = clip.poses.size() / clip.root.size();
    const float frame = std::clamp(seconds * clip.fps, 0.0F, static_cast<float>(clip.root.size() - 1));
    const auto i = std::min(static_cast<std::size_t>(frame), clip.root.size() - 2);
    const float t = frame - static_cast<float>(i);
    into.resize(bones);
    for (std::size_t b = 0; b < bones; ++b) into[b] = Lerp(clip.poses[i * bones + b], clip.poses[(i + 1) * bones + b], t);
}

// From `a` to `b` in `a`'s own axes.
inline Motion Between(const RootPose& a, const RootPose& b)
{
    Motion m;
    m.move = RotateZ(-a.heading).ApplyInverse({b.x - a.x, b.y - a.y, 0});
    m.turn = b.heading - a.heading;
    return m;
}

inline constexpr float kHurlIn = 0.3F, kHurlOut = 0.5F;

// How far the throw has the arms, `at` seconds into its `length`.
inline float HurlShare(float at, float length) { return Smooth(std::clamp(std::min(at / kHurlIn, (length - at) / kHurlOut), 0.0F, 1.0F)); }

// He stomps or throws, one at a time, and stands still for a stomp until it is done.
inline bool Busy(const Walker& w) { return w.gait == Gait::kStomp || w.hurl; }

inline Gait GaitFor(Gait now, const Wish& wish, bool hurling)
{
    if (now == Gait::kStomp || (wish.stomp && !hurling)) return Gait::kStomp;
    if (wish.ahead > 0) return now == Gait::kWalk || now == Gait::kStart ? now : Gait::kStart;
    if (wish.ahead < 0) return Gait::kBack;
    return wish.turn < 0 ? Gait::kLeft : wish.turn > 0 ? Gait::kRight : Gait::kIdle;
}

// One frame of the legs: the gait the keys ask for, blended in over the pose as it stands, so keys pressed in any order
// and at any time leave no jump. `m.run` quickens the walk; walking, it turns at `m.turnRate`.
inline Motion Step(Walker& w, const Rig& rig, const Mech& m, const Wish& wish, float delta)
{
    if (w.shown.size() != rig.bones.size()) {
        w = Walker{.torso = w.torso};
        PoseAt(ClipOf(rig, Gait::kIdle), 0.0F, w.shown);
    }
    if (!(delta > 0)) return {};
    const auto change = [&](Gait gait) {
        w.from = w.shown;
        w.fromSpeed = w.speed;
        w.fromTurn = w.turning;
        w.gait = gait;
        w.at = 0;
        w.blended = 0;
    };
    if (const auto gait = GaitFor(w.gait, wish, w.hurl.has_value()); gait != w.gait) change(gait);

    if (wish.hurl && !Busy(w)) w.hurl = 0.0F;

    const bool turns = w.gait == Gait::kLeft || w.gait == Gait::kRight;
    const float rate = turns ? std::clamp(std::abs(wish.turn), 0.2F, 1.0F) : w.gait != Gait::kIdle && w.gait != Gait::kStomp && wish.run ? m.run : 1.0F;
    Motion clip;
    for (float left = delta * rate; left > 0;) {
        const auto& playing = ClipOf(rig, w.gait);
        const float step = std::min(left, playing.Seconds() - w.at);
        const auto part = Between(RootAt(playing, w.at), RootAt(playing, w.at + step));
        clip.move = clip.move + RotateZ(-clip.turn).Apply(part.move);
        clip.turn += part.turn;
        for (const auto& [when, name] : playing.events)
            if (when >= w.at && when < w.at + step) clip.events.push_back(name);
        w.at += step;
        left -= step;
        // The walk's first steps end as the walk begins, and every other clip as it begins itself.
        if (w.at >= playing.Seconds() - 1e-5F) {
            w.at = 0;
            if (w.gait == Gait::kStart) w.gait = Gait::kWalk;
            if (w.gait == Gait::kStomp) {
                PoseAt(playing, playing.Seconds(), w.shown);
                change(Gait::kIdle);
            }
        }
    }
    w.blended = std::min(1.0F, w.blended + delta / kBlendSeconds);
    const float share = Smooth(w.blended);

    const float asked = wish.ahead != 0 && w.gait != Gait::kStomp ? wish.turn * m.turnRate : 0.0F;
    w.walkTurn += std::clamp(asked - w.walkTurn, -m.turnRate * delta / kWalkTurnSeconds, m.turnRate * delta / kWalkTurnSeconds);
    w.speed = w.fromSpeed * (1.0F - share) + clip.move * (share / delta);
    w.turning = w.fromTurn * (1.0F - share) + clip.turn * share / delta;

    PoseAt(ClipOf(rig, w.gait), w.at, w.shown);
    if (share < 1.0F)
        for (std::size_t i = 0; i < w.shown.size(); ++i) w.shown[i] = Lerp(w.from[i], w.shown[i], share);
    if (w.hurl) {
        const auto& hurl = *rig.Named("throw");
        const float from = *w.hurl, to = from + delta;
        for (const auto& [when, name] : hurl.events)
            if (when >= from && when < to) clip.events.push_back(name);
        std::vector<BonePose> arms;
        PoseAt(hurl, to, arms);
        const float weight = HurlShare(to, hurl.Seconds());
        std::vector<bool> above(rig.bones.size());
        for (std::size_t i = 0; i < above.size(); ++i) {
            const int parent = rig.bones[i].parent;
            above[i] = static_cast<int>(i) == rig.spine || (parent >= 0 && above[static_cast<std::size_t>(parent)]);
            if (above[i]) w.shown[i] = Lerp(w.shown[i], arms[i], weight);
        }
        w.hurl = to < hurl.Seconds() ? std::optional(to) : std::nullopt;
    }
    return {w.speed * delta, (w.turning + w.walkTurn) * delta, std::move(clip.events)};
}

// Wrecked, he goes down from however he stood: the death clip blended in over `w.shown`, the torso coming round and the feet
// off their ground, `at` seconds in. It ends as the wreck's own model lies (make_mech.py), so nothing need hold it there.
struct Fall {
    float at = 0;
    Walker stood;
};

// When the clip's knees and fists hit the ground.
inline constexpr float kFallLands = 1.72F;

// One frame of it into `w`; how far down he is, 0..1.
inline float Step(Fall& fall, Walker& w, const Rig& rig, float delta)
{
    constexpr float kIn = 0.4F;
    const auto& clip = *rig.Named("death");
    fall.at = std::min(fall.at + delta, clip.Seconds());
    const float share = Smooth(std::min(1.0F, fall.at / kIn));
    PoseAt(clip, fall.at, w.shown);
    if (fall.stood.shown.size() == w.shown.size() && share < 1.0F)
        for (std::size_t i = 0; i < w.shown.size(); ++i) w.shown[i] = Lerp(fall.stood.shown[i], w.shown[i], share);
    const float down = Smooth(std::min(1.0F, fall.at / kFallLands));
    w.torso = fall.stood.torso * (1.0F - down);
    for (std::size_t i = 0; i < w.lift.size(); ++i) w.lift[i] = fall.stood.lift[i] * (1.0F - share);
    return down;
}

// The torso's turn against the legs that faces it the view's way (both headings).
inline float TorsoFor(float view, float legs) { return std::remainder(view - legs, 2.0F * std::numbers::pi_v<float>); }

// The torso's turn toward `wanted` (both against the legs, any number of times round) the short way, at most `rate`.
inline float TurnTorso(float torso, float wanted, float rate, float delta)
{
    constexpr float kEase = 4.0F;
    const float off = std::remainder(wanted - torso, 2.0F * std::numbers::pi_v<float>);
    const float step = off * (1.0F - std::exp(-kEase * delta));
    return std::remainder(torso + std::clamp(step, -rate * delta, rate * delta), 2.0F * std::numbers::pi_v<float>);
}

struct ModelPose {
    Basis turn;
    Vec3 at;
};

// The head's own turn past the torso's, at most.
inline constexpr float kHeadYaw = 0.9F, kHeadPitch = 0.5F;

// A leg's foot raised (or let down) by `lift`, its knee bent the way it bends, the foot as level as it was.
inline void LiftFoot(const Rig& rig, const Leg& leg, float lift, std::vector<ModelPose>& pose)
{
    const auto of = [&](int bone) -> ModelPose& { return pose[static_cast<std::size_t>(bone)]; };
    const Vec3 hip = of(leg.thigh).at, knee = of(leg.knee).at, ankle = of(leg.ankle).at;
    const float upper = (knee - hip).Length(), lower = (ankle - knee).Length();
    if (upper < 1.0F || lower < 1.0F) return;
    const Vec3 to = ankle + kUp * lift - hip;
    // A leg already straight stays as long as it is.
    const float reach = std::min(to.Length(), std::max((upper + lower) * 0.995F, (ankle - hip).Length()));
    const float distance = std::max(reach, std::abs(upper - lower) + 1.0F);
    const Vec3 along = vehicles::Unit(to);
    const Vec3 rest = vehicles::Unit(ankle - hip), bend = knee - hip - rest * Dot(knee - hip, rest);
    // The knee goes ahead, whatever the clip: it stands him with his knees locked a little behind, and a lift would fold them back.
    constexpr float kKneeAhead = 20.0F;
    const Vec3 hint{bend.x, std::max(0.0F, bend.y) + kKneeAhead, bend.z};
    const float foot = (upper * upper - lower * lower + distance * distance) / (2.0F * distance);
    const Vec3 newKnee = hip + along * foot + vehicles::Unit(hint - along * Dot(hint, along)) * std::sqrt(std::max(0.0F, upper * upper - foot * foot));
    const Vec3 newAnkle = hip + along * distance;
    const Basis thighTurn = ArcRotation(vehicles::Unit(knee - hip), vehicles::Unit(newKnee - hip)), shinTurn = ArcRotation(vehicles::Unit(ankle - knee), vehicles::Unit(newAnkle - newKnee));
    enum Part : std::uint8_t { kNone, kThigh, kShin, kFoot };
    std::vector<Part> part(rig.bones.size(), kNone);
    for (std::size_t i = 0; i < rig.bones.size(); ++i) {
        const int parent = rig.bones[i].parent, bone = static_cast<int>(i);
        part[i] = bone == leg.thigh ? kThigh : bone == leg.knee ? kShin : bone == leg.ankle ? kFoot : parent >= 0 ? part[static_cast<std::size_t>(parent)] : kNone;
        auto& p = pose[i];
        if (part[i] == kThigh) p = {Compose(thighTurn, p.turn), hip + thighTurn.Apply(p.at - hip)};
        else if (part[i] == kShin) p = {Compose(shinTurn, p.turn), newKnee + shinTurn.Apply(p.at - knee)};
        else if (part[i] == kFoot) p.at = p.at + newAnkle - ankle;
    }
}

// Every bone in the model's space: the clips' pose, the torso turned about the waist, the head `yaw` further and
// `pitch` (down is positive) with the look, and the feet lifted to the ground under them (Walker::lift).
inline std::vector<ModelPose> PoseOf(const Walker& w, const Rig& rig, float yaw, float pitch)
{
    std::vector<ModelPose> pose(rig.bones.size());
    for (std::size_t i = 0; i < pose.size(); ++i) {
        const auto& local = w.shown[i];
        const int parent = rig.bones[i].parent, bone = static_cast<int>(i);
        const ModelPose above = parent >= 0 ? pose[static_cast<std::size_t>(parent)] : ModelPose{};
        pose[i] = {Compose(above.turn, BasisOf(local.turn)), above.at + above.turn.Apply(local.at)};
        if (bone == rig.spine) pose[i].turn = Compose(RotateZ(-w.torso), pose[i].turn);
        if (bone == rig.neck) {
            const Vec3 side = RotateZ(-w.torso).c0;
            const Basis nod = AxisRotation(side, -std::clamp(pitch, -kHeadPitch, kHeadPitch));
            pose[i].turn = Compose(RotateZ(-std::clamp(yaw, -kHeadYaw, kHeadYaw)), Compose(nod, pose[i].turn));
        }
    }
    for (std::size_t i = 0; i < rig.legs.size(); ++i) LiftFoot(rig, rig.legs[i], w.lift[i], pose);
    return pose;
}

// --- Weapons ---------------------------------------------------------------------------------------------

// A thrown bomb's velocity from `from` to come down on `to` under `gravity` (game units a second squared, positive).
inline Vec3 HurlVelocity(Vec3 from, Vec3 to, float gravity)
{
    constexpr float kPace = 2500.0F, kShortest = 0.8F, kLongest = 4.0F;
    const Vec3 way = to - from;
    const float seconds = std::clamp(way.Length() / kPace, kShortest, kLongest);
    return way * (1.0F / seconds) + kUp * (gravity * seconds * 0.5F);
}

// `target` no nearer to `origin` than `nearest` across the ground, along `ahead` (level) when it is straight under him.
inline Vec3 KeepOff(Vec3 target, Vec3 origin, Vec3 ahead, float nearest)
{
    const Vec3 off{target.x - origin.x, target.y - origin.y, 0};
    const float away = off.Length();
    if (away >= nearest) return target;
    const Vec3 to = origin + (away > 1.0F ? off * (1.0F / away) : ahead) * nearest;
    return {to.x, to.y, target.z};
}

// How far from `from` along `way` (unit) the far side of the box `lo`..`hi` is, 0 when the line misses it: a shot starts past it.
inline float PastBox(Vec3 from, Vec3 way, Vec3 lo, Vec3 hi)
{
    float in = 0, out = std::numeric_limits<float>::max();
    for (const auto axis : {&Vec3::x, &Vec3::y, &Vec3::z}) {
        if (std::abs(way.*axis) < 1e-6F) {
            if (from.*axis < lo.*axis || from.*axis > hi.*axis) return 0;
            continue;
        }
        const float a = (lo.*axis - from.*axis) / (way.*axis), b = (hi.*axis - from.*axis) / (way.*axis);
        in = std::max(in, std::min(a, b));
        out = std::min(out, std::max(a, b));
    }
    return in < out ? out : 0;
}

// How much of the stomp's damage reaches `distance` off: all of it under the foot, half at the edge, none past it.
inline float StompShare(float distance, float radius) { return distance < radius ? 1.0F - 0.5F * distance / radius : 0.0F; }

// The next of `count` voice lines for the random `roll`: never the one just said.
inline std::size_t NextLine(std::size_t roll, std::optional<std::size_t> last, std::size_t count)
{
    if (!last || count < 2) return count ? roll % count : 0;
    const std::size_t pick = roll % (count - 1);
    return pick + (pick >= *last ? 1 : 0);
}

// --- Ground -----------------------------------------------------------------------------------------------

// What it climbs and goes down over its reach (Ahead), game units: 45 degrees, steeper than all but one way in two hundred over the
// Commonwealth's land (its height map, sampled over 200 units), and as high a rock or wall as it steps over or onto.
inline constexpr float kStepUp = 200.0F, kDrop = 300.0F;
// Ground is looked for from this far over the ground it is on: past the highest rise a foot may be at, and under what it fits under.
inline constexpr float kLookFrom = 400.0F;
// Beside a ferry, what is ahead is looked for from over its own head: from under its hull, in deep water, the bed there would be ground.
inline constexpr float kLookOverHull = 900.0F;

// What stops it.
enum class Stop : std::uint8_t { kNone, kEdge, kNoGround, kRise, kDrop, kWall, kWater };
inline constexpr std::array<const char*, 7> kStops{"nothing", "the edge of the world", "no ground ahead", "too steep or high", "a drop", "a wall", "deep water"};

// Whether it may go `way` (1 ahead, -1 back), from what lies within `reach` of it at either foot. The ground there is held against the
// ground under that side of it, not against its origin: that is at the lower foot, behind and under it on a climb. All in its own
// axes, from its origin: `ground(x, y, from)`, the first height there down from `from`, and `blocked(from, to)`, whether something solid is on that line.
template <class Ground, class Blocked>
Stop Ahead(float reach, float way, Ground&& ground, Blocked&& blocked)
{
    constexpr float kApart = 90.0F, kRoom = 60.0F;
    for (const float side : {-kApart, kApart}) {
        const float here = ground(side, 0.0F, kLookFrom).value_or(0.0F);
        const auto over = ground(side, way * reach, here + kLookFrom);
        if (!over) return Stop::kNoGround;
        const float rise = *over - here;
        if (rise > kStepUp) return Stop::kRise;
        if (rise < -kDrop) return Stop::kDrop;
        // The lines climb with the ground, so a hillside is not met and a building's face is; they do not go down with it, or the
        // edge it steps off would be a wall.
        const float climb = std::max(0.0F, rise) * (reach + kRoom) / reach;
        for (const float height : {kStepUp, 500.0F, 800.0F})
            if (blocked(Vec3{side, 0, here + height}, Vec3{side, way * (reach + kRoom), here + height + climb})) return Stop::kWall;
    }
    return Stop::kNone;
}

// Where its feet stand, from the ground found under each and under it (`here`), over its origin; one over a hole or a roof has none
// and follows the other. The origin goes to the lower of them, down faster than up, as a leg can bend but not stretch (no faster than
// kSinkSpeed, so a ledge is a step down and not a jolt), and each foot is lifted the rest as fast as a run up the steepest hill asks, so it
// neither sinks in nor hangs while the origin comes after.
inline constexpr float kRiseRate = 8.0F, kSinkRate = 25.0F, kSinkSpeed = 900.0F, kLiftSpeed = 1500.0F, kMostLift = 320.0F;

inline float StandOn(Walker& w, std::array<std::optional<float>, 2> ground, float here, float delta)
{
    for (auto& g : ground)
        if (g && std::abs(*g - here) > kDrop) g.reset();
    const float lowest = ground[0] && ground[1] ? std::min(*ground[0], *ground[1]) : ground[0].value_or(ground[1].value_or(here));
    const float rise = std::max(lowest * (1.0F - std::exp(-(lowest > 0 ? kRiseRate : kSinkRate) * delta)), -kSinkSpeed * delta);
    for (std::size_t i = 0; i < 2; ++i) {
        // The foot is where it was as the origin moves under it.
        const float now = w.lift[i] - rise, wanted = ground[i].value_or(lowest) - rise;
        w.lift[i] = std::clamp(now + std::clamp(wanted - now, -kLiftSpeed * delta, kLiftSpeed * delta), -kMostLift, kMostLift);
    }
    return rise;
}

}
