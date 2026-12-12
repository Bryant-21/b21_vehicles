#pragma once

#include "VehicleRules.h"

namespace vehicles {

inline Vec3 ToVec(const RE::NiPoint3& p) { return {p.x, p.y, p.z}; }
inline RE::NiPoint3 ToNi(Vec3 v) { return {v.x, v.y, v.z}; }

// FO4 applies NiMatrix3 transposed against CommonLib's operator* (renders world = transpose(entry) * local), so
// these work on the real column-vector basis: real[r][c] = entry[c][r].
inline Basis FromNi(const RE::NiMatrix3& m) { return {{m[0].x, m[0].y, m[0].z}, {m[1].x, m[1].y, m[1].z}, {m[2].x, m[2].y, m[2].z}}; }
inline RE::NiMatrix3 ToNi(const Basis& b)
{
    RE::NiMatrix3 m;
    m[0] = {b.c0.x, b.c0.y, b.c0.z, 0};
    m[1] = {b.c1.x, b.c1.y, b.c1.z, 0};
    m[2] = {b.c2.x, b.c2.y, b.c2.z, 0};
    return m;
}

}
