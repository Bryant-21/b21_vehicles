#pragma once

#include <cstring>
#include <random>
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
    // By name from the catalog (Bind); `neck2` a second head's (-1 none), which looks as the first does.
    int spine = -1, neck = -1, head = -1, neck2 = -1;
    // A creature's (Mech::Creature): the rider's bone, and each hand's.
    int saddle = -1;
    std::array<int, 2> hands{-1, -1};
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

// The gaits', by Gait. Every rig has kNeeded: the first seven, the throw, which the body above the waist plays over any gait, and
// the fall (Fall).
inline constexpr std::array<const char*, 20> kClips{"idle", "start", "walk", "back", "left", "right", "stomp", "trot", "canter", "run", "buck", "stomp2", "halt", "rear", "hop", "jump", "fall", "land", "land_run", "swim"};
inline constexpr std::array<const char*, 9> kNeeded{"idle", "start", "walk", "back", "left", "right", "stomp", "throw", "death"};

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

// The clip file; nothing for one that is cut short, has a bad bone order or lacks a clip of kNeeded.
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
    if (!good || at != bytes.size() || !std::ranges::all_of(kNeeded, [&](const char* name) { return rig.Named(name) != nullptr; })) return std::nullopt;
    return rig;
}

// The catalog's bones in the rig; false if one is missing or a leg's are not one under the other.
inline bool Bind(Rig& rig, const Mech& m)
{
    rig.spine = rig.Find(m.spine), rig.neck = rig.Find(m.neck), rig.head = rig.Find(m.head);
    rig.neck2 = m.neck2.empty() ? -1 : rig.Find(m.neck2);
    const auto under = [&](int bone, int above) {
        for (; bone >= 0; bone = rig.bones[static_cast<std::size_t>(bone)].parent)
            if (bone == above) return true;
        return false;
    };
    if (!m.neck2.empty() && (rig.neck2 < 0 || !under(rig.neck2, rig.spine))) return false;
    if (const auto& c = m.creature) {
        rig.saddle = rig.Find(c->saddle), rig.hands = {rig.Find(c->hands[0]), rig.Find(c->hands[1])};
        if (rig.saddle < 0 || rig.hands[0] < 0 || rig.hands[1] < 0) return false;
        for (const auto* sequences : {&c->idles, &c->spooks})
            for (const auto& clips : *sequences)
                if (!std::ranges::all_of(clips, [&](const std::string& clip) { return rig.Named(clip) != nullptr; })) return false;
    }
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
    bool lower = false;                // put back the bomb it has in hand
    bool jump = false, rear = false;   // begin one, on a rig with the clip
    bool swim = false;                 // it is afloat
    bool blocked = false;              // something ahead stopped it
};

enum class Gait : std::uint8_t { kIdle, kStart, kWalk, kBack, kLeft, kRight, kStomp, kTrot, kCanter, kRun, kBuck, kStomp2, kHalt, kRear, kHop, kJump, kFall, kLand, kLandRun, kSwim };

// What a step moved it by, in its own axes as the step began, and the clip's events it passed.
struct Motion {
    Vec3 move;
    float turn = 0;
    std::vector<std::string_view> events;
};

inline constexpr float kBlendSeconds = 0.5F;
// How much of a full turning speed the legs turn at while it walks.
inline constexpr float kWalkTurnSeconds = 0.6F;
inline constexpr float kPaceSeconds = 1.5F;

struct JumpPose {
    float crouch = 0;  // hip drop in game units
    float toe = 0, tuck = 0, drive = 0;
};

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
    bool lowers = false;        // the throw runs backwards: nothing is let go
    float hurried = 0;          // seconds the run key has been held going ahead
    float over = 0.5F;          // seconds the gait blends in over
    float way = 0;              // units a second ahead that a leap carries it
    bool secondKick = false;    // the next kick is stomp2
    std::array<float, 2> lift{};
    JumpPose jump;
};

inline const Clip& ClipOf(const Rig& rig, Gait gait) { return *rig.Named(kClips[std::to_underlying(gait)]); }
inline bool Has(const Rig& rig, Gait gait) { return rig.Named(kClips[std::to_underlying(gait)]) != nullptr; }

// When a clip's event `name` comes; its end without one.
inline float MarkAt(const Clip& clip, std::string_view name)
{
    const auto at = std::ranges::find(clip.events, name, &std::pair<float, std::string>::second);
    return at == clip.events.end() ? clip.Seconds() : at->first;
}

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

// These play out whatever the keys ask.
inline bool Planted(Gait gait) { return gait == Gait::kStomp || gait == Gait::kStomp2 || gait == Gait::kBuck || gait == Gait::kRear; }

// The bomb is back where the throw took it from.
inline bool PutBack(const Walker& w, const Rig& rig) { return !w.hurl || (w.lowers && *w.hurl < MarkAt(*rig.Named("throw"), "weaponAttach.0")); }

// The throw still has the bomb to let go.
inline bool WindsUp(const Walker& w, const Rig& rig) { return w.hurl && !w.lowers && *w.hurl <= MarkAt(*rig.Named("throw"), "weaponFire.0"); }

inline bool Busy(const Walker& w) { return Planted(w.gait) || w.hurl; }

inline bool Paced(Gait gait) { return gait == Gait::kTrot || gait == Gait::kCanter || gait == Gait::kRun; }

// How long past its `Land` mark a hop keeps its pose in the air, as the ground may be a little lower than where it left.
inline constexpr float kLateLanding = 0.1F;

// Carried by Leap, or about to be.
inline bool Leaping(const Walker& w, const Rig& rig)
{
    return w.gait == Gait::kJump || w.gait == Gait::kFall || (w.gait == Gait::kHop && w.at < MarkAt(ClipOf(rig, w.gait), "Land") + kLateLanding);
}

// How long a landing holds it before the keys take it on.
inline constexpr float kLandSeconds = 0.45F;

inline Gait GaitFor(const Walker& w, const Wish& wish, const Rig& rig)
{
    const Gait now = w.gait;
    if (Planted(now) || Leaping(w, rig)) return now;
    if (wish.swim) return Gait::kSwim;
    const bool landing = now == Gait::kLand || now == Gait::kLandRun || now == Gait::kHop;
    if (wish.jump && !landing && Has(rig, Gait::kHop)) return Paced(now) && Has(rig, Gait::kJump) ? Gait::kJump : Gait::kHop;
    if (wish.stomp && !w.hurl) return wish.run && Has(rig, Gait::kBuck) ? Gait::kBuck : w.secondKick && Has(rig, Gait::kStomp2) ? Gait::kStomp2 : Gait::kStomp;
    if (wish.rear && now == Gait::kIdle && wish.ahead == 0 && wish.turn == 0 && Has(rig, Gait::kRear)) return Gait::kRear;
    if (now == Gait::kLand && w.at < kLandSeconds) return now;
    if (now == Gait::kLandRun && wish.ahead > 0) return now;
    // The gallop slides to its stop. That and a landing end in a stand unless the keys ask on.
    if ((now == Gait::kRun || now == Gait::kLandRun) && wish.ahead <= 0 && !wish.blocked && Has(rig, Gait::kHalt)) return Gait::kHalt;
    if ((now == Gait::kHalt || now == Gait::kLand || now == Gait::kHop) && wish.ahead <= 0 && !wish.blocked) return now;
    if (wish.ahead > 0 && wish.run) {
        Gait pace = Gait::kWalk;
        float hurried = w.hurried;
        for (const auto gait : {Gait::kTrot, Gait::kCanter, Gait::kRun}) {
            if (!Has(rig, gait)) continue;
            pace = gait;
            if (hurried < kPaceSeconds) break;
            hurried -= kPaceSeconds;
        }
        if (Paced(pace)) return pace;
    }
    if (wish.ahead > 0) return now == Gait::kWalk || now == Gait::kStart ? now : Paced(now) ? Gait::kWalk : Gait::kStart;
    if (wish.ahead < 0) return Gait::kBack;
    return wish.turn < 0 ? Gait::kLeft : wish.turn > 0 ? Gait::kRight : Gait::kIdle;
}

inline float BlendFor(Gait gait)
{
    switch (gait) {
    case Gait::kLand:
    case Gait::kLandRun: return 0.12F;
    case Gait::kHop:
    case Gait::kJump: return 0.15F;
    case Gait::kHalt:
    case Gait::kRear: return 0.25F;
    case Gait::kFall: return 0.35F;
    default: return kBlendSeconds;
    }
}

// Into `gait`, blended in over the pose as it stands.
inline void Change(Walker& w, Gait gait)
{
    if (w.gait == Gait::kStomp || w.gait == Gait::kStomp2) w.secondKick = w.gait == Gait::kStomp;
    w.from = w.shown;
    w.fromSpeed = w.speed;
    w.fromTurn = w.turning;
    w.gait = gait;
    w.at = 0;
    w.blended = 0;
    w.over = BlendFor(gait);
}

// A standing leap's speed with the way key held, and the paddling's shares of the swim clip's: standing by, and hurried.
inline constexpr float kHopSpeed = 170.0F, kTreadWater = 0.6F, kSwimHard = 1.4F;

// A creature with an `accel` (Mech::Creature) carries its speed ahead, Walker::speed's, from frame to frame. Times its `accel`: how
// it slows with the way key let go, and with the other one held. And the sideways pull it can turn at, in game units a second squared.
inline constexpr float kCoasts = 1.2F, kBrakes = 2.0F, kSidePull = 4.5F * kHavokToGame;
// It turns the other way on the spot once no more than this is left of its turn, radians a second.
inline constexpr float kTurnedOut = 0.05F;

inline bool Carried(Gait gait)
{
    return gait == Gait::kIdle || gait == Gait::kStart || gait == Gait::kWalk || gait == Gait::kBack || gait == Gait::kLeft || gait == Gait::kRight || Paced(gait);
}

// A gait's own speed ahead, game units a second.
inline float PaceOf(const Rig& rig, Gait gait)
{
    if (gait == Gait::kIdle || gait == Gait::kLeft || gait == Gait::kRight || gait == Gait::kHalt) return 0.0F;
    const auto& clip = ClipOf(rig, gait == Gait::kStart ? Gait::kWalk : gait);
    return clip.root.back().y / clip.Seconds();
}

// The gait that suits the speed it carries on its way to `asked`: it changes up and down midway between two gaits' speeds.
inline Gait GaitAt(const Walker& w, const Rig& rig, Gait asked)
{
    const float speed = w.speed.y;
    float pace = PaceOf(rig, Gait::kWalk);
    if (speed < 0) return Gait::kBack;
    if (speed < 0.5F * pace) return PaceOf(rig, asked) <= 0 ? asked : w.gait == Gait::kWalk ? Gait::kWalk : Gait::kStart;
    Gait at = w.gait == Gait::kStart ? Gait::kStart : Gait::kWalk;
    for (const auto gait : {Gait::kTrot, Gait::kCanter, Gait::kRun}) {
        if (!Has(rig, gait)) continue;
        const float next = PaceOf(rig, gait);
        if (speed < std::sqrt(pace * next) * (Paced(w.gait) && w.gait >= gait ? 0.92F : 1.08F)) break;
        at = gait, pace = next;
    }
    return at;
}

// One frame of the legs: the gait the keys ask for, blended in over the pose as it stands, so keys pressed in any order
// and at any time leave no jump. `m.run` quickens the walk; walking, it turns at `m.turnRate`.
inline Motion Step(Walker& w, const Rig& rig, const Mech& m, Wish wish, float delta)
{
    if (w.shown.size() != rig.bones.size()) {
        w = Walker{.torso = w.torso};
        PoseAt(ClipOf(rig, Gait::kIdle), 0.0F, w.shown);
    }
    if (!(delta > 0)) return {};
    w.hurried = wish.run && wish.ahead > 0 ? w.hurried + delta : 0.0F;
    const bool carries = m.creature && m.creature->accel > 0;
    bool brakes = false;
    if (carries) {
        if (wish.blocked) w.speed.y = 0;
        brakes = wish.ahead * w.speed.y < 0;
        if (brakes) wish.ahead = 0;
        if (wish.turn * w.turning < 0 && std::abs(w.turning) > kTurnedOut) wish.turn = 0;
    }
    const auto asks = GaitFor(w, wish, rig);
    if (const auto gait = carries && Carried(asks) ? GaitAt(w, rig, asks) : asks; gait != w.gait) {
        if (gait == Gait::kHop || gait == Gait::kJump) w.way = std::max(w.speed.y, wish.ahead > 0 ? kHopSpeed : 0.0F);
        Change(w, gait);
    }

    if (wish.hurl && !Busy(w)) w.hurl = 0.0F, w.lowers = false;
    if (wish.lower && WindsUp(w, rig)) w.lowers = true;

    const bool turns = w.gait == Gait::kLeft || w.gait == Gait::kRight;
    // The gallop's slide lasts as long as its speed does: the clip's own is over in a third of that.
    const bool slides = w.gait == Gait::kHalt, carried = carries && (Carried(w.gait) || slides);
    if (carried) {
        const float pace = PaceOf(rig, asks), gain = std::abs(pace) > std::abs(w.speed.y) ? 1.0F : brakes || slides ? kBrakes : kCoasts;
        w.speed = {0, Approach(w.speed.y, pace, m.creature->accel * kHavokToGame * gain * delta), 0};
    }
    const float own = carried ? PaceOf(rig, w.gait) : 0.0F;
    // The hooves keep up with the ground.
    const float rate = own != 0 ? std::clamp(w.speed.y / own, 0.5F, 2.0F) : turns ? std::clamp(std::abs(wish.turn), 0.2F, 1.0F) : w.gait == Gait::kSwim ? (wish.ahead <= 0 ? kTreadWater : wish.run ? kSwimHard : 1.0F) : w.gait != Gait::kIdle && !Planted(w.gait) && !Paced(w.gait) && wish.run ? m.run : 1.0F;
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
        // The walk's first steps end as the walk begins, a running landing as the gallop does, and every gait as it begins itself.
        if (w.at >= playing.Seconds() - 1e-5F) {
            w.at = 0;
            if (w.gait == Gait::kStart) w.gait = Gait::kWalk;
            if (w.gait == Gait::kLandRun) w.gait = Gait::kRun;
            if (Planted(w.gait) || w.gait == Gait::kHalt || w.gait == Gait::kLand || w.gait == Gait::kHop || w.gait == Gait::kJump) {
                PoseAt(playing, playing.Seconds(), w.shown);
                Change(w, w.gait == Gait::kJump ? Gait::kFall : Gait::kIdle);
            }
        }
    }
    if (Leaping(w, rig)) clip.move = {0, w.way * delta, 0};
    if (w.gait == Gait::kSwim && wish.ahead <= 0) clip.move = {};
    w.blended = std::min(1.0F, w.blended + delta / w.over);
    const float share = Smooth(w.blended);

    const float fast = carries ? std::abs(w.speed.y) : 0.0F;
    const float turnRate = std::min(m.turnRate, kSidePull / std::max(fast, 1.0F));
    const float asked = (wish.ahead != 0 || own != 0 || w.gait == Gait::kSwim) && !Planted(w.gait) ? wish.turn * turnRate : 0.0F;
    const float turnStep = m.turnRate * delta / (kWalkTurnSeconds * (carries ? 1.0F + fast / PaceOf(rig, Gait::kRun) : 1.0F));
    w.walkTurn += std::clamp(asked - w.walkTurn, -turnStep, turnStep);
    if (!carried) w.speed = w.fromSpeed * (1.0F - share) + clip.move * (share / delta);
    w.turning = w.fromTurn * (1.0F - share) + clip.turn * share / delta;

    PoseAt(ClipOf(rig, w.gait), w.at, w.shown);
    // It bends into a turn: the gait's own turning clip, at the same point of the stride.
    if (const float bend = std::clamp(w.walkTurn / m.turnRate, -1.0F, 1.0F); std::abs(bend) > 0.01F)
        if (const auto* turned = rig.Named(std::string(kClips[std::to_underlying(w.gait)]) + (bend < 0 ? "_left" : "_right"))) {
            std::vector<BonePose> into;
            PoseAt(*turned, w.at / ClipOf(rig, w.gait).Seconds() * turned->Seconds(), into);
            for (std::size_t i = 0; i < into.size(); ++i) w.shown[i] = Lerp(w.shown[i], into[i], std::abs(bend));
        }
    if (share < 1.0F)
        for (std::size_t i = 0; i < w.shown.size(); ++i) w.shown[i] = Lerp(w.from[i], w.shown[i], share);
    if (w.hurl) {
        const auto& hurl = *rig.Named("throw");
        const float from = *w.hurl, to = w.lowers ? std::max(0.0F, from - delta) : from + delta;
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
        w.hurl = to > 0 && to < hurl.Seconds() ? std::optional(to) : std::nullopt;
    }
    return {w.speed * delta, (w.turning + w.walkTurn) * delta, std::move(clip.events)};
}

inline constexpr float kGravity = 9.8F * kHavokToGame;
// It steps down what is less than this and falls off what is more.
inline constexpr float kLedge = 90.0F;

// A creature's leaps and falls. Its clips keep their lowest hoof at its origin, and this carries the origin: from a clip's `Leap`
// mark as fast as brings it back to level ground at the clip's `Land` mark.
struct Leap {
    bool airborne = false;
    float up = 0;       // game units a second
    float dropped = 0;  // how far it has come down from the top

    void Begin(const Clip& clip)
    {
        airborne = true;
        dropped = 0;
        up = 0.5F * kGravity * (MarkAt(clip, "Land") - MarkAt(clip, "Leap"));
    }

    // One frame after Step: `ground` under it and the `room` over it, from its origin. Its rise; `landed` on the frame it comes down.
    float Rise(Walker& w, const Rig& rig, const Wish& wish, float ground, float room, float dt, bool& landed)
    {
        landed = false;
        if (!airborne) {
            if (ground > -kLedge || !Has(rig, Gait::kFall)) return 0;
            airborne = true;
            up = dropped = 0;
            w.way = std::max(0.0F, w.speed.y);
            Change(w, Gait::kFall);
        }
        const float was = up;
        up -= kGravity * dt;
        float rise = (was + up) * 0.5F * dt;
        if (rise > room) rise = room, up = std::min(up, 0.0F);
        // It goes up a bank with the ground.
        if (ground > rise && ground - rise < 40.0F) rise = ground;
        dropped += std::max(0.0F, -rise);
        if (up <= 0 && rise <= ground) {
            airborne = false;
            landed = true;
            up = 0;
            if (w.gait == Gait::kHop) {
                // Its own landing, brought forward on higher ground.
                const float land = MarkAt(ClipOf(rig, Gait::kHop), "Land") + kLateLanding;
                Change(w, Gait::kHop);
                w.at = land;
                w.over = BlendFor(Gait::kLand);
            } else Change(w, wish.swim ? Gait::kSwim : wish.ahead > 0 && w.way > kHopSpeed && Has(rig, Gait::kLandRun) ? Gait::kLandRun : Gait::kLand);
            return ground;
        }
        // Over lower ground the hop's clip ends before the fall does.
        if (w.gait == Gait::kHop && !Leaping(w, rig)) Change(w, Gait::kFall);
        for (auto& lift : w.lift) lift = std::max(0.0F, lift - 400.0F * dt);
        return rise;
    }
};

// A creature standing about unridden (Mech::Creature): the sequence it is playing through, by index into its idles and then its
// spooks (none: its idle loops), which of that one's clips, and the seconds until it starts another.
struct Loafer {
    std::optional<std::size_t> idle;
    std::size_t clip = 0;
    float wait = 0;
    bool down = false;
    bool rising = false;
    bool tumbled = false;  // down from too long a fall: `tumble`, then `tumble_rise`
};

struct Around {
    bool downed = false;    // its health is gone
    bool startled = false;  // hit, or a shot close by
    bool afloat = false;
};

// One frame of it into `w`, each clip blended in over the last as Step blends gaits; the clips' events it passed.
inline std::vector<std::string_view> Loaf(Loafer& l, Walker& w, const Rig& rig, const Mech::Creature& c, Around around, float delta, std::minstd_rand& random)
{
    const bool downed = around.downed;
    const auto between = [&](float lo, float hi) { return std::uniform_real_distribution<float>(lo, hi)(random); };
    if (w.shown.size() != rig.bones.size()) {
        w = Walker{};
        PoseAt(ClipOf(rig, Gait::kIdle), 0.0F, w.shown);
        l = {.wait = between(c.idleSeconds[0], c.idleSeconds[1]), .down = downed};
        // The destroyed bit survives a load. Resume on the ground without playing the fall again.
        if (downed) w.at = rig.Named("death")->Seconds();
    }
    const auto sequence = [&]() -> const std::vector<std::string>& { return *l.idle < c.idles.size() ? c.idles[*l.idle] : c.spooks[*l.idle - c.idles.size()]; };
    const auto playing = [&]() -> const Clip& {
        if (l.rising) return *rig.Named(l.tumbled ? "tumble_rise" : "rise");
        if (l.down) return *rig.Named(l.tumbled ? "tumble" : "death");
        return l.idle ? *rig.Named(sequence()[l.clip]) : ClipOf(rig, around.afloat && Has(rig, Gait::kSwim) ? Gait::kSwim : Gait::kIdle);
    };
    const auto change = [&] {
        w.from = w.shown;
        w.at = 0;
        w.blended = 0;
        w.over = kBlendSeconds;
    };
    if (downed && (!l.down || l.rising)) {
        change();
        l = {.down = true};
        w.lift = {};
        w.jump = {};
    }
    std::vector<std::string_view> events;
    if (l.down) {
        // A separate recovery starts on the flank. Early aid and rigs without one unwind the fall in place.
        if (!downed && !l.rising && w.at == playing().Seconds() && rig.Named("rise")) {
            l.rising = true;
            w.at = 0;
        }
        const float end = playing().Seconds(), was = w.at;
        w.at = std::clamp(w.at + (downed || l.rising || l.tumbled ? delta : -delta), 0.0F, end);
        if (l.tumbled)
            for (const auto& [when, name] : playing().events)
                if (when >= was && when < w.at) events.push_back(name);
        if (!downed && w.at == (l.rising ? end : 0.0F)) {
            l = {.wait = between(c.idleSeconds[0], c.idleSeconds[1])};
            change();
        }
    } else if (around.afloat) {
        if (l.idle) change();
        l.idle.reset();
    } else if (around.startled && !c.spooks.empty() && (!l.idle || *l.idle < c.idles.size())) {
        l.idle = c.idles.size() + std::uniform_int_distribution<std::size_t>(0, c.spooks.size() - 1)(random), l.clip = 0;
        change();
        w.over = 0.2F;
    } else if (!l.idle && !c.idles.empty() && (l.wait -= delta) <= 0) {
        l.idle = std::uniform_int_distribution<std::size_t>(0, c.idles.size() - 1)(random), l.clip = 0;
        change();
    }
    for (float left = l.down ? 0.0F : delta; left > 0;) {
        const auto& clip = playing();
        const float step = std::min(left, clip.Seconds() - w.at);
        for (const auto& [when, name] : clip.events)
            if (when >= w.at && when < w.at + step) events.push_back(name);
        w.at += step;
        left -= step;
        if (w.at < clip.Seconds() - 1e-5F) continue;
        w.at = 0;
        if (!l.idle) continue;
        if (++l.clip == sequence().size()) l = {.wait = between(c.idleSeconds[0], c.idleSeconds[1])};
        PoseAt(clip, clip.Seconds(), w.shown);
        change();
    }
    w.blended = std::min(1.0F, w.blended + delta / w.over);
    PoseAt(playing(), w.at, w.shown);
    if (const float share = Smooth(w.blended); share < 1.0F && w.from.size() == w.shown.size())
        for (std::size_t i = 0; i < w.shown.size(); ++i) w.shown[i] = Lerp(w.from[i], w.shown[i], share);
    return events;
}

// The least and most seconds between a creature's calls, ridden or not.
inline constexpr std::array<float, 2> kCallSeconds{15.0F, 45.0F};

// Whether it calls this frame; `wait` starts at 0.
inline bool Calls(float& wait, float delta, std::minstd_rand& random)
{
    const bool due = wait > 0 && wait <= delta;
    wait = wait > delta ? wait - delta : std::uniform_real_distribution<float>(kCallSeconds[0], kCallSeconds[1])(random);
    return due;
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
    const auto& jump = fall.stood.jump;
    w.jump = {jump.crouch * (1.0F - share), jump.toe * (1.0F - share), jump.tuck * (1.0F - share), jump.drive};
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

// What a bone carries from its `rest` pose to `now`: a point that rode on it there, and a direction.
struct Carry {
    Basis turn;
    Vec3 shift;

    Vec3 Apply(Vec3 p) const { return turn.Apply(p) + shift; }
    Vec3 Undo(Vec3 p) const { return turn.ApplyInverse(p - shift); }
};

inline Carry CarryOf(const ModelPose& rest, const ModelPose& now)
{
    const Basis turn = Compose(now.turn, Transposed(rest.turn));
    return {turn, now.at - turn.Apply(rest.at)};
}

// The head's own turn past the torso's, at most.
inline constexpr float kHeadYaw = 0.9F, kHeadPitch = 0.5F;

// Two-bone IK. The sole keeps its clip angle except when rolling off the toe or trailing in a jump.
inline void LiftFoot(const Rig& rig, const Leg& leg, float lift, std::vector<ModelPose>& pose, float ahead = 0, float pitch = 0)
{
    const auto of = [&](int bone) -> ModelPose& { return pose[static_cast<std::size_t>(bone)]; };
    const Vec3 hip = of(leg.thigh).at, knee = of(leg.knee).at, ankle = of(leg.ankle).at;
    const float upper = (knee - hip).Length(), lower = (ankle - knee).Length();
    if (upper < 1.0F || lower < 1.0F) return;
    const Vec3 to = ankle + Vec3{0, ahead, lift} - hip;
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
    const Basis sole = RotateX(-pitch);
    const Basis thighTurn = ArcRotation(vehicles::Unit(knee - hip), vehicles::Unit(newKnee - hip)), shinTurn = ArcRotation(vehicles::Unit(ankle - knee), vehicles::Unit(newAnkle - newKnee));
    enum Part : std::uint8_t { kNone, kThigh, kShin, kFoot };
    std::vector<Part> part(rig.bones.size(), kNone);
    for (std::size_t i = 0; i < rig.bones.size(); ++i) {
        const int parent = rig.bones[i].parent, bone = static_cast<int>(i);
        part[i] = bone == leg.thigh ? kThigh : bone == leg.knee ? kShin : bone == leg.ankle ? kFoot : parent >= 0 ? part[static_cast<std::size_t>(parent)] : kNone;
        auto& p = pose[i];
        if (part[i] == kThigh) p = {Compose(thighTurn, p.turn), hip + thighTurn.Apply(p.at - hip)};
        else if (part[i] == kShin) p = {Compose(shinTurn, p.turn), newKnee + shinTurn.Apply(p.at - knee)};
        else if (part[i] == kFoot) {
            if (pitch != 0) p = {Compose(sole, p.turn), newAnkle + sole.Apply(p.at - ankle)};
            else p.at = p.at + newAnkle - ankle;
        }
    }
}

// Every bone in the model's space: the clips' pose, the torso turned about the waist, the head `yaw` further and
// `pitch` (down is positive) with the look, and the feet lifted to the ground under them (Walker::lift).
inline std::vector<ModelPose> PoseOf(const Walker& w, const Rig& rig, float yaw, float pitch)
{
    std::vector<ModelPose> pose(rig.bones.size());
    const auto& jump = w.jump;
    const float back = 0.85F * jump.crouch;
    const float lean = 0.0036F * jump.crouch + 0.11F * jump.tuck;
    // Only the upper body borrows the braced arms. Each foot has its own trajectory.
    const BonePose* raised = nullptr;
    const float share = std::min(1.0F, jump.crouch / 130.0F + jump.tuck * (0.46F + 0.45F * jump.drive));
    if (share > 0) {
        const auto& clip = ClipOf(rig, Gait::kStomp);
        const auto frame = std::min(static_cast<std::size_t>(0.4F * clip.fps), clip.root.size() - 1);
        raised = &clip.poses[frame * pose.size()];
    }
    for (std::size_t i = 0; i < pose.size(); ++i) {
        const int parent = rig.bones[i].parent, bone = static_cast<int>(i);
        auto local = w.shown[i];
        if (raised)
            for (int p = parent; p >= 0; p = rig.bones[static_cast<std::size_t>(p)].parent)
                if (p == rig.spine) {
                    local = Lerp(local, raised[i], share);
                    break;
                }
        const ModelPose above = parent >= 0 ? pose[static_cast<std::size_t>(parent)] : ModelPose{};
        pose[i] = {Compose(above.turn, BasisOf(local.turn)), above.at + above.turn.Apply(local.at)};
        if (parent < 0) pose[i].at = pose[i].at - Vec3{0, back, jump.crouch};
        if (bone == rig.spine) {
            if (lean > 0) pose[i].turn = Compose(RotateX(-lean), pose[i].turn);
            pose[i].turn = Compose(RotateZ(-w.torso), pose[i].turn);
        }
        if (bone == rig.neck || bone == rig.neck2) {
            const Vec3 side = RotateZ(-w.torso).c0;
            const Basis nod = AxisRotation(side, -std::clamp(pitch, -kHeadPitch, kHeadPitch));
            pose[i].turn = Compose(RotateZ(-std::clamp(yaw, -kHeadYaw, kHeadYaw)), Compose(nod, pose[i].turn));
        }
    }
    // Prime's front tread is 84 forward and 69 below the ankle. Rock about it through the first 18 units of rise.
    const Vec3 toe{0, 84, -69};
    const float roll = 0.24F * jump.toe;
    const Vec3 pivot = toe - RotateX(-roll).Apply(toe);
    for (std::size_t i = 0; i < rig.legs.size(); ++i) {
        const bool lead = i == 0;
        const float arc = jump.tuck;
        const float reach = (lead ? 14.0F : 0.0F) - 46.0F * jump.drive;
        const float height = (lead ? 7.0F : 10.0F) + 12.0F * jump.drive;
        const float point = (lead ? 0.19F : 0.24F) + 0.19F * jump.drive;
        const float lift = w.lift[i] + jump.crouch + pivot.z - 18.0F * jump.toe + arc * height;
        LiftFoot(rig, rig.legs[i], lift, pose, back + pivot.y + arc * reach, roll + arc * point);
    }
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
// A creature's: its rider goes under a bridge that a mech would step onto.
inline constexpr float kCreatureLookFrom = 230.0F;
// Beside a ferry, what is ahead is looked for from over its own head: from under its hull, in deep water, the bed there would be ground.
inline constexpr float kLookOverHull = 900.0F;

// What stops it.
enum class Stop : std::uint8_t { kNone, kEdge, kNoGround, kRise, kDrop, kWall, kWater };
inline constexpr std::array<const char*, 7> kStops{"nothing", "the edge of the world", "no ground ahead", "too steep or high", "a drop", "a wall", "deep water"};

// Whether it may go `way` (1 ahead, -1 back), from what lies within `reach` of it at either foot. The ground there is held against the
// ground under that side of it, not against its origin: that is at the lower foot, behind and under it on a climb. All in its own
// axes, from its origin: `ground(x, y, from)`, the first height there down from `from`, and `blocked(from, to)`, whether something solid is on that line.
template <class Ground, class Blocked>
Stop Ahead(float reach, float way, Ground&& ground, Blocked&& blocked, bool airborne = false, float lookFrom = kLookFrom)
{
    constexpr float kApart = 90.0F, kRoom = 60.0F;
    for (const float side : {-kApart, kApart}) {
        // A jet clears a ledge once the soles do. Check at the current height, independent of the slope below.
        if (airborne) {
            if (!ground(side, way * reach, 30.0F)) return Stop::kNoGround;
            for (const float height : {30.0F, 300.0F, 560.0F, 840.0F})
                if (blocked(Vec3{side, 0, height}, Vec3{side, way * (reach + kRoom), height})) return Stop::kWall;
            continue;
        }
        const float here = ground(side, 0.0F, lookFrom).value_or(0.0F);
        const auto over = ground(side, way * reach, here + lookFrom);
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

// What a creature in the air meets: only what stands higher than it leaps.
template <class Blocked>
Stop LeapAhead(float reach, Blocked&& blocked)
{
    for (const float side : {-20.0F, 20.0F})
        for (const float height : {120.0F, 190.0F})
            if (blocked(Vec3{side, 0, height}, Vec3{side, reach + 40.0F, height})) return Stop::kWall;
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

struct Jetpack {
    HoldKey key;
    bool airborne = false, firing = false;
    float up = 0, ahead = 0;  // game units a second
    float elapsed = 0, startBend = 0, settling = 0, impact = 0;
    static constexpr float kCompress = 0.19F, kRecover = 0.50F;

    // A tap still stomps. Holding through ignition spends one burst, even if the key stays down past the refill.
    bool Press(bool down)
    {
        const bool tap = !down && key.down && !key.fired && !airborne;
        key.Press(down);
        return tap;
    }

    void Ignite(Walker& w, BoostMeter& meter, const BoostTuning& tuning, bool powered, bool ceiling, float dt)
    {
        constexpr float kIgnition = 0.30F;
        const bool ready = powered && !Busy(w) && settling <= 0;
        const bool start = key.Step(dt, airborne ? 0.0F : kIgnition);
        firing = meter.Step(tuning, dt, false, ready && key.down && (start || firing), ceiling).vertical;
        if (airborne) return;
        if (settling > 0) {
            settling = std::max(0.0F, settling - dt);
            const float left = (settling - kRecover) / kCompress;
            w.jump.crouch = left > 0 ? impact + (startBend - impact) * left * left : impact * Smooth(settling / kRecover);
        } else if (ready && key.down && (!key.fired || firing) && meter.charge > 0) {
            w.jump.crouch = 65.0F * Smooth(std::clamp((key.held - 0.04F) / (kIgnition - 0.04F), 0.0F, 1.0F));
        } else w.jump.crouch = Approach(w.jump.crouch, 0, 310.0F * dt);
        if (firing) {
            airborne = true;
            elapsed = 0;
            startBend = w.jump.crouch;
            ahead = w.speed.y;
        }
    }

    // Ground and headroom relative to the current pose, in game units. Recovering a saved jump starts with no thrust.
    float Rise(Walker& w, const std::array<std::optional<float>, 2>& under, float ground, float room, float acceleration, float dt)
    {
        const float was = up;
        up += ((firing ? acceleration : 0.0F) - 9.8F) * kHavokToGame * dt;
        float rise = (was + up) * 0.5F * dt;
        if (rise > room) {
            rise = room;
            up = 0;
            firing = false;
        }
        if (up <= 0 && rise <= ground) {
            startBend = w.jump.crouch;
            impact = std::min(-up * 0.048F, 90.0F);
            settling = impact > 0 ? kCompress + kRecover : 0.0F;
            airborne = firing = false;
            up = ahead = 0;
            w.jump = {.crouch = startBend};
            rise = ground;
        } else {
            elapsed += dt;
            const float height = std::max(0.0F, rise - ground);
            const float brace = std::min(1.0F, height / std::max(60.0F, -0.60F * up));
            const float lift = Smooth(std::clamp((elapsed - 0.20F) / 0.52F, 0.0F, 1.0F));
            const float extend = Smooth(std::min(1.0F, elapsed / 0.26F));
            w.jump.crouch = startBend * (1.0F - extend) + std::clamp(-up * 0.015F, 0.0F, 19.0F) * Smooth(1.0F - brace);
            w.jump.toe = (1.0F - lift) * std::min(1.0F, height / 18.0F);
            w.jump.tuck = lift * Smooth(brace);
            w.jump.drive = std::clamp(0.56F + up * kGameToHavok * 0.021F, 0.0F, 1.0F);
            if (up < 0 && ground < 0 && brace < 1.0F) ahead *= std::min(1.0F, 1.0F - rise / ground);
        }
        for (std::size_t i = 0; i < w.lift.size(); ++i) {
            const float floor = under[i].value_or(ground);
            const float lift = floor - ground > kDrop ? 0.0F : std::clamp(floor - rise, 0.0F, kMostLift);
            w.lift[i] = Approach(w.lift[i], lift, kLiftSpeed * dt);
        }
        return rise;
    }
};

}
