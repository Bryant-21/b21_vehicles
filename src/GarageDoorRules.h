#pragma once

#include "VehicleRules.h"

#include <cstddef>

// The doors and the terminal of the workshop garages (tools/make_workshop.py `garage`, whose measures these are). A garage door is five panels
// that run up the doorway, round a bend and level under the roof; the side door swings. The single garage's; the large one's are `scale`
// times them. In the garage's frame, its front +Y.
namespace vehicles::garagedoor {

inline constexpr std::size_t kPanels = 5;
inline constexpr float kPanel = 51.5F, kBend = 251.0F, kRadius = 16.2F, kArc = kRadius * kPi / 2.0F;
// How far along its way an open door has gone: its lowest panel hangs level too.
inline constexpr float kOpenLift = kBend + kArc + 8.0F, kSeconds = 2.0F;
inline constexpr float kHalfDoorway = 176.0F;

struct Doorway {
    float x = 0, y = 0, scale = 1;
};
inline std::vector<Doorway> DoorwaysOf(std::uint32_t kind)
{
    if (kind == kSingleGarage) return {{0, 494.9F, 1}};
    if (kind == kLargeGarage) return {{-320, 618.75F, 1.25F}, {320, 621.75F, 1.25F}};
    return {};
}

// Where a panel stands whose foot is `along` the door's way: how far into the garage, how high, and its top's lean inwards.
struct Pose {
    float into, up, tilt;
};
inline Pose PanelAt(float along)
{
    const auto on = [](float s) -> std::pair<float, float> {
        if (s <= kBend) return {0.0F, s};
        if (s >= kBend + kArc) return {kRadius + s - kBend - kArc, kBend + kRadius};
        const float angle = (s - kBend) / kRadius;
        return {kRadius * (1.0F - std::cos(angle)), kBend + kRadius * std::sin(angle)};
    };
    const auto [into, up] = on(along);
    const auto [topInto, topUp] = on(along + kPanel);
    return {into, up, std::atan2(topInto - into, topUp - up)};
}

// The walk-in door, its leaf in its own node's frame, hung from x 0, and how far it swings out.
inline constexpr float kSideDoorDeg = 100.0F, kSideSeconds = 0.8F;
inline Box SideLeaf(float scale) { return {Vec3{0, -11, -84} * scale, Vec3{96, 5, 84} * scale}; }

// The terminal inside, beside the side door: its middle's foot, and its bounds round that.
inline Vec3 TerminalAt(std::uint32_t kind) { return kind == kLargeGarage ? Vec3{594, 330, 19} : Vec3{214, 240, 19}; }
inline constexpr Box kTerminalBox{{-27, -54, 0}, {27, 54, 168}};
inline bool Inside(std::uint32_t kind, Vec3 at)
{
    const Vec3 half = kind == kLargeGarage ? Vec3{640, 640, 0} : Vec3{256, 512, 0};
    return std::abs(at.x) < half.x && std::abs(at.y) < half.y;
}

// Where the player looks to open a garage door by hand: the doorway, its posts and its beam, as an open door hangs under the roof. Round
// the doorway's middle.
inline Box DoorFront(const Doorway& door) { return {Vec3{-kHalfDoorway - 50, -20, 0} * door.scale, Vec3{kHalfDoorway + 50, 20, kBend + 40} * door.scale}; }

// Whether the door opens for someone at `at`: near it on foot, from further off at a wheel, as it takes kSeconds.
inline bool OpensFor(const Doorway& door, Vec3 at, bool riding)
{
    const float reach = riding ? 900.0F : 300.0F, beside = riding ? 120.0F : 60.0F;
    return std::abs(at.x - door.x) < kHalfDoorway * door.scale + beside && std::abs(at.y - door.y) < reach && at.z > -150.0F && at.z < kBend * door.scale;
}

// Whether a vehicle stands under the door, which must not come down on it.
inline bool Blocked(const Doorway& door, const Box& vehicle, Vec3 at, float heading)
{
    const float half = kHalfDoorway * door.scale, thick = 7.0F * door.scale;
    return FootprintsOverlap(vehicle, at, heading, {{-half, -thick, 0}, {half, thick, 0}}, {door.x, door.y, 0}, 0.0F, 4.0F);
}

}
