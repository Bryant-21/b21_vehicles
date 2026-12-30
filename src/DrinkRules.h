#pragma once

#include "RiderRules.h"

// Drunk driving ([Vehicles] bDrunkDriving): the player's steering goes through a slow, loose hand and wanders, more with
// every drink still in effect. Only the control input changes, so every kind of vehicle takes it alike.
namespace vehicles::drink {
// The tuning: everything grows evenly up to kDrunkest drinks.
inline constexpr int kDrunkest = 6;
// The drift, as a share of the full steering input. Above its full-lock speed Havok gives a car less lock the faster it
// goes, so a share strays about as far across the road at any speed: some 0.6 m at one drink, 3 to 4 m at the cap.
inline constexpr float kDriftMost = 0.3F;
// Two waves out of step, so the drift does not repeat itself and leans to neither side for long.
inline constexpr float kDriftSeconds = 7.3F, kDriftSecondsShort = 4.1F, kDriftShortShare = 0.3F;
// The hands, almost sober and at their worst: slower to answer, and past the mark before they settle.
inline constexpr Spring kHandsFirst{16.0F, 1.0F}, kHandsWorst{5.0F, 0.45F};
// The drift comes in over these speeds. Below them a tracked vehicle turns on the spot for any steering at all, and one
// left alone has to stay where it is.
inline constexpr float kDriftFromKmh = 5.0F, kDriftFullKmh = 20.0F;
// From sober to the worst, or back.
inline constexpr float kSoberingSeconds = 6.0F;

inline float Drunkenness(int drinks) { return static_cast<float>(std::clamp(drinks, 0, kDrunkest)) / kDrunkest; }

struct Hands {
    float drunk = 0;  // eased, 0..1
    double clock = 0;
    float at = 0, rate = 0;

    // The steering the vehicle gets for the player's own `asked` (-1..1); exactly that when sober.
    float Step(float asked, float drunkenness, float speedKmh, float dt)
    {
        if (drunk <= 0) *this = {.at = asked};
        drunk = Approach(drunk, drunkenness, dt / kSoberingSeconds);
        if (drunk <= 0) return asked;
        clock += dt;
        // At rest with the wheel let go, neither the hands' swing nor the drift may turn it.
        if (asked == 0 && speedKmh < kDriftFromKmh) return at = rate = 0;
        SpringOver(at, rate, asked, {std::lerp(kHandsFirst.omega, kHandsWorst.omega, drunk), std::lerp(kHandsFirst.zeta, kHandsWorst.zeta, drunk)}, dt);
        const auto wave = [&](float seconds) { return static_cast<float>(std::sin(clock * 2.0 * std::numbers::pi / seconds)); };
        const float drift = std::lerp(wave(kDriftSeconds), wave(kDriftSecondsShort), kDriftShortShare) * kDriftMost * drunk *
                            std::clamp((speedKmh - kDriftFromKmh) / (kDriftFullKmh - kDriftFromKmh), 0.0F, 1.0F);
        return std::clamp(at + drift, -1.0F, 1.0F);
    }
};

// A new drink dispels the last one's effect and starts it again, so the effects on the player tell that alcohol is
// working and for how long, never how many drinks it took. The drinks are counted as they are taken instead, each for its
// own effect's length, and none outlasts the effect itself: that is what waiting, sleeping and cures cut short.
struct Tally {
    // The effect of a drink just taken may not be on the player yet.
    static constexpr double kTakesHoldSeconds = 2.0;
    struct Drink {
        double taken, until;
    };
    std::vector<Drink> drinks;

    void Take(double now, float seconds) { drinks.push_back({now, now + seconds}); }

    // The drinks working at `now`, the alcohol on the player lasting `left` more seconds (0 with none). Alcohol nobody
    // counted, as after a load, is one drink.
    int Count(double now, float left)
    {
        for (auto& d : drinks)
            if (now - d.taken > kTakesHoldSeconds) d.until = std::min(d.until, now + left);
        std::erase_if(drinks, [&](const Drink& d) { return d.until <= now; });
        return std::max(static_cast<int>(drinks.size()), left > 0 ? 1 : 0);
    }
};
}
