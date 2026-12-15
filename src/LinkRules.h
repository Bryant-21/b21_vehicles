#pragma once

#include "RiderRules.h"

// Suspension links (Config::links) posed from their wheels' travel and steering. Chassis frame, game units. A drawn
// hub only moves straight up and down, so an arm's reach to it changes (to first order when the arm is not level):
// arms stretch along themselves to keep their ends on it.
namespace vehicles {

// A point riding with a wheel's hub at rest `centre`: lifted `travel` and turned `steer` (RotateZ, radians) about the
// wheel's upright.
inline Vec3 OnHub(Vec3 point, Vec3 centre, float travel, float steer = 0)
{
    return centre + RotateZ(steer).Apply(point - centre) + kUp * travel;
}

// A beam on hubs at rest `a` and `b` lifted `liftA` and `liftB`: it rides up their average and rolls to stay on both,
// taking its point `origin` to `Placed::origin`.
inline Placed AxlePose(Vec3 a, Vec3 b, float liftA, float liftB, Vec3 origin)
{
    const Vec3 middle = (a + b) * 0.5F;
    const Basis turn = ArcRotation(Unit(b - a), Unit(b - a + kUp * (liftB - liftA)));
    return {turn, middle + kUp * ((liftA + liftB) * 0.5F) + turn.Apply(origin - middle)};
}

// A part `length` long stretched along its own unit `axis` from its origin so its far end moves `extension`, keeping
// its girth (a spring's coils, an arm's thickness); never squashed flat.
inline Basis Stretch(Vec3 axis, float length, float extension)
{
    const float k = std::max(0.1F, (length + extension) / length) - 1.0F;
    return {Vec3{1, 0, 0} + axis * (axis.x * k), Vec3{0, 1, 0} + axis * (axis.y * k), Vec3{0, 0, 1} + axis * (axis.z * k)};
}

// A stretching lift cylinder's local rotation (its node has its parent's axes at rest) once the arms have turned
// `armAngle` about `hinge`: stretched along its rest line to the new reach, then turned the shortest way onto it, so
// its far end stays on `attach` (a point on the arms at rest) wherever the turn takes that.
inline Basis StretchCylinder(Vec3 pivot, Vec3 attach, Vec3 hinge, float armAngle)
{
    const Vec3 rest = attach - pivot;
    const Vec3 now = hinge + RotateX(armAngle).Apply(attach - hinge) - pivot;
    return Compose(ArcRotation(Unit(rest), Unit(now)), Stretch(Unit(rest), rest.Length(), now.Length() - rest.Length()));
}

// A stretching lift part's local rotation at a lift `position` (0..1): `by` is taken along its line to `to`.
inline Basis StretchSlide(const LiftSlide& slide, float position)
{
    const Vec3 axis = Unit(slide.to);
    return Stretch(axis, slide.to.Length(), Dot(slide.by, axis) * position);
}

// The local rotation that turns a node from its `rest` one by the shortest turn taking its own unit `along` onto `dir`
// (its parent's axes): it then points there.
inline Basis LookAt(const Basis& rest, Vec3 along, Vec3 dir) { return Compose(ArcRotation(rest.Apply(along), Unit(dir)), rest); }

// A turn made in the chassis frame, carried into the own axes of a node whose axes there are `axes`.
inline Basis InAxes(const Basis& axes, const Basis& turn)
{
    return {axes.ApplyInverse(turn.Apply(axes.c0)), axes.ApplyInverse(turn.Apply(axes.c1)), axes.ApplyInverse(turn.Apply(axes.c2))};
}
}
