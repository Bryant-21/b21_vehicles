#pragma once

#include "FlagWind.h"
#include "GameIDs.h"

#include <intrin.h>

namespace vehicles::cloth {
// An attached clone bypasses InitHavok. Its skeleton must resolve against its own Root, even when the parent
// (notably the player) has another bone of the same name.
inline RE::BSClothExtraData* Create(RE::NiAVObject& model, const char* path)
{
    if (!model.GetExtraData(RE::BSFixedString("CED")) || !model.GetObjectByName(RE::BSFixedString("Root"))) return nullptr;
    using Fn = RE::BSClothExtraData* (*)(RE::NiAVObject&, const char*, const RE::NiTransform&, RE::NiAVObject*);
    static REL::Relocation<Fn> create{ids::CreateClothFor3d};
    return create(model, path, model.world, &model);
}

inline void SetWorld(RE::BSClothExtraData* data, RE::hclBSWorld* world)
{
    static REL::Relocation<void (*)(RE::BSClothExtraData*, RE::hclBSWorld*)> setWorld{ids::ClothSetWorld};
    setWorld(data, world);
}

template <class T>
struct Array {
    T* data;
    std::int32_t size;
    std::uint32_t capacityAndFlags;
};

struct SimCloth {
    struct Data {
        std::byte pad00[0x10];
        float gravity[4];
        std::byte pad20[0x18];
        const RE::hkVector4f* particles;  // x: the mass
        std::byte pad40[0x38];
        float totalMass;
    };
    std::byte pad00[0x10];
    const Data* data;
    Array<RE::hkVector4f> now, before, normals;
};
static_assert(offsetof(SimCloth::Data, particles) == 0x38 && offsetof(SimCloth::Data, totalMass) == 0x78 && offsetof(SimCloth, normals) == 0x38);

// hclBSClothParameterizedWindAction, one of ten the game shares out to every cloth.
struct GameWind {
    virtual ~GameWind() = default;
    virtual void FirstSlot() = 0;
    virtual const void* ClassType() const = 0;
    virtual void Free() const = 0;
    virtual void Apply(SimCloth*, float step, RE::hkVector4f* force) = 0;
    virtual std::int32_t SpuDispatchId() const = 0;
    virtual bool* IsActive(bool* result) const = 0;
    virtual void Step(float) = 0;
    long sizeAndReferences;
    std::uint32_t pad0C;
    // Not an hkVector4f: its alignment makes the compiler pad the vtable pointer to 16 bytes.
    float direction[4];
    float low, high;
};
static_assert(offsetof(GameWind, direction) == 0x10 && offsetof(GameWind, low) == 0x20);

// A flag's own wind, in the place of the game's on that one cloth. The game's still gives the weather and whether any wind
// blows (none does indoors). Laid out as hclAction, whose slots these are; the cloth holds the only reference and frees it.
class FlagWind {
public:
    static constexpr char kOwn = 0;

    FlagWind(GameWind* game, std::uint32_t seed) : weather(game) { state.seed = seed; }
    FlagWind(const FlagWind&) = delete;
    FlagWind& operator=(const FlagWind&) = delete;

    virtual ~FlagWind()
    {
        if (static_cast<std::uint16_t>(_InterlockedExchangeAdd(&weather->sizeAndReferences, -1)) == 1) weather->Free();
    }
    virtual void FirstSlot() {}
    virtual const void* ClassType() const { return &kOwn; }  // The game's wind returns null, and nothing asks.
    virtual void Free() const { delete this; }
    virtual void Apply(SimCloth* cloth, float step, RE::hkVector4f* force)
    {
        const auto* data = cloth->data;
        if (data->totalMass == 0) return;
        if (cloth->normals.size != cloth->now.size) return weather->Apply(cloth, step, force);
        ride.Pass(step);
        const auto& d = weather->direction;
        flagwind::Push(state, {{d[0], d[1], d[2]}, weather->low, weather->high}, ride.Velocity() * flagwind::Ride::kHidden, step, cloth->now.data, cloth->before.data,
            cloth->normals.data, static_cast<std::uint32_t>(cloth->now.size),
            [&](std::uint32_t i) { return data->particles[i].x / data->totalMass; }, force);
    }
    virtual std::int32_t SpuDispatchId() const { return weather->SpuDispatchId(); }
    virtual bool* IsActive(bool* result) const { return weather->IsActive(result); }
    virtual void Step(float) {}

private:
    long sizeAndReferences = static_cast<long>(0xFFFF0001);

protected:
    GameWind* weather;
    flagwind::State state;

public:
    flagwind::Ride ride;
};

// A rider's hair: the game's wind as it is, and the ride's on top, which blows in still weather too.
class HairWind : public FlagWind {
public:
    using FlagWind::FlagWind;
    void Apply(SimCloth* cloth, float step, RE::hkVector4f* force) override
    {
        if (bool blows = false; *weather->IsActive(&blows)) weather->Apply(cloth, step, force);
        ride.Pass(step);
        const auto* data = cloth->data;
        const auto pull = flagwind::Pull(state, ride.Velocity(), std::abs(data->gravity[2]), step);
        for (std::int32_t i = 0; i < cloth->now.size; ++i) {
            const float mass = data->particles[i].x;
            force[i].x += pull.x * mass;
            force[i].y += pull.y * mass;
            force[i].z += pull.z * mass;
        }
    }
    bool* IsActive(bool* result) const override
    {
        const auto velocity = ride.Velocity();
        if (velocity.Dot(velocity) > 1) return *result = true, result;
        return weather->IsActive(result);
    }
};

static_assert(alignof(HairWind) == 8);

inline flagwind::Vec Place(const RE::NiAVObject& object)
{
    const auto& at = object.world.translate;
    return {at.x, at.y, at.z};
}

// The wind CreateInstance adds last, or ours in its place.
inline std::atomic_ref<GameWind*> WindOf(RE::BSClothExtraData& data)
{
    static GameWind* none = nullptr;
    const auto base = reinterpret_cast<std::uintptr_t>(&data);
    if (*reinterpret_cast<const std::uint32_t*>(base + 0x70) == 0) return std::atomic_ref(none);
    const auto* instances = *reinterpret_cast<const std::uintptr_t* const*>(base + 0x60);
    auto& actions = *reinterpret_cast<Array<GameWind*>*>(instances[0] + 0x50);
    return std::atomic_ref(actions.size > 0 ? actions.data[actions.size - 1] : none);
}

inline FlagWind* Ours(GameWind* wind) { return wind && wind->ClassType() == &FlagWind::kOwn ? reinterpret_cast<FlagWind*>(wind) : nullptr; }

// Whether this is the hair of someone riding now.
inline bool Ridden(RE::BSClothExtraData& data)
{
    const auto* wind = Ours(WindOf(data).load(std::memory_order_acquire));
    return wind && wind->ride.Followed();
}

// Gives the cloth its own wind in the game's place, once, and returns it. The solver may be reading the list on its own
// threads: it sees one action or the other, and the new one keeps the game's alive.
template <class T>
FlagWind* Own(RE::BSClothExtraData& data, std::uint32_t seed)
{
    const auto wind = WindOf(data);
    auto* now = wind.load(std::memory_order_relaxed);
    if (!now || Ours(now)) return Ours(now);
    auto* own = new T(now, seed);
    wind.store(reinterpret_cast<GameWind*>(own), std::memory_order_release);
    return own;
}

inline void BlowHair(RE::NiAVObject& object, const flagwind::Vec& place, std::uint32_t seed, float delta)
{
    static const RE::BSFixedString key("CED");
    if (auto* data = reinterpret_cast<RE::BSClothExtraData*>(object.GetExtraData(key)))
        if (auto* wind = Own<HairWind>(*data, seed)) wind->ride.Follow(place, delta);
    if (auto* node = object.IsNode())
        for (const auto& child : node->children)
            if (child) BlowHair(*child, place, seed, delta);
}
}
