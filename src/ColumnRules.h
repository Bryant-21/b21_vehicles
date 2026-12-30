#pragma once

#include "NpcDriveRules.h"

#include <algorithm>
#include <cstddef>
#include <limits>
#include <optional>
#include <utility>
#include <vector>

// Raiders who come along a road in a column (RaiderColumn.inl): the line they drive, whom they leave alone and when they
// stop doing so. Game units, seconds.
namespace vehicles::column {

// How far along the line a driver steers for: FollowAim allows 36 km/h at this distance, and less nearer.
inline constexpr float kLookAhead = 900.0F;
// The most the road may be over or under the line. A bridge's deck loads after the land, and the river bed below is no road.
inline constexpr float kRoadReach = 60.0F;
// The road is there this far ahead of the first, looked at in these steps, before anyone is placed on it.
inline constexpr float kRoadAhead = 1500.0F, kRoadStep = 300.0F;
inline constexpr float kNotice = 3000.0F, kNoticeSneaking = 1000.0F;
// From being called to the change to real vehicles no other gang rides in.
inline constexpr float kCallHolds = 180.0F;
inline constexpr float kBoardSeconds = 10.0F;
inline constexpr int kHeavyFrom = 20;
inline constexpr std::size_t kMostGunners = 2;
// Changing lanes for one left standing in the road: from this far before it, steering for a nearer point, which slows them
// down too.
inline constexpr float kPassFrom = 1200.0F, kPassLookAhead = 450.0F;
// The lanes tried are this far apart, up to as far from the middle of the road as a wheel may be on its verge. The room on
// each side of a vehicle: where there is enough of it, and the least it squeezes through.
inline constexpr float kPassStep = 20.0F, kPassVerge = 480.0F, kPassGap = 40.0F, kPassSqueeze = 15.0F;

struct Line {
    std::vector<Vec3> points;
    // How far along the line each point is, measured level.
    std::vector<float> at;

    void Add(Vec3 point)
    {
        const float step = points.empty() ? 0.0F : npcdrive::Level(point - points.back()).Length();
        if (!points.empty() && step < 1.0F) return;
        at.push_back(points.empty() ? 0.0F : at.back() + step);
        points.push_back(point);
    }

    float Length() const { return points.size() < 2 ? 0.0F : at.back(); }

    struct Place {
        Vec3 at, forward;
    };

    Place At(float along, float right) const
    {
        const auto i = std::clamp<std::size_t>(std::ranges::upper_bound(at, along) - at.begin(), 1, at.size() - 1);
        const Vec3 way = points[i] - points[i - 1], forward = Unit(npcdrive::Level(way));
        const float share = std::clamp((along - at[i - 1]) / (at[i] - at[i - 1]), 0.0F, 1.0F);
        return {points[i - 1] + way * share + Vec3{forward.y, -forward.x, 0} * right, forward};
    }

    // Where on the line `place` is, looked for only round `from`, where it was last: a road can come back close by itself.
    float Along(Vec3 place, float from) const
    {
        const float low = std::clamp(from - 300.0F, 0.0F, Length()), high = std::clamp(from + 1500.0F, 0.0F, Length());
        float best = from, nearest = std::numeric_limits<float>::max();
        for (std::size_t i = 1; i < points.size(); ++i) {
            if (at[i] < low || at[i - 1] > high) continue;
            const Vec3 forward = npcdrive::Level(points[i] - points[i - 1]) * (1.0F / (at[i] - at[i - 1]));
            const float along = std::clamp(at[i - 1] + Dot(npcdrive::Level(place - points[i - 1]), forward), std::max(low, at[i - 1]), std::min(high, at[i]));
            const float off = npcdrive::Level(place - points[i - 1] - forward * (along - at[i - 1])).Length();
            if (off < nearest) nearest = off, best = along;
        }
        return best;
    }
};

// Who rides beside a driver to shoot. Nobody sits astride behind a raider.
inline std::size_t GunnersIn(const Config& config)
{
    const auto seats = std::ranges::count_if(config.seats, [](const Seat& seat) { return seat.gun && !seat.feet && !seat.stand; });
    return std::min(kMostGunners, static_cast<std::size_t>(seats));
}

// Whether one that stands `ahead` is to be passed now. `lengths`: half of both; after that the tail is past it.
inline bool Passing(float ahead, float lengths) { return ahead > -lengths && ahead < kPassFrom; }

// The lane nearest to `right` in which a vehicle of this half width fits past what stands in the road, if any. `open(x)`:
// nothing stands `x` to the right of its middle. The feelers alone turn back too soon for anything wider than a motorcycle.
template <class Open>
std::optional<float> PassLane(float right, float half, Open open)
{
    std::optional<float> best;
    std::optional<float> low;
    for (float x = -kPassVerge; x <= kPassVerge + kPassStep; x += kPassStep) {
        if (x <= kPassVerge && open(x)) {
            if (!low) low = x;
        } else if (low) {
            const float from = *std::exchange(low, {}) + half, to = x - kPassStep - half;
            if (to - from < 2.0F * kPassSqueeze) continue;
            const float lane = to - from < 2.0F * kPassGap ? 0.5F * (from + to) : std::clamp(right, from + kPassGap, to - kPassGap);
            if (!best || std::abs(lane - right) < std::abs(*best - right)) best = lane;
        }
    }
    return best;
}

// A player in plain sight.
inline bool Noticed(float distance, bool sneaking) { return distance < (sneaking ? kNoticeSneaking : kNotice); }

enum class Next { kDrivesOn, kFights, kLeaves };

// `roused`: they noticed the player or were hit by them. `lost`: one lost its driver, which they blame on a player who is near
// enough (`nearest`: to the closest of them). One that is stuck gives nobody a reason to fight as long as the player does not
// see them go. Stuck behind one lost before (`blocked`), they do not fight a player out of their notice, but wait until
// nobody looks.
inline Next NextFor(bool roused, bool lost, bool stuck, bool blocked, bool seen, float nearest, bool sneaking)
{
    if (roused || ((lost || (stuck && blocked)) && Noticed(nearest, sneaking))) return Next::kFights;
    if (!stuck || (blocked && seen)) return Next::kDrivesOn;
    return !blocked && (seen || nearest <= kNotice) ? Next::kFights : Next::kLeaves;
}

}
