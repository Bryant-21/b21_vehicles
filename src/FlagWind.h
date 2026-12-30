#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <numbers>

// The air around a vehicle's flag and its riders' hair. The game's own cloth wind blows one speed over the whole cloth, in a
// short loop.
namespace vehicles::flagwind {
struct Vec {
    float x = 0, y = 0, z = 0;
    Vec operator+(const Vec& o) const { return {x + o.x, y + o.y, z + o.z}; }
    Vec operator-(const Vec& o) const { return {x - o.x, y - o.y, z - o.z}; }
    Vec operator*(float s) const { return {x * s, y * s, z * s}; }
    float Dot(const Vec& o) const { return x * o.x + y * o.y + z * o.z; }
};

// How fast the cloth is carried along. Before the solver asks for wind it moves every particle, and where each one was, by
// kHidden of the way its model went, so a particle's own movement shows only the rest.
class Ride {
public:
    static constexpr float kHidden = 0.7F;  // The transfer motion blend of the game's hair, the flags and the mane.

    // Main thread, each frame.
    void Follow(const Vec& place, float delta)
    {
        if (!(delta > 0)) return;
        if (!Followed()) speed = {}, known = false;
        constexpr float kFastest = 2500, kSettle = 0.12F;
        Vec went = known ? (place - last) * (1 / delta) : Vec{};
        // A load or a teleport is no wind.
        if (const float length = std::sqrt(went.Dot(went)); length > kFastest) went = went * (kFastest / length);
        speed = speed + (went - speed) * (1 - std::exp(-delta / kSettle));
        last = place;
        known = true;
        x.store(speed.x, std::memory_order_relaxed);
        y.store(speed.y, std::memory_order_relaxed);
        z.store(speed.z, std::memory_order_relaxed);
        age.store(0, std::memory_order_relaxed);
    }

    // Any thread. Not once nobody has followed it for a moment: the rider got off.
    bool Followed() const { return age.load(std::memory_order_relaxed) <= kStale; }
    Vec Velocity() const
    {
        if (!Followed()) return {};
        return {x.load(std::memory_order_relaxed), y.load(std::memory_order_relaxed), z.load(std::memory_order_relaxed)};
    }
    void Pass(float step) { age.store(age.load(std::memory_order_relaxed) + step, std::memory_order_relaxed); }

private:
    static constexpr float kStale = 0.5F;
    Vec last, speed;
    bool known = false;
    std::atomic<float> x = 0, y = 0, z = 0, age = 2 * kStale;
};

// What the weather gives the game's wind, in units a second.
struct Weather {
    Vec direction;
    float low = 0, high = 0;
};

// Smooth, -1 to 1, and does not repeat.
inline float Noise(double at, std::uint32_t seed)
{
    const auto value = [&](std::int64_t cell) {
        auto h = static_cast<std::uint32_t>(cell) * 0x9E3779B1U ^ seed * 0x85EBCA77U;
        h = (h ^ h >> 15) * 0x2C1B3C6DU;
        h = (h ^ h >> 12) * 0x297A2D39U;
        return static_cast<float>((h ^ h >> 15) >> 8) / 8388607.5F - 1.0F;
    };
    const double cell = std::floor(at);
    const auto f = static_cast<float>(at - cell);
    const float a = value(static_cast<std::int64_t>(cell)), b = value(static_cast<std::int64_t>(cell) + 1);
    return a + (b - a) * f * f * (3 - 2 * f);
}

struct State {
    std::uint32_t seed = 0;
    double time = 0;
    float phase = 0;
};

inline Vec Wind(const Weather& weather, const State& state)
{
    const auto noise = [&](double rate, std::uint32_t salt) { return Noise(state.time * rate, state.seed + salt); };
    const float mean = (weather.low + weather.high) / 2;
    if (mean <= 0) return {};
    const float gusts = std::clamp((weather.high - weather.low) / (2 * mean), 0.2F, 0.7F);
    const float calm = std::clamp(0.75F + 1.1F * noise(0.14, 1), 0.12F, 1.2F);
    const float speed = mean * calm * (1 + gusts * (0.65F * noise(0.7, 2) + 0.35F * noise(1.9, 3)));
    const float turn = 0.45F * noise(0.09, 4) + 0.2F * noise(0.45, 5);
    const float c = std::cos(turn), s = std::sin(turn);
    const auto& d = weather.direction;
    return Vec{d.x * c - d.y * s, d.x * s + d.y * c, d.z} * speed;
}

// Adds the air's push on each particle to `force`; T is any 16-byte vector with x, y and z.
// `share`: a particle's mass over the cloth's. `hidden`: the velocity the particles do not show.
template <class T, class Share>
void Push(State& state, const Weather& weather, const Vec& hidden, float step, const T* now, const T* before, const T* normals, std::uint32_t count, Share share, T* force)
{
    if (count == 0 || !(step > 0)) return;
    state.time += step;
    const auto vec = [](const T& v) { return Vec{v.x, v.y, v.z}; };
    Vec middle, moved;
    for (std::uint32_t i = 0; i < count; ++i) {
        middle = middle + vec(now[i]);
        moved = moved + (vec(now[i]) - vec(before[i]));
    }
    middle = middle * (1.0F / count);
    const Vec wind = Wind(weather, state) - hidden;
    // What the flag feels: the ripples grow with the vehicle's speed as well as with the weather.
    const Vec flow = wind - moved * (1.0F / (count * step));
    const float speed = std::hypot(flow.x, flow.y);
    const Vec along = speed > 1 ? Vec{flow.x / speed, flow.y / speed, 0} : Vec{};
    const Vec across{-along.y, along.x, 0};
    constexpr float kWave = 2 * std::numbers::pi_v<float> / 62;
    constexpr float kFastest = 2 * std::numbers::pi_v<float> * 4;
    // Two full turns, as the second ripple runs at 1.5 times the first.
    state.phase = std::fmod(state.phase + std::min(speed * 0.22F * kWave, kFastest) * step, 4 * std::numbers::pi_v<float>);
    const float ripple = 0.28F * std::min(speed, 700.0F);
    // Slow air pushes far less, so the flag falls in a lull. A long step must not push a particle past the speed of the air.
    const float strength = std::min(speed / 500, 1.0F);
    // More along the cloth than this and it stops hanging in a lull; less and its free end folds over in a storm.
    const float face = std::min(5.0F * strength, 0.15F / step), skin = 1.25F * strength;
    for (std::uint32_t i = 0; i < count; ++i) {
        const Vec from = vec(now[i]) - middle;
        const float x = from.Dot(along) * kWave, z = from.z * kWave;
        const float wave = 0.7F * std::sin(state.phase - x + 0.5F * z) + 0.3F * std::sin(1.5F * (state.phase - x) - 0.9F * z);
        const Vec air = wind + across * (ripple * wave) - (vec(now[i]) - vec(before[i])) * (1 / step);
        const Vec normal = vec(normals[i]);
        const Vec push = (normal * (face * normal.Dot(air)) + air * skin) * share(i);
        force[i].x += push.x;
        force[i].y += push.y;
        force[i].z += push.z;
    }
}

// How hard riding at `velocity` pulls hair back, against its gravity: styles differ tenfold in weight, and all should fly
// alike. Added to the game's own wind.
inline Vec Pull(State& state, const Vec& velocity, float gravity, float step)
{
    state.time += step;
    const float speed = std::sqrt(velocity.Dot(velocity));
    if (speed < 1) return {};
    const Vec back = velocity * (-1 / speed);
    const Vec across{-back.y, back.x, 0};
    const float flutter = 0.25F * Noise(state.time * 5, state.seed + 1) + 0.15F * Noise(state.time * 11, state.seed + 2);
    const float sway = 0.3F * Noise(state.time * 4, state.seed + 3);
    return (back * (1 + flutter) + across * sway) * (gravity * std::min(speed / 500, 2.0F));
}
}
