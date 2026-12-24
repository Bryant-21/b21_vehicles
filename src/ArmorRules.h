#pragma once

#include "PenetrationRules.h"
#include "RiderRules.h"

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

// An armor model's plates and where a shot meets them (Armor.cpp reads them from the NIF). Pure geometry, game units.
namespace vehicles::ballistics {

// A place in the world or in a parent: rotation, scale, then offset, as the engine's transforms.
struct Frame {
    Basis turn;
    Vec3 at;
    float scale = 1.0F;
    Vec3 Apply(Vec3 v) const { return at + turn.Apply(v * scale); }
    Vec3 Inverse(Vec3 v) const { return turn.ApplyInverse(v - at) * (1.0F / scale); }
};
inline Frame Within(const Frame& parent, const Frame& child) { return {Compose(parent.turn, child.turn), parent.Apply(child.at), parent.scale * child.scale}; }
inline Frame Invert(const Frame& f)
{
    const Basis back{{f.turn.c0.x, f.turn.c1.x, f.turn.c2.x}, {f.turn.c0.y, f.turn.c1.y, f.turn.c2.y}, {f.turn.c0.z, f.turn.c1.z, f.turn.c2.z}};
    return {back, back.Apply(f.at) * (-1.0F / f.scale), 1.0F / f.scale};
}

struct Triangle {
    Vec3 a, b, c;
};

struct Armor {
    std::string name;
    // Thickness times strength.
    float mm = 0;
    // The model's node it moves with; empty: the vehicle.
    std::string node;
    // In the vehicle's own frame, as the model stands at rest.
    std::vector<Triangle> triangles;
};

struct Meeting {
    std::size_t plate;
    float along;     // 0 at `from` .. 1 at `to`
    float angleDeg;  // off the plate's normal
    Vec3 at, normal; // the normal faces the shot
};

// The first plate the line from -> to meets, `frames[i]` where plate i is now. Both faces of a plate stop a shot.
inline std::optional<Meeting> FirstPlate(std::span<const Armor> plates, std::span<const Frame> frames, Vec3 from, Vec3 to)
{
    std::optional<Meeting> first;
    for (std::size_t i = 0; i < plates.size() && i < frames.size(); ++i) {
        const Vec3 start = frames[i].Inverse(from), way = frames[i].Inverse(to) - start;
        const float length = way.Length();
        if (!(length > 0)) continue;
        for (const auto& t : plates[i].triangles) {
            const Vec3 ab = t.b - t.a, ac = t.c - t.a, across = Cross(way, ac);
            const float det = Dot(ab, across);
            if (det == 0) continue;
            const Vec3 off = start - t.a, up = Cross(off, ab);
            const float u = Dot(off, across) / det, v = Dot(way, up) / det, along = Dot(ac, up) / det;
            // Slack, so a shot at the seam of two triangles does not slip between them.
            constexpr float kSeam = 1e-4F;
            if (!(u >= -kSeam) || !(v >= -kSeam) || !(u + v <= 1 + kSeam) || !(along >= 0) || !(along <= 1) || (first && along >= first->along)) continue;
            Vec3 normal = Cross(ab, ac);
            const float size = normal.Length();
            if (!(size > 0)) continue;
            normal = normal * (1.0F / size);
            float cosine = Dot(normal, way) / length;
            if (cosine > 0) normal = normal * -1.0F;
            else cosine = -cosine;
            first = Meeting{i, along, std::acos(std::clamp(cosine, 0.0F, 1.0F)) * kDegrees, from + (to - from) * along, frames[i].turn.Apply(normal)};
        }
    }
    return first;
}

// A shot's way (unit) off a plate whose `normal` faces it: it leaves flatter than it came, half as steep.
inline Vec3 Deflected(Vec3 way, Vec3 normal)
{
    const Vec3 out = way - normal * (1.5F * Dot(way, normal));
    return out * (1.0F / out.Length());
}
// What a shell keeps of its speed and damage off a plate.
inline constexpr float kDeflectedSpeed = 0.6F, kDeflectedDamage = 0.5F;

// A position as a NIF's vertex holds it, half precision.
inline float FromHalf(std::uint16_t h)
{
    const int exponent = h >> 10 & 31;
    const float mantissa = static_cast<float>(h & 1023);
    const float size = exponent ? std::ldexp(1.0F + mantissa / 1024.0F, exponent - 15) : std::ldexp(mantissa / 1024.0F, -14);
    return h & 0x8000 ? -size : size;
}
}
