#pragma once

#include "VehicleRules.h"

#include <cmath>
#include <limits>

// Engine-free rules of a hitched trailer (catalog `trailer`, `Trailer` in VehicleRules.h): where it hangs behind the
// truck. Game units, the chassis frame (+X right, +Y forward, +Z up).
namespace vehicles {

struct Pose {
    Basis rotation;
    Vec3 origin;
};

// Nose-up pitch (radians, about its own X through the kingpin) that sets the trailer's rear axle (`axle`, its frame) at
// its own height in the truck's frame while the kingpin is on the hitch: its tyres on the ground the truck's stand on.
// The fifth wheel is higher than the trailer's floor, so a hitched trailer leans back a little.
inline float HitchPitch(Vec3 hitch, Vec3 kingpin, Vec3 axle)
{
    const float dy = axle.y - kingpin.y, dz = axle.z - kingpin.z;
    const float reach = std::sqrt(dy * dy + dz * dz);
    if (reach <= 0) return 0;
    // dy sin a + dz cos a = axle.z - hitch.z, i.e. sin(a + psi) = s with psi = atan2(dz, dy); the root nearer level.
    const float s = std::clamp((axle.z - hitch.z) / reach, -1.0F, 1.0F), psi = std::atan2(dz, dy);
    float best = 0, bestAbs = std::numeric_limits<float>::max();
    for (const float root : {std::asin(s) - psi, kPi - std::asin(s) - psi}) {
        const float a = std::remainder(root, 2.0F * kPi);
        if (std::abs(a) < bestAbs) best = a, bestAbs = std::abs(a);
    }
    return best;
}

// How far the trailer is turned from straight behind the truck about the truck's up, radians, clockwise from above
// (FO4's heading sense): positive swings its nose to the truck's right.
inline float Articulation(const Basis& truck, const Basis& trailer) { return Heading(truck.ApplyInverse(trailer.c1)); }

// The rate (rad/s, as Articulation grows) a trailer turned `articulation` from straight behind may keep of `rate`, held
// within `limit` (radians): slower the nearer it gets, and past it back in. Away from the limit it is `rate`.
inline float FoldRate(float articulation, float rate, float limit)
{
    constexpr float kSlowing = 8.0F, kFastestBack = 1.0F;
    const float side = articulation < 0 ? -1.0F : 1.0F;
    return side * std::min(side * rate, std::max((limit - std::abs(articulation)) * kSlowing, -kFastestBack));
}

// The trailer hitched to a truck at `truck`: turned `articulation` from straight behind it, kingpin on the hitch,
// pitched about the kingpin so its wheels' middle (`axle`) stands at its own height.
inline Pose HitchedPose(const Pose& truck, const Trailer& t, float articulation)
{
    const Basis rotation = Compose(truck.rotation, Compose(RotateZ(-articulation), RotateX(HitchPitch(t.hitch, t.kingpin, t.axle))));
    return {rotation, truck.origin + truck.rotation.Apply(t.hitch) - rotation.Apply(t.kingpin)};
}

// A reference's angles (radians) for a rotation. The engine builds a non-actor's 3D from them with
// NiMatrix3::FromEulerAnglesXYZ (TESObjectREFR::GetOrientation): RotateX(-x) RotateY(-y) RotateZ(-z) here. This is its
// inverse, NiMatrix3::ToEulerAnglesXYZ's formula (OG 0x1b906a0) with an exact atan2; a heading h gives {0, 0, h}.
inline Vec3 RefAngles(const Basis& r)
{
    return {std::atan2(r.c2.y, r.c2.z), -std::asin(std::clamp(r.c2.x, -1.0F, 1.0F)), std::atan2(r.c1.x, r.c0.x)};
}

// The rotation a reference's angles give (RefAngles' inverse), for one with no 3D to read it from.
inline Basis RefRotation(Vec3 angles) { return Compose(RotateX(-angles.x), Compose(RotateY(-angles.y), RotateZ(-angles.z))); }

// A parked trailer: hitched to a truck standing level at `truck` facing `heading` (FO4's, clockwise from north), as
// the truck's reference records it, turned `articulation` from straight behind. Its reference records this pose, pitch
// and all (a level one would sink its nose into the fifth wheel), so it spawns, loads and is reset with its kingpin in
// the fifth wheel's hole and its tyres on the truck's ground.
inline Pose ParkedPose(Vec3 truck, float heading, const Trailer& t, float articulation = 0.0F)
{
    return HitchedPose({RotateZ(-heading), truck}, t, articulation);
}

// A parked trailer whose kingpin is farther than this (HitchGap) from its truck's hitch was moved apart from it (by the
// console, a script, a reset): it is parked straight behind again.
constexpr float kTrailerAdrift = 300.0F;

// How far (across the ground) the kingpin of a trailer recorded at `trailer`, facing `trailerHeading`, is from the hitch
// of a truck recorded at `truck`, facing `truckHeading`: near 0 parked straight behind or turned about the kingpin
// (read level, a parked trailer's pitch moves its kingpin a couple of units).
inline float HitchGap(Vec3 truck, float truckHeading, Vec3 trailer, float trailerHeading, const Trailer& t)
{
    const Vec3 d = trailer + RotateZ(-trailerHeading).Apply(t.kingpin) - truck - RotateZ(-truckHeading).Apply(t.hitch);
    return std::hypot(d.x, d.y);
}

// The place on a trailer the next companion takes, one that sits a seat before a standing place: `fits` a person or a dog, as for
// RideOf; a super mutant, a robot or power armor only stands.
template <class Taken>
std::optional<std::size_t> PlaceOnTrailer(const Trailer& t, bool fits, Taken&& taken)
{
    for (const bool stand : {false, true})
        for (std::size_t i = 0; i < t.seats.size(); ++i)
            if (t.seats[i].stand == stand && (stand || fits) && !taken(i)) return i;
    return std::nullopt;
}

// Whether a vehicle of `box` bounds may be parked on it: one that stands on its wheels, with nothing behind it but a dog's cart.
inline bool Takes(const Trailer::Carry& carry, const Config& c, const Box& box)
{
    return !c.boat && !c.airship && !c.mech && !c.plane && !c.rotor && !c.hover && !c.rider.sidecar && (!c.trailer || c.trailer->dog) &&
           box.max.x - box.min.x <= carry.width && box.max.y - box.min.y <= carry.length;
}

// Where its origin goes, the trailer's frame: its front end against the stop, between the rails, on its wheels.
inline Vec3 StandsOn(const Trailer::Carry& carry, const Config& c, const Box& box)
{
    return carry.front + Vec3{-0.5F * (box.min.x + box.max.x), -box.max.y, c.stance};
}

inline bool OnFlatbed(const Trailer::Carry& deck, const Config& c, const Box& box, Vec3 at, const Basis& turn)
{
    if (!Takes(deck, c, box) || turn.c2.z < 0.95F || std::abs(at.z - c.stance - deck.front.z) > 20.0F) return false;
    for (const float x : {box.min.x, box.max.x})
        for (const float y : {box.min.y, box.max.y}) {
            const Vec3 p = at + turn.Apply({x, y, 0}) - deck.front;
            if (std::abs(p.x) > deck.width * 0.5F || p.y > 0 || p.y < -deck.length) return false;
        }
    return true;
}

// The whole arc, so a long vehicle straddling the hinge keeps the truck parked.
inline bool AcrossRamp(const Trailer::Carry::Ramp& ramp, const Box& box, Vec3 at, const Basis& turn)
{
    const Box sweep{{-ramp.halfWidth, -ramp.length, -ramp.length * 0.6F}, {ramp.halfWidth, 0, ramp.length}};
    return TakesPlace(sweep, ramp.pivot.hinge, 0, box, at, Heading(turn.c1), 0);
}

// What becomes of a vehicle's trailer: placed (or kept, put back behind if adrift), kept as it is (none placed), or
// removed. A truck's is always there. A dog cart (Trailer::dog) is placed for a dog getting on, stays behind the parked
// bike while a dog follows the player and goes once none does.
enum class TrailerFate { kPlace, kKeep, kRemove };

inline TrailerFate FateOf(const Trailer& t, bool dogBoards, bool dogFollows)
{
    if (!t.dog || dogBoards) return TrailerFate::kPlace;
    return dogFollows ? TrailerFate::kKeep : TrailerFate::kRemove;
}

}
