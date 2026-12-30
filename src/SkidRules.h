#pragma once

#include "RiderRules.h"
#include "VehicleRules.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Skids, the engine-free half (TyreMarks.cpp draws the marks, Vehicles.cpp plays the squeal and the dust): how hard
// each wheel skids, on what, and the strips its marks are drawn as. Positions are game units, world space.
namespace vehicles::skid {

// How fast a tyre's patch slides over the ground (m/s) before it marks at all, and where its mark is full.
inline constexpr float kMinSlip = 0.5F, kFullSlip = 4.0F;

struct Options {
    bool skidding = true, burnouts = true;
    bool rolling = false, donuts = false, drifting = false, surfaces = false;
    float assist = 0.5F;
};

inline bool RoadWheels(const Config& c)
{
    return !c.skidSteer && c.tracks.empty() && !c.rider.pedals && !c.hover && !c.boat && !c.plane && !c.rotor &&
           !c.airship && !c.physics.gearRatios.empty() && c.wheels.size() >= 2;
}

inline float BurnoutPedal(const DriveKeys& keys, float pedal)
{
    if (keys.forward && keys.back) return 1.0F;
    if (keys.pedals && keys.brake > 0.5F && keys.gas > 0.5F) return keys.gas;
    return keys.handbrake && pedal < -0.5F ? -pedal : 0.0F;
}

struct Burnout {
    bool held = false;
    bool rolling = false, donut = false;
    int axle = 1;
    float revs = 0;

    void Step(const Config& c, DriveLayout layout, float pedal, float speedKmh, bool planted, float dt,
              const Options& options = {}, float steer = 0, float alongKmh = 0)
    {
        if (!planted || !RoadWheels(c)) {
            *this = {};
            return;
        }
        const bool start = pedal > 0 && alongKmh > -2.0F;
        const bool stationary = held && !rolling && !donut;
        donut = start && options.donuts && DriveChoosable(c) && std::abs(steer) >= (donut ? 0.55F : 0.8F) &&
                speedKmh < (donut ? 27.0F : 10.0F);
        rolling = start && !donut && options.rolling && !stationary && std::abs(steer) < 0.55F &&
                  (rolling || alongKmh >= 3.0F) && speedKmh < (rolling ? 26.0F : 21.0F);
        held = donut || rolling || (start && options.burnouts && speedKmh < (stationary ? 8.0F : 3.0F));
        if (held) {
            const auto drive = layout == DriveLayout::kOwn ? OwnLayout(c) : layout;
            if (drive == DriveLayout::kOwn) {
                *this = {};
                return;
            }
            axle = drive == DriveLayout::kFront ? 0 : 1;
        }
        revs = Approach(revs, held ? pedal : 0.0F, dt * (held ? 1.4F : 2.8F));
    }

    bool Locked() const { return held && !rolling && !donut; }

    float Throttle(float pedal, float speedKmh) const
    {
        if (Locked()) return pedal;
        const float target = (donut ? 13.0F : 21.0F) * pedal;
        return std::clamp((target - speedKmh) * 0.25F, 0.0F, pedal);
    }

    float Slip(const Physics& p) const
    {
        // At redline in first gear, relative to a rolling wheel.
        return revs * p.topSpeedKmh / 3.6F * p.gearRatios.back() / p.gearRatios.front();
    }
};

struct Drift {
    float direction = 0, amount = 0;

    void Step(bool available, bool handbrake, float steer, float gas, float alongKmh, float slip, float dt)
    {
        if (!available || alongKmh < 10.0F || std::abs(slip) > 1.15F) {
            *this = {};
            return;
        }
        if (!direction && handbrake && alongKmh >= 21.0F && std::abs(steer) > 0.3F)
            direction = std::copysign(1.0F, steer);
        if (!direction) return;
        const bool holding = handbrake || (gas > 0.1F && (steer * direction > 0.15F || slip * direction > 0.12F));
        amount = Approach(amount, holding ? 1.0F : 0.0F, dt * (holding ? 5.0F : 3.0F));
        if (amount == 0) direction = 0;
    }

    float Countersteer(float steer, float slip, float assist) const
    {
        if (!direction || steer * direction < 0) return steer;
        const float correction = std::clamp(slip * direction * 2.2F, 0.0F, 1.0F);
        return std::lerp(steer, -direction, amount * assist * correction);
    }

    // A turn to the right has positive steering and a negative angular velocity about the roof axis.
    float YawChange(float steer, float gas, float slip, float yaw, float assist, float dt) const
    {
        const float target = direction * (0.16F + 0.32F * gas) + steer * 0.16F;
        const float rate = std::clamp((target - slip) * 3.4F + steer * 0.55F, -1.6F, 1.6F);
        return std::clamp(-rate - yaw, -5.0F * dt, 5.0F * dt) * amount * assist;
    }
};

// Havok's friction solver reports per axle, copied to each of its wheels (hknpVehicleInstance::applyResultsToWheelInfo):
// skidEnergyDensity, the energy a sliding tyre destroys in a step over its speed, which is 0 until the tyre is past its
// friction ellipse and on anything but static ground; forwardSlipVelocity, the tyre surface's speed over the ground
// beyond rolling (wheelspin, a locked wheel); sideSlipVelocity, the axle's sideways speed. The energy says whether it
// skids, the slip how hard: 0 below kMinSlip, 1 from kFullSlip.
inline float Intensity(float energyDensity, float forwardSlip, float sideSlip)
{
    if (!(energyDensity > 0.0F)) return 0.0F;
    const float slip = std::sqrt(forwardSlip * forwardSlip + sideSlip * sideSlip);
    if (!std::isfinite(slip)) return 0.0F;
    return std::clamp((slip - kMinSlip) / (kFullSlip - kMinSlip), 0.0F, 1.0F);
}

// What a skid does on the FO4 material under the wheel (BGSMaterialType names: MaterialStoneConcrete, Material_Dirt,
// MaterialDirtGravel, MaterialGrass, Material_Water, ...; FO4 has no asphalt type, its roads are stone/concrete):
// hard ground squeals and takes a dark mark, soft ground throws dirt and takes a rut, water neither.
enum class Surface : std::uint8_t { kHard, kSoft, kWater };

inline Surface SurfaceOf(std::string_view material)
{
    for (const char* pattern : {"*water*", "*puddle*"})
        if (GlobMatch(pattern, material)) return Surface::kWater;
    for (const char* pattern : {"*dirt*", "*mud*", "*sand*", "*gravel*", "*grass*", "*snow*", "*leaves*"})
        if (GlobMatch(pattern, material)) return Surface::kSoft;
    return Surface::kHard;
}

// A vertical material pick can find the landscape just below a road, bridge or trailer.
inline std::string_view WheelMaterial(std::string_view material, bool terrain)
{
    if (terrain && material.empty()) return "dirt";
    if (!terrain && SurfaceOf(material) == Surface::kSoft) return {};
    return material;
}

inline float SurfaceGrip(Surface surface, std::string_view material, float wet)
{
    if (surface == Surface::kWater) return 1.0F;
    if (surface == Surface::kHard) return 1.0F - 0.24F * wet;
    if (GlobMatch("*gravel*", material)) return 0.68F;
    if (GlobMatch("*mud*", material) || GlobMatch("*snow*", material)) return 0.58F;
    return 0.80F - 0.12F * wet;
}

// A mark's colour and its opacity at full skid. The strips are alpha-blended over the ground, so a near-black one darkens
// what is under it in any light: rubber dark on hard ground, a fainter brown rut a little wider than the tyre on soft.
struct Style {
    std::array<float, 3> colour;
    float opacity;
    float widthScale;
};

inline std::optional<Style> StyleOf(Surface surface)
{
    switch (surface) {
    case Surface::kHard: return Style{{0.02F, 0.02F, 0.02F}, 0.8F, 1.0F};
    case Surface::kSoft: return Style{{0.07F, 0.05F, 0.03F}, 0.8F, 1.15F};
    case Surface::kWater: return std::nullopt;
    }
    return std::nullopt;
}

// How dark a lane marks at `intensity` (its skid, 0..1): a tyre that only rolls leaves its print on soft ground and nothing
// on hard; a tank's track prints soft ground deeper and scuffs hard. 0 on water.
inline float MarkAlpha(Surface surface, float intensity, bool tracked)
{
    const auto style = StyleOf(surface);
    if (!style) return 0.0F;
    const float rolling = surface == Surface::kSoft ? (tracked ? 0.7F : 0.5F) : (tracked ? 0.3F : 0.0F);
    return std::max(rolling, intensity * style->opacity);
}

// The strips a vehicle leaves, each from a group of its physics wheels (indices into Config::wheels): one per drawn
// wheel (a two-wheeler's pair either side of its wheel is one), or, for a tracked vehicle, one per tread (its hidden
// road wheels in a row: the same lateral place). `width` is the mark's, game units: the catalog's `skid.width`, else
// the widest tyre of the group.
struct Lane {
    std::vector<std::size_t> wheels;
    float width = 0;
};

// `x`: each physics wheel's place right of the centre line (chassis frame, any unit, the same as `trackTolerance`).
inline std::vector<Lane> Lanes(const Config& c, const std::vector<float>& x, float trackTolerance)
{
    std::vector<Lane> lanes;
    const bool tracked = !c.tracks.empty();
    std::vector<std::size_t> anchor;
    for (std::size_t i = 0; i < c.wheels.size() && i < x.size(); ++i) {
        std::size_t lane = 0;
        for (; lane < lanes.size(); ++lane) {
            const auto first = anchor[lane];
            if (tracked ? std::abs(x[first] - x[i]) <= trackTolerance : c.wheels[first].node == c.wheels[i].node) break;
        }
        if (lane == lanes.size()) {
            lanes.emplace_back();
            anchor.push_back(i);
        }
        lanes[lane].wheels.push_back(i);
        lanes[lane].width = std::max(lanes[lane].width, c.wheels[i].width * kHavokToGame);
    }
    if (c.skidMarkWidth)
        for (auto& lane : lanes) lane.width = *c.skidMarkWidth;
    return lanes;
}

// Whether a vehicle leaves marks: not a boat or a hover car (their wheels only carry the Havok vehicle), not one whose
// catalog says `skid.marks: false`.
inline bool Marks(const Config& c) { return c.skidMarks && !c.boat && !c.hover; }

// The point under the wheel's centre on the surface its cast or ray met (Havok's contact point and normal), `lift` off
// it along the normal. The linear-cast wheel's cylinder can touch at its front or side edge, a ray under the centre:
// the plane through either contact gives the same mark line. A contact facing across the suspension (a wall) is taken
// as it is.
inline Vec3 GroundUnder(Vec3 centre, Vec3 down, Vec3 contact, Vec3 normal, float lift)
{
    const float facing = Dot(down, normal);
    if (std::abs(facing) < 0.25F) return contact + normal * lift;
    return centre + down * (Dot(contact - centre, normal) / facing) + normal * lift;
}

// A mark is laid this far above the ground (game units): clear of it at any view distance, low enough not to float.
inline constexpr float kLift = 4.0F;
// Points are laid at most this far apart along a strip (game units): a strip runs straight between them over the ground.
inline constexpr float kSpacing = 30.0F;
// A wheel that moves further than this between two frames (a teleport, a reset) starts a new strip.
inline constexpr float kJump = 600.0F;

struct StripPoint {
    Vec3 at, normal;
    std::array<float, 3> colour;
    // Its share of the mark (MarkAlpha), 0..1.
    float alpha = 0;
    // A foam point (WakeRules.h) moves on at `drift` (game units/s) from where it was laid at `laid` (the marks' clock,
    // seconds); a tyre mark's stays.
    Vec3 drift;
    double laid = 0;
};

// Whether the wheel at `at` lays its next point after `last`.
inline bool NextPoint(Vec3 last, Vec3 at, float spacing = kSpacing) { return (at - last).Length() >= spacing; }

// Marks stay full for kLifetime - kFadeSeconds, then fade out; the ring recycles the oldest before that once full.
inline constexpr float kLifetime = 90.0F, kFadeSeconds = 20.0F;
// A fading chunk is rebuilt at each of these steps, not every frame.
inline constexpr int kFadeSteps = 10;

inline float Fade(float age)
{
    return std::clamp((kLifetime - age) / kFadeSeconds, 0.0F, 1.0F);
}

// The fade a chunk of `age` is drawn at: its step's (1 down to 1 / kFadeSteps), 0 once gone.
inline float SteppedFade(float age)
{
    const float fade = Fade(age);
    return fade <= 0.0F ? 0.0F : std::ceil(fade * kFadeSteps) / kFadeSteps;
}

// Every vehicle's marks are a fixed ring of chunks, each up to kChunkPoints points of one strip; a strip runs on into
// the next chunk from its last point. The next chunk is a new one while fewer than `capacity` exist, then the oldest.
inline constexpr std::size_t kChunkPoints = 17;
inline constexpr std::size_t kChunks = 96;
// Vehicles whose marks are kept; a fifth's take the place of the one driven longest ago.
inline constexpr std::size_t kVehicles = 4;

struct Ring {
    std::size_t capacity = kChunks, used = 0, next = 0;
    std::size_t Take()
    {
        if (used < capacity) return used++;
        const auto slot = next;
        next = (next + 1) % capacity;
        return slot;
    }
};

// The strips' vertex format: vanilla OilTrapPuddle01's (a flat alpha-blended effect mesh on the ground; the template
// mesh Meshes\B21_Vehicles\TyreMark.nif carries the same): half-float position and bitangent X, half UV, normal and
// tangent as bytes with the bitangent's Y and Z, a byte colour. 24 bytes: size 6 dwords, UV at dword 2, normal 3,
// tangent 4, colour 5; flags vertex | UV | normal | tangent | colours.
inline constexpr std::uint64_t kVertexDesc = 0x3B00005430206ULL;
inline constexpr std::size_t kStride = 24;
// The tread texture repeats every this many tyre widths along a strip.
inline constexpr float kTileWidths = 2.0F;

inline std::uint16_t Half(float value)
{
    const auto bits = std::bit_cast<std::uint32_t>(value);
    const std::uint32_t sign = (bits >> 16) & 0x8000U;
    const std::int32_t exponent = static_cast<std::int32_t>((bits >> 23) & 0xFF) - 127 + 15;
    std::uint32_t mantissa = bits & 0x7F'FFFFU;
    if (((bits >> 23) & 0xFF) == 0xFF) return static_cast<std::uint16_t>(sign | 0x7C00U | (mantissa ? 0x200U : 0U));
    if (exponent >= 31) return static_cast<std::uint16_t>(sign | 0x7C00U);
    if (exponent <= 0) {
        if (exponent < -10) return static_cast<std::uint16_t>(sign);
        mantissa |= 0x80'0000U;
        const auto shift = static_cast<std::uint32_t>(14 - exponent);
        auto half = mantissa >> shift;
        if ((mantissa >> (shift - 1)) & 1U) ++half;
        return static_cast<std::uint16_t>(sign | half);
    }
    auto half = static_cast<std::uint32_t>(exponent << 10) | (mantissa >> 13);
    // Round to nearest; a carry into the exponent is still the right value.
    if (mantissa & 0x1000U) ++half;
    return static_cast<std::uint16_t>(sign | half);
}

inline float FromHalf(std::uint16_t half)
{
    const std::uint32_t sign = (half & 0x8000U) << 16;
    const std::uint32_t exponent = (half >> 10) & 0x1FU, mantissa = half & 0x3FFU;
    if (exponent == 0) return (sign ? -1.0F : 1.0F) * std::ldexp(static_cast<float>(mantissa), -24);
    if (exponent == 31) return std::bit_cast<float>(sign | 0x7F80'0000U | (mantissa << 13));
    return std::bit_cast<float>(sign | ((exponent - 15 + 127) << 23) | (mantissa << 13));
}

// A unit component as Bethesda stores it in a byte: -1..1 over 0..255.
inline std::uint8_t UnitByte(float value) { return static_cast<std::uint8_t>(std::lround((std::clamp(value, -1.0F, 1.0F) + 1.0F) * 127.5F)); }
inline std::uint8_t ColourByte(float value) { return static_cast<std::uint8_t>(std::lround(std::clamp(value, 0.0F, 1.0F) * 255.0F)); }

inline Vec3 Normalized(Vec3 v, Vec3 otherwise)
{
    const float length = v.Length();
    return length > 1e-4F ? v * (1.0F / length) : otherwise;
}

struct Strip {
    std::vector<std::byte> vertices;
    std::uint32_t triangles = 0;
    // The vertices' bounding sphere, relative to the origin.
    Vec3 centre;
    float radius = 0;
    // The texture's V where the strip ends (the next chunk of the strip starts there).
    float vEnd = 0;
};

// A strip of `width` through `points`: two vertices per point (its left and right edge across the way the strip runs
// there, in the ground plane), relative to `origin`, each point's alpha scaled by `fade`. Quad i is the vertices 2i to
// 2i + 3, as the shared index buffer (QuadIndices) has them. U runs across the tyre, V along it from `vStart`.
inline Strip StripVertices(const std::vector<StripPoint>& points, Vec3 origin, float width, float vStart, float fade)
{
    Strip out;
    out.vEnd = vStart;
    if (points.size() < 2 || width <= 0) return out;
    const auto n = points.size();
    out.vertices.resize(n * 2 * kStride);
    out.triangles = static_cast<std::uint32_t>((n - 1) * 2);
    Vec3 lo{1e30F, 1e30F, 1e30F}, hi{-1e30F, -1e30F, -1e30F};
    std::vector<Vec3> local(n * 2);
    float v = vStart;
    Vec3 lastWay = Normalized(points[1].at - points[0].at, kForward);
    for (std::size_t i = 0; i < n; ++i) {
        const auto& p = points[i];
        if (i > 0) v += (p.at - points[i - 1].at).Length() / (width * kTileWidths);
        const Vec3 normal = Normalized(p.normal, kUp);
        // The way the strip runs at this point: from the point before to the one after, in the ground plane.
        Vec3 way = points[std::min(i + 1, n - 1)].at - points[i > 0 ? i - 1 : 0].at;
        way = Normalized(way - normal * Dot(way, normal), lastWay);
        lastWay = way;
        const Vec3 right = Normalized(Cross(way, normal), kRight);
        const std::array<Vec3, 2> edges{p.at - right * (width * 0.5F) - origin, p.at + right * (width * 0.5F) - origin};
        for (std::size_t side = 0; side < 2; ++side) {
            const Vec3 at = edges[side];
            local[i * 2 + side] = at;
            lo = {std::min(lo.x, at.x), std::min(lo.y, at.y), std::min(lo.z, at.z)};
            hi = {std::max(hi.x, at.x), std::max(hi.y, at.y), std::max(hi.z, at.z)};
            auto* vertex = out.vertices.data() + (i * 2 + side) * kStride;
            const std::array<std::uint16_t, 6> halves{Half(at.x), Half(at.y), Half(at.z), Half(right.x), Half(side ? 1.0F : 0.0F), Half(v)};
            std::memcpy(vertex, halves.data(), 8);
            std::memcpy(vertex + 8, halves.data() + 4, 4);
            // Bethesda's tangent is the way V grows, its bitangent the way U grows.
            const std::array<std::uint8_t, 12> bytes{UnitByte(normal.x), UnitByte(normal.y), UnitByte(normal.z), UnitByte(right.y), UnitByte(way.x),
                UnitByte(way.y), UnitByte(way.z), UnitByte(right.z), ColourByte(p.colour[0]), ColourByte(p.colour[1]), ColourByte(p.colour[2]),
                ColourByte(p.alpha * fade)};
            std::memcpy(vertex + 12, bytes.data(), 12);
        }
    }
    out.vEnd = v;
    out.centre = (lo + hi) * 0.5F;
    for (const auto& at : local) out.radius = std::max(out.radius, (at - out.centre).Length());
    return out;
}

// The shared index buffer: two triangles per quad, up to kChunkPoints - 1 quads, wound counter-clockwise seen from above.
inline std::vector<std::uint16_t> QuadIndices()
{
    std::vector<std::uint16_t> indices;
    for (std::uint16_t q = 0; q + 1 < kChunkPoints; ++q) {
        const auto a = static_cast<std::uint16_t>(q * 2);
        for (const std::uint16_t i : {a, std::uint16_t(a + 1), std::uint16_t(a + 3), a, std::uint16_t(a + 3), std::uint16_t(a + 2)}) indices.push_back(i);
    }
    return indices;
}

// The squeal loop's static attenuation (hundredths of a dB): 18 dB down at the slightest skid, full at a full one.
inline std::uint16_t SquealAttenuation(float intensity)
{
    return static_cast<std::uint16_t>(std::lround((1.0F - std::clamp(intensity, 0.0F, 1.0F)) * 18.0F * 100.0F));
}
// Its pitch: a hard skid squeals higher.
inline float SquealPitch(float intensity) { return 1.0F + 0.35F * std::clamp(intensity, 0.0F, 1.0F); }
// Below this a skid is silent and throws no dirt.
inline constexpr float kAudible = 0.1F;
// The squeal plays on this long after the last skid: a wheel that hops crosses kAudible many times a second, and a loop
// started again each time hammers.
inline constexpr float kSquealSeconds = 0.4F;
// Seconds between the dirt one skidding wheel throws on soft ground.
inline constexpr float kDirtSeconds = 0.25F;
}
