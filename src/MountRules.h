#pragma once

#include "RiderRules.h"

// Getting on and off a two-wheeler (Vehicles.cpp Mount). tools/make_mount.py keys the two clips to these numbers (it
// reads this file): both play in place, the player's origin carried by the plugin between the stand spot beside the
// bike and the seat marker, and the hands and feet go onto each bike's own grips, pegs or pedals (RiderSolve.h
// ApplyMount) over the beats below.
namespace vehicles::mount {

inline constexpr float kOnSeconds = 1.5F, kOffSeconds = 1.4F;

// Long bars put the bracing boot beyond leg reach if the rider stands too far forward of the saddle.
inline constexpr float kStandOut = 42.0F, kStandBehindGrip = 22.0F, kStandAhead = 6.0F;
// The bike the clips were keyed on (the Motorcycle), from its seat marker: the left grip's way ahead, and the ground.
inline constexpr float kRefGripAhead = 20.9F, kRefSeatHeight = 30.0F;
// Getting on, the player is carried from where they stood to the stand spot over the clip's first kGlideSeconds (the
// graph's own blend into it is 0.2 s).
inline constexpr float kGlideSeconds = 0.25F;

// Each beat a ramp from its first second to its second, eased: getting on it takes each part from the clip's own pose
// to the seated one; getting off, back.
struct Beats {
    // The origin from the stand spot to the seat marker.
    float path[2];
    // The body (tilt with the bike, the reach toward its grips: Apply).
    float body[2];
    // Each hand onto its grip.
    float hands[2][2];
    // Each foot off the ground it stood on (getting off: onto it).
    float pins[2][2];
    // Each foot onto its peg, pedal or planted spot.
    float seats[2][2];
    // Getting off: the last seated pose fades out (pose::HoldLast), covering the stand-up's reset and the clip's blend in.
    float held[2];
};
inline constexpr Beats kOn{{0.47F, 1.27F}, {1.1F, 1.5F}, {{0.13F, 0.4F}, {1.03F, 1.3F}}, {{1.1F, 1.4F}, {0.47F, 0.57F}},
    {{1.1F, 1.4F}, {1.0F, 1.2F}}, {0.0F, 0.0F}};
inline constexpr Beats kOff{{0.27F, 1.07F}, {0.13F, 0.37F}, {{1.0F, 1.3F}, {0.17F, 0.47F}}, {{0.17F, 0.4F}, {0.9F, 1.03F}},
    {{0.17F, 0.4F}, {0.3F, 0.47F}}, {0.2F, 0.33F}};

inline float Ramp(float t, const float (&span)[2])
{
    return span[1] > span[0] ? Eased(std::clamp((t - span[0]) / (span[1] - span[0]), 0.0F, 1.0F)) : 0.0F;
}

// How far each part is posed as seated at `t` seconds into the clip, and the share of the way from the stand spot to
// the seat the origin has come.
struct Weights {
    float path = 0, body = 0, held = 0;
    float hands[2]{}, pins[2]{}, seats[2]{};
};
inline Weights WeightsAt(bool off, float t)
{
    const Beats& b = off ? kOff : kOn;
    const auto on = [&](const float (&span)[2]) { return off ? 1.0F - Ramp(t, span) : Ramp(t, span); };
    Weights w{on(b.path), on(b.body), off ? 1.0F - Ramp(t, b.held) : 0.0F};
    for (std::size_t side = 0; side < 2; ++side) {
        w.hands[side] = on(b.hands[side]);
        w.seats[side] = on(b.seats[side]);
        w.pins[side] = 1.0F - on(b.pins[side]);
    }
    return w;
}

// The stand spot from the seat marker (the bike's axes: right, forward, up), its left grip `gripAhead` ahead of the
// marker and the ground `seatHeight` under it.
inline Vec3 StandSpot(float gripAhead, float seatHeight) { return {-kStandOut, std::min(gripAhead - kStandBehindGrip, kStandAhead), -seatHeight}; }

// The origin from the seat marker at `w` (WeightsAt): along the clips' own path, plus this bike's stand spot's way from
// theirs (`stand`). A seat higher than the Motorcycle's is risen to only as the last foot leaves the ground or once the
// first is on it (taken along the path, a bicycle's lifted the standing foot 7 off the ground); a lower one along the path.
inline float Rise(Vec3 off, const Weights& w) { return off.z < 0 ? 1.0F - std::max(w.pins[0], w.pins[1]) : w.path; }
inline Vec3 OriginAt(Vec3 stand, const Weights& w)
{
    const Vec3 clips = StandSpot(kRefGripAhead, kRefSeatHeight), off = stand - clips;
    return (clips + Vec3{off.x, off.y, 0.0F}) * (1.0F - w.path) + Vec3{0.0F, 0.0F, off.z} * (1.0F - Rise(off, w));
}
// How far the origin is from where the clips have it, the other way: where a foot still standing on the ground stays.
inline Vec3 PinShift(Vec3 stand, const Weights& w)
{
    const Vec3 off = stand - StandSpot(kRefGripAhead, kRefSeatHeight);
    return Vec3{off.x, off.y, 0.0F} * w.path + Vec3{0.0F, 0.0F, off.z} * Rise(off, w);
}

struct View {
    float pitch;
    Vec3 shift;
};

inline View ViewAt(bool off, float t, float fromPitch, const Weights& w)
{
    const float brace = w.hands[0] * (1.0F - w.hands[1]);
    const float swing = 4.0F * w.path * (1.0F - w.path);
    const float look = std::lerp(fromPitch, 22.0F * kDegToRad, Eased(std::min(t / 0.42F, 1.0F)));
    const float settle = off ? 1.0F - w.hands[0] : w.body;
    return {std::lerp(look, 0.0F, settle), {2.0F * swing, 6.0F * brace, 5.0F * swing - 3.0F * brace}};
}

inline Vec3 ReachGrip(Vec3 grip, std::size_t side, float held)
{
    const float out = side == 0 ? -1.0F : 1.0F;
    const Vec3 low{out * 23.0F, 9.0F, 26.0F};
    const Vec3 arc{out * 5.0F, -3.0F, 10.0F};
    return low + (grip - low) * held + arc * (4.0F * held * (1.0F - held));
}

}  // namespace vehicles::mount
