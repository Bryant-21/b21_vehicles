#pragma once

#include "VehicleRules.h"

// The seated rider's pose: the body tilts with the chassis, the spine leans against the acceleration and the arms
// reach grip points that turn with the steering. Pure math; RiderPose.cpp applies it to the skeleton.
namespace vehicles {

inline Vec3 Cross(Vec3 a, Vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline Vec3 Unit(Vec3 v)
{
    const float length = v.Length();
    return length > 1e-6F ? v * (1.0F / length) : Vec3{};
}
inline Basis Transposed(const Basis& b) { return {{b.c0.x, b.c1.x, b.c2.x}, {b.c0.y, b.c1.y, b.c2.y}, {b.c0.z, b.c1.z, b.c2.z}}; }

// Right-handed turn of `angle` about the unit `axis`.
inline Basis AxisRotation(Vec3 axis, float angle)
{
    const float c = std::cos(angle), s = std::sin(angle);
    const auto turn = [&](Vec3 v) { return v * c + Cross(axis, v) * s + axis * (Dot(axis, v) * (1.0F - c)); };
    return {turn({1, 0, 0}), turn({0, 1, 0}), turn({0, 0, 1})};
}

// The shortest turn that takes the unit vector `from` onto `to`.
inline Basis ArcRotation(Vec3 from, Vec3 to)
{
    const Vec3 axis = Cross(from, to);
    const float s = axis.Length(), c = Dot(from, to);
    if (s > 1e-6F) return AxisRotation(axis * (1.0F / s), std::atan2(s, c));
    if (c > 0) return {};
    // Opposite: half a turn about anything square to `from`.
    const Vec3 square = Unit(Cross(from, std::abs(from.x) < 0.9F ? Vec3{1, 0, 0} : Vec3{0, 1, 0}));
    return AxisRotation(square, kPi);
}

// `v` turned by the unit quaternion (`axis` = x, y, z; `w`), as hknpMotion::getAngularVelocity turns the
// motion's own-axes angular velocity into the world's.
inline Vec3 QuatRotate(Vec3 axis, float w, Vec3 v)
{
    const Vec3 t = Cross(axis, v) * 2.0F;
    return v + t * w + Cross(axis, t);
}

struct Placed {
    Basis rotation;
    Vec3 origin;
};

// How the engine stands a seated rider's skeleton: upright at `heading`, and in first person pitched with the look
// (`pitch` radians, down positive).
inline Basis Stood(float heading, float pitch) { return Compose(RotateZ(-heading), RotateX(-pitch)); }

// First person shows arms without a body, so the shoulders go where bent arms reach the wrists from: kChestDrop below
// the middle of the centred grips, and back by what leaves the arms kArmBend of their length to a wrist `palm` short of
// its grip. `gap` is how much further out a grip is than its shoulder. Measuring to the grips themselves hangs the
// elbows low and bends the wrists in.
inline constexpr float kChestDrop = 7.0F, kArmBend = 0.95F;
// The seated first-person camera bone over the player, and how far under it the shoulders go at most (the seated
// first-person skeleton's own 20). kChestDrop under low grips (bars, a tiller) would put them 30-50 under the eye and
// bend the wrists 50-100 degrees.
inline constexpr float kSeatedEye = 91.7F, kShoulderUnderEye = 20.0F;
// The first-person eye the engine gave a rider standing at `rider`, over `seat` instead: as far out sideways, at the seated height.
inline Vec3 EyeOverSeat(Vec3 eye, Vec3 rider, Vec3 seat) { return {eye.x + seat.x - rider.x, eye.y + seat.y - rider.y, seat.z + kSeatedEye}; }
// The engine holds the first-person eye straight over the player however the seat leans. Moved by this (world axes) the
// player has it where a seat whose up is `up` carries the head.
inline Vec3 UnderLeaningEye(Vec3 up) { return (up - kUp) * kSeatedEye; }
// `drop`: how far the chest is under the grips (negative: over them). The palm lies along the arm (the wrist flat);
// added level instead, it leaves the shoulders too near low grips and bends the elbows 35-50 degrees.
inline float ChestBack(float arm, float gap, float palm, float drop = kChestDrop, float share = kArmBend)
{
    const float reach = arm * share + palm;
    return std::sqrt(std::max(0.0F, reach * reach - gap * gap - drop * drop));
}
// The first-person shoulders' midpoint from the player: `under` is kChestDrop under the middle of the grips (the
// steering centred), raised to kShoulderUnderEye under the eye, then ChestBack behind.
inline Vec3 FirstPersonChest(Vec3 under, Vec3 up, Vec3 forward, float arm, float gap, float palm, float share = kArmBend)
{
    // The eye is straight over the origin, whichever way the seat's up leans.
    const float rise = std::max(0.0F, kSeatedEye * up.z - kShoulderUnderEye - Dot(under, up));
    return under + up * rise - forward * ChestBack(arm, gap, palm, kChestDrop - rise, share);
}

struct Reach {
    Vec3 elbow, hand;
};

// A bicycle's crank (rider.pedals) turns with the rear wheel while the rider pedals the way the wheel rolls, ahead or
// in reverse (`pedal` 1 ahead, -1 back, 0 neither), and stays put coasting or braking (a freewheel). `spin` is that
// wheel's spin rate (Havok's: it rises driving forward, where the crank's turn about +X falls), `radius` its radius (m)
// and `metresPerTurn` how far one turn of the crank rolls the bike. Radians, -pi..pi.
inline float CrankTurn(float crank, float spin, float radius, float metresPerTurn, int pedal, float dt)
{
    constexpr float kTurn = 2.0F * std::numbers::pi_v<float>;
    if (float(pedal) * spin <= 0 || metresPerTurn <= 0) return crank;
    return std::remainder(crank - spin * dt * radius * kTurn / metresPerTurn, kTurn);
}

// Where a pedalling rider's ankle goes from the pedal's middle (seated axes: right, forward, up; game units): the ball
// of the foot on the pedal, so the ankle sits behind and above it.
inline constexpr Vec3 kAnkleOverPedal{0, -7, 6};

// Two-bone reach from `shoulder` toward `target` with bones `upper` and `lower` long: the hand stops just short of
// a straight arm (a target out of reach is pulled in along its line) and the elbow bends toward `hint`.
inline Reach TwoBone(Vec3 shoulder, Vec3 target, float upper, float lower, Vec3 hint)
{
    const Vec3 to = target - shoulder;
    const Vec3 along = to.Length() > 1e-3F ? Unit(to) : Vec3{0, 1, 0};
    const float distance = std::clamp(to.Length(), std::abs(upper - lower) + 0.01F, (upper + lower) * 0.99F);
    const float foot = (upper * upper - lower * lower + distance * distance) / (2.0F * distance);
    const float height = std::sqrt(std::max(0.0F, upper * upper - foot * foot));
    return {shoulder + along * foot + Unit(hint - along * Dot(hint, along)) * height, shoulder + along * distance};
}

// The way the tube a hand holds runs, from its index finger to its little finger: the catalog's when it gives
// one, else down the rim of a wheel that turns about `axis` (`hand` is the grip's place from the wheel's centre).
inline Vec3 GripAxis(Vec3 asked, Vec3 axis, Vec3 hand)
{
    if (asked.Length() > 1e-3F) return Unit(asked);
    const Vec3 rim = Unit(Cross(axis, hand - axis * Dot(axis, hand)));
    return rim.z > 0 ? rim * -1.0F : rim;
}

struct Grasp {
    // Unit: from the wrist to the knuckles, along the knuckles from the index finger to the little one, and from
    // the palm into the tube.
    Vec3 forward, across, palm;
};

// A tube may cross the palm this far off square (the cosine of 45 degrees between the hand and the tube): a diagonal
// grip, as on a steering wheel's rim where it runs back toward the driver.
inline constexpr float kGripSkew = 0.707F;
// What a straight wrist is worth against a palm on the side of the tube it is asked to (GraspOf).
inline constexpr float kWristWeight = 2.0F;

// A steering wheel's palm faces its hub: from the grip (`hand`, from the wheel's centre) inward, square to the column.
inline Vec3 RimInward(Vec3 axis, Vec3 hand) { return Unit(axis * Dot(axis, hand) - hand); }
// A steering wheel is held on its rim's outer-rear face: the palm faces the hub and partly away from the driver
// (kRimPalmAway of the column for each of the way in), the fingers round the far side. Square to the hub the hand
// lies over the rim; at 0.6 the fingers still hang inside a flat rim, past 1.6 the fist faces the eye.
inline constexpr float kRimPalmAway = 1.0F;
inline Vec3 RimPalm(Vec3 axis, Vec3 hand, float away = kRimPalmAway) { return Unit(RimInward(axis, hand) + axis * away); }

// A hand closed on a tube that runs along `grip` (unit, index finger to little finger). It carries on along the
// forearm (`line`, unit), which keeps the wrist straight, turned only as far as the tube's skew across the palm
// needs; which side of the tube the palm is on follows from which hand it is (`side` 0 left, 1 right). With a side
// asked for (`toward`), the hand rolls about the tube to where the palm's miss of that side and the wrist's bend cost
// least (-cos of each, the bend's kWristWeight times). Without the wrist term, a forearm nearly along a rim leaves the
// side a near-chance one and the hand spins with the steering.
inline Grasp GraspOf(Vec3 line, Vec3 grip, std::size_t side, Vec3 toward = {})
{
    const float along = std::clamp(Dot(line, grip), -kGripSkew, kGripSkew), square = std::sqrt(1.0F - along * along);
    const float hand = side == 0 ? 1.0F : -1.0F;
    const Vec3 off = line - grip * Dot(line, grip), want = Unit(toward - grip * Dot(toward, grip));
    // The palm is hand x (grip x rest), so it faces `want` with rest = hand x (want x grip).
    const Vec3 rest = Unit(want.Length() < 0.5F ? off : Cross(want, grip) * hand + off * (kWristWeight * square));
    const Vec3 forward = grip * along + rest * square;
    const Vec3 across = Unit(grip - forward * Dot(grip, forward));
    return {forward, across, Cross(across, forward) * hand};
}

// The tube crosses the hand this share of the way from the wrist to the middle knuckle, the line of those bones this
// far off its surface (the palm's skin 0.8 under it and a hollow left inside the curl), and a finger is this thick
// about its own line (units). Nearer, the first bones cannot bend and the fingers hook over at the tips like a claw.
inline constexpr float kPalmAlong = 1.0F, kPalmFlesh = 1.5F, kFingerHalf = 0.6F;
// A steering wheel's rim: the grip's thickness when the catalog gives none (radius, units).
inline constexpr float kRimRadius = 1.2F;
// A finger joint closes this far at most.
inline constexpr float kKnuckleMax = 100.0F * kDegToRad;

// How far each joint of a finger bends for the middle one's degree as a hand closes (knuckle, middle, last).
inline constexpr std::array<float, 3> kCurlShare{0.65F, 1.0F, 0.6F};
// The index finger stays this share as closed as it would go: a relaxed grip's index rides a little open.
inline constexpr float kIndexClose = 0.85F;

// A finger closing round a tube as a hand does: all three joints bend together (kCurlShare) until a bone touches the
// tube, which stops that bone and the ones before it while the joints past it close on. A bone touches when it comes
// nearer the tube than `clear` (the tube's radius and the finger's half thickness) across the palm and `clear` x
// `stretch` along the hand: a tube skewed across the palm is cut long in the finger's plane (`stretch` = 1 / the cosine
// of the skew), or nearer than its joint already is. From its knuckle (`forward`, `palm`: from the tube's centre along
// the hand's forward and into its palm); returns the way each bone points, radians from the hand's forward toward its
// palm. Bending all joints together, not each bone to its tangent, keeps the first bones from staying straight.
inline std::array<float, 3> FingerWrap(float forward, float palm, const std::array<float, 3>& bones, float clear, float stretch = 1.0F)
{
    // Scaled by its half axes the section is the unit circle.
    const float along = clear * stretch;
    // Only the bones from `from` on are tested: those before it are stopped, and a bone already inside the tube (the
    // straight finger through it) would count as touching every step and never let the loop end.
    const auto touching = [&](const std::array<float, 3>& bend, std::size_t from) {
        float x = forward / along, y = palm / clear, angle = 0;
        for (std::size_t i = 0; i < 3; ++i) {
            angle += bend[i];
            const float dx = bones[i] * std::cos(angle) / along, dy = bones[i] * std::sin(angle) / clear;
            const float t = std::clamp(-(x * dx + y * dy) / (dx * dx + dy * dy), 0.0F, 1.0F);
            if (i >= from && std::hypot(x + dx * t, y + dy * t) < std::min(1.0F, std::hypot(x, y)) - 1e-4F) return static_cast<int>(i);
            x += dx, y += dy;
        }
        return -1;
    };
    std::array<float, 3> bend{};
    for (std::size_t free = 0; free < 3;) {
        std::array<float, 3> next = bend;
        for (std::size_t i = free; i < 3; ++i) next[i] = std::min(bend[i] + kCurlShare[i] * kDegToRad, kKnuckleMax);
        if (next == bend) break;
        if (const int hit = touching(next, free); hit >= 0) free = static_cast<std::size_t>(hit) + 1;
        else bend = next;
    }
    return {bend[0], bend[0] + bend[1], bend[0] + bend[1] + bend[2]};
}

// FingerWrap for a finger of a hand closed as `g` on a tube along `tube` (unit, `radius`), its knuckle `knuckle` from a
// point on the tube's line: in the finger's own plane (square to the knuckles) the section is centred where the line
// crosses that plane.
inline std::array<float, 3> FingerRound(const Grasp& g, Vec3 tube, float radius, Vec3 knuckle, const std::array<float, 3>& bones)
{
    const float meets = Dot(tube, g.across), slant = std::max(0.5F, std::abs(meets));
    const Vec3 from = knuckle - tube * (Dot(knuckle, g.across) / (meets < 0 ? -slant : slant));
    return FingerWrap(Dot(from, g.forward), Dot(from, g.palm), bones, radius + kFingerHalf, 1.0F / slant);
}
// How far `turn` rolls about the unit `axis` (radians, right-handed, -pi..pi): what is left of it once the swing that
// takes the axis where it goes is undone.
inline float TwistAbout(const Basis& turn, Vec3 axis)
{
    const Basis twist = Compose(Transposed(ArcRotation(axis, turn.Apply(axis))), turn);
    const Vec3 side = Unit(Cross(axis, std::abs(axis.x) < 0.9F ? Vec3{1, 0, 0} : Vec3{0, 1, 0}));
    const Vec3 turned = twist.Apply(side);
    return std::atan2(Dot(Cross(side, turned), axis), Dot(side, turned));
}
// A roll this near half a turn could be either way round from one frame to the next; it stays at the wrist.
inline constexpr float kTwistMax = 150.0F * kDegToRad;

// The thumb comes round the tube the other way: its last joint goes under the tube beside the index finger, on the
// wrist's side and the far side from the palm, and lies along it past the index finger. From the tube's centre under
// the middle finger (`g` the hand's grasp, `tube` its unit line): square across the palm, 2.5 back along the knuckles.
// It is placed along the tube, not in the hand's axes, because a skewed tube runs nearer the wrist there.
inline Vec3 ThumbAt(const Grasp& g, Vec3 tube, float radius)
{
    const float out = radius + 0.7F;
    const Vec3 centre = tube * Dot(g.across * -2.5F - g.forward * (0.5F * out), tube);
    const Vec3 back = Unit(g.forward - tube * Dot(g.forward, tube));
    return centre + (g.palm * 0.87F - back * 0.5F) * out;
}
// The thumb's last bone bends this much more toward the tube: a relaxed thumb lies nearly straight along it. At 50 its
// tip goes 0.8 into a rim held at ten and two.
inline constexpr float kThumbTip = 10.0F * kDegToRad;

struct Hold {
    Reach reach;
    Grasp grasp;
};

// A hand on a steering wheel's rim points this far up the rim toward twelve at most (the sine; RimLine, HoldRim). At 0.4
// the wrists fold 40-49 degrees over the rim; much more and the hands point up toward twelve.
inline constexpr float kRimUp = 0.5F;
// How much of the forearm's own way a hand on a rim takes on top of RimLine's, and how far out to its own side the
// elbow swings (negative: in, under the shoulder). With neither, the wrists cock back 46-59 degrees on a small wheel.
inline constexpr float kRimForearm = 2.0F, kRimElbowOut = -0.3F;
// How far the steering turns (degrees) before a hand on its rim is held as the forearm comes (HoldGrip without a line,
// palm kRimPalmTurned of the column away) instead of RimLine's way, which bends the wrists past 100 degrees at full
// lock. RimHold eases between the two.
inline constexpr float kRimLetGo = 45.0F, kRimPalmTurned = 0.6F;

// An arm from `shoulder` (bones `upper` and `lower` long, the elbow toward `hint`) closing its hand on the tube
// through `grip` along `tube` (`radius`): the palm goes on the tube, so the wrist stops `palm` short of it along the
// hand and the palm's flesh off it, and the hand follows the forearm, which follows the wrist: the second pass settles
// it within a degree. `side` and `toward` as GraspOf's. With a `line` (unit) the hand is closed as for a forearm along it
// instead, whatever the shoulder does, and the wrist bends to the forearm: a hand fixed on its grip.
inline Hold HoldGrip(Vec3 shoulder, Vec3 grip, float upper, float lower, Vec3 hint, Vec3 tube, std::size_t side, float palm, float radius, Vec3 toward,
    Vec3 line = {})
{
    if (line.Length() > 0.5F) {
        const Grasp grasp = GraspOf(line, tube, side, toward);
        return {TwoBone(shoulder, grip - grasp.forward * palm - grasp.palm * (radius + kPalmFlesh), upper, lower, hint), grasp};
    }
    Hold held{TwoBone(shoulder, grip, upper, lower, hint), {}};
    for (int pass = 0; pass < 2; ++pass) {
        held.grasp = GraspOf(Unit(grip - held.reach.elbow), tube, side, toward);
        held.reach = TwoBone(shoulder, grip - held.grasp.forward * palm - held.grasp.palm * (radius + kPalmFlesh), upper, lower, hint);
    }
    return held;
}

// The way a hand on a steering wheel's rim points from the wrist (HoldGrip's `line`), fixed on the wheel (`hand` the grip
// from its centre): square to RimPalm and across the rim, out over its outer edge, tipped kRimUp up the rim. Fixed on
// the wheel rather than following the forearm, the hand holds still on the rim however the body sways and the wrist
// takes the difference.
inline Vec3 RimLine(Vec3 axis, Vec3 hand)
{
    const Vec3 across = Unit(axis - RimInward(axis, hand) * kRimPalmAway);
    return across * std::sqrt(1.0F - kRimUp * kRimUp) - GripAxis({}, axis, hand) * kRimUp;
}

// A hand on a steering wheel's rim (`hand` from its centre, turned `lock` radians about `axis`): the palm it is closed
// toward and RimLine's way (HoldRim's), in the wheel's turned frame.
struct RimHand {
    Vec3 palm, line;
    float held;  // 1 at rest, 0 from kRimLetGo of lock: how much it is held RimLine's way
};
inline RimHand RimHold(Vec3 axis, Vec3 hand, float lock)
{
    const float free = std::clamp(1.0F - std::abs(lock) / (kRimLetGo * kDegToRad), 0.0F, 1.0F), held = free * free;
    const Basis turn = AxisRotation(axis, lock);
    return {turn.Apply(RimPalm(axis, hand, kRimPalmTurned + (kRimPalmAway - kRimPalmTurned) * held)), turn.Apply(RimLine(axis, hand)), held};
}

// HoldGrip for a hand on a steering wheel's rim (RimHold's palm, line and held): closed for RimLine's way and kRimForearm
// of the forearm's, never further up the rim toward twelve than kRimUp, and wholly as the forearm comes (HoldGrip
// without a line) once the wheel has turned kRimLetGo. The elbow tucks in by as much (kRimElbowOut).
inline Hold HoldRim(Vec3 shoulder, Vec3 grip, float upper, float lower, Vec3 right, Vec3 up, Vec3 tube, std::size_t side, float palm, float radius,
    const RimHand& rim)
{
    const float out = 0.5F + (kRimElbowOut - 0.5F) * rim.held, hand = side == 0 ? 1.0F : -1.0F;
    const Vec3 hint = right * (side == 0 ? -out : out) - up;
    Hold held{TwoBone(shoulder, grip, upper, lower, hint), {}};
    for (int pass = 0; pass < 2; ++pass) {
        const Vec3 forearm = Unit(grip - held.reach.elbow);
        const Vec3 way = Unit(rim.line + forearm * kRimForearm);
        const float rise = -Dot(way, tube);
        const Vec3 kept = rise <= kRimUp ? way : Unit(way + tube * rise) * std::sqrt(1.0F - kRimUp * kRimUp) - tube * kRimUp;
        // Mix the two holds' results, not their lines: mixed lines swing the palm round fast where the forearm runs
        // along the rim.
        const Vec3 forward = Unit(GraspOf(kept, tube, side, rim.palm).forward * rim.held + GraspOf(forearm, tube, side, rim.palm).forward * (1.0F - rim.held));
        const Vec3 across = Unit(tube - forward * Dot(tube, forward));
        held.grasp = {forward, across, Cross(across, forward) * hand};
        held.reach = TwoBone(shoulder, grip - held.grasp.forward * palm - held.grasp.palm * (radius + kPalmFlesh), upper, lower, hint);
    }
    return held;
}

struct Ball {
    Vec3 centre;
    float radius = 0;
};

// The smallest ball round both.
inline Ball Enclosing(Ball a, Ball b)
{
    const Vec3 between = b.centre - a.centre;
    const float distance = between.Length();
    if (distance + b.radius <= a.radius) return a;
    if (distance + a.radius <= b.radius) return b;
    const float radius = (distance + a.radius + b.radius) * 0.5F;
    return {a.centre + between * ((radius - a.radius) / distance), radius};
}

inline constexpr float kLeanMax = 14.0F * kDegToRad;
// A two-wheeler's rider (a negative lean_deg_per_g) hangs into a turn past the bike's own lean, up to this.
inline constexpr float kHangMax = 18.0F * kDegToRad;
inline constexpr float kBodyLeanMax = 35.0F * kDegToRad;

// A two-wheeler's lean (to the right) for the acceleration felt sideways in the seat (m/s^2, to the right): into
// the turn, by the angle that balances it.
inline float BodyLean(float sideways) { return std::clamp(std::atan(sideways / 9.81F), -kBodyLeanMax, kBodyLeanMax); }

// Stopped, a two-wheeler's rider puts the left foot down and the bike rests on it, leaned this far left; under
// kFootDownSpeed (m/s) it goes down, over kFootUpSpeed it comes up. The foot stands kFootOut outside its peg and
// kFootAhead ahead of it, on the ground under the upright bike (its origin's height).
inline constexpr float kStandLean = -6.0F * kDegToRad;
inline constexpr float kFootDownSpeed = 0.6F, kFootUpSpeed = 1.5F, kFootOut = 14.0F, kFootAhead = 6.0F;
inline bool FootDown(bool down, float speed) { return down ? speed < kFootUpSpeed : speed < kFootDownSpeed; }
// The foot travels between peg and ground in kFootSeconds, eased at both ends, lifted up to kFootLift on the way.
// The upper body leans back against the bike's stand lean by kCounterLean of it, staying near upright as the bike
// tips onto the foot.
inline constexpr float kFootSeconds = 0.4F, kFootLift = 8.0F, kCounterLean = 0.8F;
inline float Eased(float share) { return share * share * (3.0F - 2.0F * share); }

// A foot standing flat (FO4's skeleton.nif at rest): the foot bone's +X, from the ankle to the ball of the foot (Toe1),
// kFootPitch below level and its +Z level, to the toes' right; the ankle kAnkleOverGround behind and above the ball on
// the ground. A planted foot's toes turn out kToeOut. Left at the calf's angle, the foot would stand on its toes.
inline constexpr float kFootPitch = 34.3F * kDegToRad, kToeOut = 10.0F * kDegToRad;
inline constexpr Vec3 kAnkleOverGround{0, -8.8F, 6.1F};

struct Planted {
    Vec3 ankle, up;
};
// The peg moves sideways as the bike banks. The ball of the boot must still meet the ground at z = 0.
inline Planted PlantFoot(Vec3 peg, float lean, float e, std::size_t side = 0, float corner = 0)
{
    const Basis leaned = AxisRotation(kForward, lean);
    const float out = side == 0 ? -1.0F : 1.0F;
    const Vec3 stand{peg.x + out * kFootOut, peg.y + kFootAhead, 0};
    const Vec3 reach{leaned.Apply(peg).x + out * 18.0F, peg.y + 34.0F, 0};
    const Vec3 onPeg = peg + kAnkleOverPedal;
    const Vec3 onGround = leaned.ApplyInverse(stand + (reach - stand) * corner + AxisRotation(kUp, -out * kToeOut).Apply(kAnkleOverGround));
    return {onPeg + (onGround - onPeg) * e + kUp * (kFootLift * std::sin(kPi * e)), leaned.ApplyInverse(kUp)};
}

// For a short leg, bring the foot closer along the ground. Clamping along the leg lifts the boot off the ground.
inline Vec3 GroundReach(Vec3 hip, Vec3 ankle, Vec3 up, float length)
{
    const Vec3 offset = ankle - hip;
    const float down = Dot(offset, up);
    if (offset.Length() <= length || std::abs(down) >= length) return ankle;
    return hip + up * down + Unit(offset - up * down) * std::sqrt(length * length - down * down);
}

inline Basis FlatFoot(Vec3 up, Vec3 forward, std::size_t foot = 0, float pitch = kFootPitch)
{
    const Vec3 toes = AxisRotation(up, foot == 0 ? kToeOut : -kToeOut).Apply(Unit(forward - up * Dot(forward, up)));
    const Vec3 along = toes * std::cos(pitch) - up * std::sin(pitch), side = Cross(toes, up);
    return {along, Cross(side, along), side};
}

// `share` (0..1) of `turn`: about its axis, that part of its angle.
inline Basis PartTurn(const Basis& turn, float share)
{
    const Vec3 axis{turn.c1.z - turn.c2.y, turn.c2.x - turn.c0.z, turn.c0.y - turn.c1.x};
    const float s = axis.Length() * 0.5F, c = (turn.c0.x + turn.c1.y + turn.c2.z - 1.0F) * 0.5F;
    // shortcut: a half turn has no axis here and is taken whole; turn in two steps if a foot ever needs one.
    if (s < 1e-6F) return c > 0 ? Basis{} : turn;
    return AxisRotation(axis * (0.5F / s), std::atan2(s, c) * share);
}

struct Lean {
    // Radians: to the rider's right, forward.
    float roll = 0, pitch = 0;
};

struct SeatAcceleration {
    std::optional<Vec3> velocity;
    Vec3 acceleration;
    float previousStepTime = 0;

    Vec3 Sample(Vec3 now, float nextStepTime)
    {
        // Between physics steps a render frame supplies no new acceleration sample.
        if (!velocity || previousStepTime > 0) {
            if (velocity) acceleration = (now - *velocity) * (1.0F / previousStepTime);
            velocity = now;
        }
        previousStepTime = nextStepTime;
        return acceleration;
    }
};

// The spine's lean for the acceleration felt in the seat (m/s^2, chassis axes): away from a turn's centre with a
// positive `degPerG` (a car seat), into the turn with a negative one (a bike); forward under braking either way.
inline Lean LeanFor(Vec3 acceleration, float degPerG)
{
    const float perUnit = degPerG * kDegToRad / 9.81F;
    const float rollMax = degPerG < 0.0F ? kHangMax : kLeanMax;
    return {std::clamp(-acceleration.x * perUnit, -rollMax, rollMax), std::clamp(-acceleration.y * std::abs(perUnit) * 0.6F, -kLeanMax, kLeanMax)};
}

// The rider's upper body rides the seat on damped springs: it lags the acceleration, leans past where it settles and
// comes back, and bounces with the seat. `looseness` (0..1, rider.looseness x [Vehicles] fRiderLooseness) lowers the
// springs' frequency and damping: 0 is held stiff (critically damped, no bounce). A spring rather than a plain lag,
// because the per-frame acceleration carries every wheel contact's kick and a lag passes enough of it to shake the hands.
struct Sway {
    // Radians, as LeanFor's, and their rates.
    Lean lean, rate;
    // Units the body has sunk (negative) or risen along the seat's up, and its rate.
    float bounce = 0, bounceRate = 0;
};
// Units the body sinks for each g the seat rises, at looseness 1, and the most it moves.
inline constexpr float kBouncePerG = 4.0F, kBounceMax = 4.0F;
// The springs are stepped this finely, and a hitch longer than kSwayLongest counts as that long.
inline constexpr float kSwayStep = 1.0F / 240.0F, kSwayLongest = 0.25F;

struct Spring {
    // Radians per second; the damping ratio.
    float omega = 0, zeta = 1;
};
inline Spring LeanSpring(float looseness)
{
    const float l = std::clamp(looseness, 0.0F, 1.0F);
    return {std::lerp(10.0F, 5.0F, l), std::lerp(1.0F, 0.3F, l)};
}
inline Spring BounceSpring(float looseness)
{
    const float l = std::clamp(looseness, 0.0F, 1.0F);
    return {std::lerp(14.0F, 8.0F, l), std::lerp(1.0F, 0.3F, l)};
}

inline constexpr float kAnyRate = std::numeric_limits<float>::infinity();

inline void SpringStep(float& x, float& rate, float target, Spring s, float dt, float maxRate = kAnyRate)
{
    rate = std::clamp(rate + (s.omega * s.omega * (target - x) - 2.0F * s.zeta * s.omega * rate) * dt, -maxRate, maxRate);
    x += rate * dt;
}

// A spring over a frame of `dt` seconds, in kSwayStep pieces.
inline void SpringOver(float& x, float& rate, float target, Spring s, float dt, float maxRate = kAnyRate)
{
    const float total = std::clamp(dt, 0.0F, kSwayLongest);
    const int steps = std::max(1, static_cast<int>(std::ceil(total / kSwayStep)));
    for (int i = 0; i < steps; ++i) SpringStep(x, rate, target, s, total / static_cast<float>(steps), maxRate);
}

// A two-wheeler's lean follows BodyLean on a critically damped spring as quick as a 0.3 s lag (62 % of the way in
// 0.3 s). Through a plain lag the per-frame contact kicks roll the bike 1.9 degrees a frame; the spring, 0.07.
inline constexpr Spring kBodyLeanSpring{7.0F, 1.0F};

// A monowheel's frame hangs at the hub like a pendulum, in the wheel that rolls round it: it stays level on a slope
// (`noseUp`: the z of the chassis' forward), climbs the wheel nose up under power and nose down under braking (`ahead`:
// the acceleration felt, m/s^2). The target is its turn about the chassis' right axis; the spring swings past it.
inline constexpr float kSwingMax = 20.0F * kDegToRad, kSwingSlopeMax = 45.0F * kDegToRad;
inline constexpr Spring kSwingSpring{4.5F, 0.5F};
inline float SwingTarget(float ahead, float noseUp, float degPerG)
{
    return std::clamp(ahead * degPerG * kDegToRad / 9.81F, -kSwingMax, kSwingMax) -
        std::clamp(std::asin(std::clamp(noseUp, -1.0F, 1.0F)), -kSwingSlopeMax, kSwingSlopeMax);
}
inline Vec3 Swung(Vec3 at, Vec3 hub, float swing) { return hub + RotateX(swing).Apply(at - hub); }
// The drive gear in the frame's axes: the wheel's inner teeth go past the frame by the wheel's spin (Havok's, rising
// forward) and the frame's own swing back, and an internal gear turns the same way as its ring.
inline float SwingGear(float wheelSpin, float swing, float ratio) { return -(wheelSpin + swing) * ratio; }

// `felt`: the acceleration felt in the seat (m/s^2, chassis axes), as LeanFor's; `dt` the frame's seconds.
inline Sway StepSway(Sway s, Vec3 felt, float degPerG, float looseness, float dt)
{
    const Lean target = LeanFor(felt, degPerG);
    const float l = std::clamp(looseness, 0.0F, 1.0F);
    const float sink = std::clamp(-felt.z / 9.81F * kBouncePerG * l, -kBounceMax, kBounceMax);
    const Spring lean = LeanSpring(l), bounce = BounceSpring(l);
    SpringOver(s.lean.roll, s.rate.roll, target.roll, lean, dt);
    SpringOver(s.lean.pitch, s.rate.pitch, target.pitch, lean, dt);
    SpringOver(s.bounce, s.bounceRate, sink, bounce, dt);
    return s;
}

// An arm reaches no further than this share of its length: near straight, its elbow swings two units for each unit the
// shoulder moves and the hand turns with the forearm.
inline constexpr float kReachShare = 0.95F;
// The most the body moves toward a wrist out of reach in one of RiderSolve's passes.
inline constexpr float kReachMove = 8.0F;
// Those passes: first person's chest is already put in reach (ChestBack), so two; third person leans from the waist
// as far as the bars need, and the classic motorcycle's bars 55 ahead of its seat take more than two.
inline constexpr int kReachPasses = 2, kLeanPasses = 5;
// How far the shoulder must come toward `wrist` for an arm of `reach` to get there within kReachShare (zero when it can).
inline Vec3 ShortOfReach(Vec3 shoulder, Vec3 wrist, float reach, float share = kReachShare)
{
    const Vec3 to = wrist - shoulder;
    return Unit(to) * std::max(0.0F, to.Length() - reach * share);
}
// One body move for both arms' ShortOfReach moves `a` and `b`: the shortest that brings each shoulder at least its
// own shortfall along its own arm (to first order). Applied one after the other, the second move pulls the first
// shoulder past its grip and the elbows bend unevenly.
inline Vec3 BothReach(Vec3 a, Vec3 b)
{
    const float da = a.Length(), db = b.Length();
    if (da < 1e-4F) return b;
    if (db < 1e-4F) return a;
    const Vec3 ua = a * (1.0F / da), ub = b * (1.0F / db);
    if (Dot(a, ub) >= db) return a;
    if (Dot(b, ua) >= da) return b;
    const float c = Dot(ua, ub), det = 1.0F - c * c;
    if (det < 1e-4F) return da > db ? a : b;
    return ua * ((da - c * db) / det) + ub * ((db - c * da) / det);
}

// The top of the head, hair included, above the HEAD bone along it (FO4's bones run along +X, up the spine):
// basemalehead.nif reaches 8.3 above the bone, hair about 2.5 more.
inline constexpr float kHeadTop = 11.0F;
// What the head keeps under a roof.
inline constexpr float kHeadMargin = 2.0F;
// A rider under a roof ducks in this order: sinks into the seat up to kSeatSink, slouches forward from the waist up to
// kSlouchMax, bows the head up to kNodMax, then sinks the rest. Sinking comes first because canopies and roofs slope
// away from the head, so leaning meets them sooner. Where a floor is specified, the legs adjust after the sink.
inline constexpr float kSeatSink = 12.0F, kSlouchMax = 30.0F * kDegToRad, kNodMax = 20.0F * kDegToRad;

struct Duck {
    // Units down; radians forward from the waist and from the neck.
    float sink = 0, slouch = 0, nod = 0;
};

// How far a forward pitch of `angle` about a pivot lowers a point `along` ahead of it and `above` it.
inline float PitchDrop(float along, float above, float angle) { return above - (above * std::cos(angle) - along * std::sin(angle)); }

// The forward pitch (0..`max`) about a pivot that lowers that point by `drop`; `max` when even that falls short.
inline float PitchFor(float along, float above, float drop, float max)
{
    const float reach = std::sqrt(along * along + above * above);
    if (drop <= 0 || reach < 1e-3F) return 0;
    const float cosine = (above - drop) / reach;
    if (cosine <= -1.0F) return max;
    return std::clamp(std::acos(std::min(cosine, 1.0F)) - std::atan2(along, above), 0.0F, max);
}

// `over`: how far the top of the head is above the roof less kHeadMargin (units; nothing to do when not above).
// `waist*` / `neck*`: the top of the head from the waist and from the neck joint, along the rider's forward and up.
// The three together lower the top of the head by exactly `over`.
inline Duck DuckUnder(float over, float waistAlong, float waistAbove, float neckAlong, float neckAbove)
{
    Duck d;
    if (over <= 0) return d;
    d.sink = std::min(over, kSeatSink);
    float rest = over - d.sink;
    d.slouch = PitchFor(waistAlong, waistAbove, rest, kSlouchMax);
    rest -= PitchDrop(waistAlong, waistAbove, d.slouch);
    // The slouch has carried the neck forward too.
    const float c = std::cos(d.slouch), s = std::sin(d.slouch);
    const float along = neckAlong * c + neckAbove * s, above = neckAbove * c - neckAlong * s;
    d.nod = PitchFor(along, above, rest, kNodMax);
    rest -= PitchDrop(along, above, d.nod);
    if (rest > 0) d.sink += rest;
    return d;
}

inline float Approach(float current, float target, float step) { return current + std::clamp(target - current, -step, step); }

// Eased toward its target at an even rate: `seconds` from centre to full, 0 = at once.
inline float EasedSteer(float current, float target, float dt, float seconds) { return seconds > 0 ? Approach(current, target, dt / seconds) : target; }

// A stick's turn (`steeringPitchDeg` above zero) for the keys eased over kStickSeconds: `right` (-1..1) tilts its top
// to the right about the steering axis, `forward` (-1..1, W) toward the nose about the chassis' left.
inline constexpr float kStickSeconds = 0.2F;
inline Basis StickTurn(const Rider& rider, float right, float forward)
{
    return Compose(AxisRotation({-1, 0, 0}, forward * rider.steeringPitchDeg * kDegToRad),
        AxisRotation(Unit(rider.steeringAxis), right * rider.steeringTurnDeg * kDegToRad));
}

// hknpVehicleDefaultAnalogDriverInput::calcSteeringInput (OG 0x1f96020): the share of full lock Havok steers for
// positionX. Up to slope_change_point_x it rises at initial_slope (fine control round a stick's centre), then steeply
// enough to reach full lock at 1.
inline float SteeringCurve(float input, const Physics& p)
{
    const float u = std::abs(input), knee = (p.slopeChangePointX - p.deadZone) * p.initialSlope;
    if (u < p.deadZone) return 0.0F;
    const float lock = u < p.slopeChangePointX ? (u - p.deadZone) * p.initialSlope
                                               : knee + (1.0F - knee) / (1.0F - p.slopeChangePointX) * (u - p.slopeChangePointX);
    return std::copysign(lock, input);
}

// steer_seconds for the stick, and the least a key takes.
inline constexpr float kStickSteerSeconds = 0.15F;

// The share of full lock steered for, eased toward the keys' or the stick's `target`: never faster than centre to full
// lock in `seconds`, starting and stopping gently (a critically damped spring, which at 3 / seconds peaks near that
// rate from centre to lock by itself). Near enough it lands on the target, as Pivoting needs an exact 0.
inline void StepSteer(float& lock, float& rate, float target, float seconds, float dt)
{
    const float turn = std::max(seconds, kStickSteerSeconds);
    SpringOver(lock, rate, target, {3.0F / turn, 1.0F}, dt, 1.0F / turn);
    // Negated so a NaN lands on the target too instead of staying.
    if (!(std::abs(target - lock) >= 0.005F || std::abs(rate) * turn >= 0.05F)) lock = target, rate = 0;
}

// The positionX SteeringCurve turns into `lock`. The steering is eased as the lock so the wheels turn evenly;
// eased as positionX, the curve's steep end would turn the last 44% of the lock in the last fifth of steer_seconds.
inline float SteeringInputFor(float lock, const Physics& p)
{
    const float v = std::min(std::abs(lock), 1.0F), knee = (p.slopeChangePointX - p.deadZone) * p.initialSlope;
    // shortcut: a catalog curve with no slope or no steep part is passed through; invert it if one ever needs it.
    if (v == 0.0F || p.initialSlope <= 0.0F || p.slopeChangePointX >= 1.0F) return lock;
    const float input = v <= knee ? p.deadZone + v / p.initialSlope
                                  : p.slopeChangePointX + (v - knee) * (1.0F - p.slopeChangePointX) / (1.0F - knee);
    return std::copysign(input, lock);
}

// A rowboat's stroke (rider.oars). Both oars share one cycle, `phase` 0..1: the catch at 0 (blades toward the bow, the
// rower reaching toward the stern), the finish at a half; the drive between has the blades in the water. Each side's
// effort is the throttle plus or minus the rudder (OarEfforts): a right turn pulls the port oar harder and eases the
// starboard one, past zero the other way (backing water: that blade goes in over the other half of the cycle).
// `effort` eases toward the harder side's; the stroke rate, the sweep and the blades' lift grow with it, so at rest
// the oars come square to the hull with their blades on the water.
struct Rowing {
    float phase = 0, effort = 0;
};
// The rudder's share of a side's effort; how fast the effort follows the keys (per second).
inline constexpr float kOarTurnShare = 0.7F, kRowingEase = 1.5F;

// Port, starboard: -1 backing .. 1 pulling ahead.
inline std::array<float, 2> OarEfforts(float throttle, float rudder)
{
    return {std::clamp(throttle + rudder * kOarTurnShare, -1.0F, 1.0F), std::clamp(throttle - rudder * kOarTurnShare, -1.0F, 1.0F)};
}

inline Rowing StepRowing(Rowing r, const std::array<float, 2>& efforts, const float (&strokesPerMin)[2], float dt)
{
    r.effort = Approach(r.effort, std::max(std::abs(efforts[0]), std::abs(efforts[1])), kRowingEase * dt);
    const float perMinute = strokesPerMin[0] + (strokesPerMin[1] - strokesPerMin[0]) * r.effort;
    if (r.effort > 0) r.phase = std::fmod(r.phase + perMinute / 60.0F * dt, 1.0F);
    return r;
}

// Radians: the blade's swing toward the bow, the shaft's tilt down outboard, the blade's turn flat about the shaft.
struct OarAngles {
    float sweep = 0, dip = 0, feather = 0;
};
inline OarAngles OarAt(const Rowing& r, float effort, const Rider::Oars& o)
{
    const float cycle = 2.0F * kPi * r.phase, scale = std::min(r.effort, std::abs(effort));
    const float mid = (o.catchDeg + o.finishDeg) * 0.5F, half = (o.catchDeg - o.finishDeg) * 0.5F;
    // In the water over the drive's half (the recovery's when backing), going in and coming out over a fifth of it.
    const float s = std::sin(cycle) * (effort < 0 ? -1.0F : 1.0F);
    const float t = std::clamp((s + 0.3F) / 0.6F, 0.0F, 1.0F);
    const float wet = 1.0F + (t * t * (3.0F - 2.0F * t) - 1.0F) * scale;
    return {scale * (mid + half * std::cos(cycle)) * kDegToRad, (o.liftDeg + (o.dipDeg - o.liftDeg) * wet) * kDegToRad,
        o.featherDeg * (1.0F - wet) * kDegToRad};
}

// The blade goes into the water this step: the signed stroke's sine (the drive's half wet, the recovery's when
// backing, as OarAt) crossed up through zero.
// The blade's middle, out from the oarlock; the ripple a blade going in makes (AddRipple's size).
inline constexpr float kOarBladeMiddle = 96.0F, kOarRippleSize = 0.012F;
inline bool BladeEnters(float lastPhase, float phase, float effort)
{
    const float way = effort < 0 ? -1.0F : 1.0F;
    return effort != 0 && std::sin(2.0F * kPi * lastPhase) * way < 0 && std::sin(2.0F * kPi * phase) * way >= 0;
}

// The spine's lean toward the stern (the rower faces it): forward reaching at the catch, back at the finish. Radians.
inline float RowingLean(const Rowing& r, const Rider::Oars& o) { return r.effort * o.leanDeg * kDegToRad * std::cos(2.0F * kPi * r.phase); }

// The share of the throttle the oars push with: only while the blades are in (the drive's half, the recovery's when
// backing), as a half sine whose mean over a stroke is 1. Each stroke surges the boat, it glides between, and the hull's
// quadratic drag still holds the catalog's top speed.
inline float RowingPush(const Rowing& r, float throttle)
{
    return kPi * std::max(0.0F, std::sin(2.0F * kPi * r.phase) * (throttle < 0 ? -1.0F : 1.0F));
}

// The oar node's turn (chassis axes) for `side` 0 port, 1 starboard: feathered about the shaft, tilted down outboard,
// swung toward the bow about the oarlock, mirrored across the centre line.
inline Vec3 OarOutboard(std::size_t side) { return {side == 0 ? -1.0F : 1.0F, 0, 0}; }
inline Basis OarTurn(const OarAngles& a, std::size_t side)
{
    const Vec3 out = OarOutboard(side);
    return Compose(AxisRotation(Cross(out, kForward), a.sweep), Compose(AxisRotation(Cross(kUp, out), a.dip), AxisRotation(kRight, a.feather)));
}
// The middle of the hand on the handle, from the oarlock (chassis axes, game units).
inline Vec3 OarHandle(const OarAngles& a, std::size_t side, float handle) { return OarTurn(a, side).Apply(OarOutboard(side) * -handle); }

// A canoe's double-bladed paddle (rider.paddle) on the rowing cycle (Rowing, StepRowing; the sides' efforts OarEfforts):
// the starboard blade goes in at the catch, phase 0, reached toward the bow, and pulls aft until it comes out at about
// 0.35; the port blade does the same from 0.5; between, the paddle swings over with both blades in the air. The swing
// is slowest at the catches and fastest mid-pull. A side backing water puts its blade in over the other side's window,
// where its end sweeps from astern toward the bow; a window both sides want goes to the harder one. Any effort puts a
// blade fully in (from kPaddleDipFrom); a smaller one only shortens the swing.
// The starboard pull's middle; the share of a window's swing past which its blade is fully in; the effort from which it
// is; the windows' mean depth over a stroke.
inline constexpr float kPaddleMid = 0.15F, kPaddleIn = 0.588F, kPaddleDipFrom = 0.25F, kPaddleWetMean = 0.808F;

// How far each window's blade is in (0..1): the starboard pull's window, the port pull's.
inline std::array<float, 2> PaddleWindows(float phase)
{
    const float c = std::cos(2.0F * kPi * (phase - kPaddleMid)) / kPaddleIn;
    const auto in = [](float x) {
        x = std::clamp(x, 0.0F, 1.0F);
        return x * x * (3.0F - 2.0F * x);
    };
    return {in(c), in(-c)};
}

// The blade each window puts in and how hard: + the starboard one, - the port one, 0 none (efforts: port, starboard).
inline std::array<float, 2> PaddleSides(const Rowing& r, const std::array<float, 2>& efforts)
{
    const auto side = [&](float pulling, float backing, float starboard) {
        const float pull = std::max(pulling, 0.0F), back = std::max(-backing, 0.0F);
        return std::min(r.effort, std::max(pull, back)) * (pull >= back ? starboard : -starboard);
    };
    return {side(efforts[1], efforts[0], 1.0F), side(efforts[0], efforts[1], -1.0F)};
}

// The held paddle: its middle (chassis frame), the node's turn (chassis axes), how far each blade is in (port,
// starboard), the rider's shoulders turned with the swing (radians, the starboard one toward the bow) and the spine's
// forward lean, reaching at the catches.
struct PaddleStroke {
    Vec3 middle;
    Basis turn;
    std::array<float, 2> wet{};
    float twist = 0, lean = 0;
};
inline PaddleStroke PaddleAt(const Rowing& r, const std::array<float, 2>& efforts, const Rider::Paddle& p)
{
    const auto windows = PaddleWindows(r.phase);
    const auto sides = PaddleSides(r, efforts);
    PaddleStroke s;
    // + the starboard end down.
    float tilt = 0;
    for (std::size_t w = 0; w < 2; ++w) {
        if (sides[w] == 0) continue;
        tilt += std::copysign(windows[w] * std::min(1.0F, std::abs(sides[w]) / kPaddleDipFrom), sides[w]);
        s.wet[sides[w] > 0 ? 1 : 0] = windows[w];
    }
    // + the starboard end toward the bow; the reach is at both catches.
    const float swing = r.effort * std::cos(2.0F * kPi * r.phase), reach = r.effort * swing * swing;
    s.middle = p.centre + kRight * (p.shift * tilt) + kForward * (p.ahead * reach);
    // Swung about the vertical, tilted about the bow's axis, the blades turned from flat (at rest, as parked) to face
    // fore and aft.
    const float faces = kPi / 2.0F * std::min(1.0F, r.effort / kPaddleDipFrom);
    s.turn = Compose(RotateZ(p.sweepDeg * kDegToRad * swing), Compose(RotateY(p.dipDeg * kDegToRad * tilt), RotateX(faces)));
    s.twist = p.twistDeg * kDegToRad * swing;
    s.lean = p.leanDeg * kDegToRad * reach;
    return s;
}

// A point along the shaft from the middle (+ toward the starboard blade), chassis frame.
inline Vec3 PaddlePoint(const PaddleStroke& s, float along) { return s.middle + s.turn.Apply(kRight * along); }

// The share of the throttle the paddle pushes with: as deep as its blades are, a stroke's mean 1.
inline float PaddlePush(const Rowing& r)
{
    const auto windows = PaddleWindows(r.phase);
    return (windows[0] + windows[1]) / kPaddleWetMean;
}

// Let the bike straighten a few degrees before lifting the boot so small bumps don't pump the knee.
inline float CornerLegReach(float current, float insideLean, float threshold, bool rolling, float dt)
{
    const float trigger = current > 0 ? std::max(0.0F, threshold - 4.0F * kDegToRad) : threshold;
    const bool out = rolling && threshold > 0 && insideLean > trigger;
    return Approach(current, out ? 1.0F : 0.0F, dt / (out ? 0.27F : 0.32F));
}

// Rider stunts ([Vehicles] devRiderStunts). Aloft kHangSeconds, a bike has left a jump rather than skipped over a bump: it
// whips to the steering (Rider::whipDeg, rolling kWhipRoll of the whip's yaw as well) and its landing is taken in the knees,
// a spring kicked down kLandKick units a second that pitches the rider forward kLandPitch radians a unit it is down.
inline constexpr float kHangSeconds = 0.22F, kWhipRoll = 0.75F, kLandKick = 65.0F, kLandPitch = 0.035F;
// The air stand (Rider::airStand) eases in and out over kAirStandSeconds and leans the rider forward kAirStandPitch radians.
inline constexpr float kAirStandSeconds = 0.18F, kAirStandPitch = 0.24F;

// Backing up slower than kBackWalkSpeed (m/s), the rider walks the bike back on both boots, looking back over the
// shoulder by kLookBack radians. `pedal`: Havok's positionY (positive back), `ahead`: its speed along its nose (m/s).
inline constexpr float kBackWalkSpeed = 2.5F, kLookBack = 0.38F;
inline bool WalksBack(float pedal, float ahead) { return pedal > 0.05F && ahead < kFootDownSpeed && ahead > -kBackWalkSpeed; }

// A walking boot's step (WalksBack) from its standing spot: kWalkStride fore and aft, half a cycle after the other boot,
// lifted up to kWalkLift while behind it. The cycle's phase runs at WalkCadence radians a second for the speed (m/s).
inline constexpr float kWalkStride = 11.0F, kWalkLift = 4.5F;
inline float WalkCadence(float speed) { return 3.5F + 3.0F * speed; }
inline Vec3 WalkStep(float phase, std::size_t side)
{
    const float swing = std::sin(phase) * (side == 0 ? 1.0F : -1.0F);
    return {0, swing * kWalkStride, std::max(0.0F, -swing) * kWalkLift};
}

// A hard crash throws the rider off (Rider::crashG; horizontal speeds in km/h, as CrashMeter leaves a fall out): a head-on
// stop, over a third of a speed of kThrowKmh or more gone in one step with the seat decelerating past `crashG`, or the
// chassis on its back (its up's z under kRolledUp) at kRolledKmh or more. `feltAhead`: the seat's acceleration along the
// nose (m/s^2), `upZ` the chassis' up's z.
inline constexpr float kThrowKmh = 45.0F, kThrowKept = 0.65F, kRolledKmh = 25.0F, kRolledUp = -0.45F;
inline bool ThrownOff(float crashG, float lastKmh, float kmh, float feltAhead, float upZ)
{
    if (crashG <= 0.0F) return false;
    const bool headOn = lastKmh >= kThrowKmh && kmh < lastKmh * kThrowKept && feltAhead < -crashG * 9.81F;
    return headOn || (kmh >= kRolledKmh && upZ < kRolledUp);
}
}
