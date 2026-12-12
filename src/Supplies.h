#pragma once

#include <algorithm>
#include <cstdint>

// What a vehicle runs on and fires: the player's inventory first, then the vehicle's trunk (its own inventory).
namespace vehicles::supplies {
inline int Count(const RE::TESObjectREFR* holder, const RE::TESBoundObject& item)
{
    if (!holder || !holder->inventoryList) return 0;
    std::int64_t count = 0;
    RE::BSAutoReadLock read{holder->inventoryList->rwLock};
    for (auto& entry : holder->inventoryList->data) {
        if (entry.object != &item) continue;
        for (auto* stack = entry.stackData.get(); stack; stack = stack->nextStack.get()) count += stack->count;
    }
    return static_cast<int>(std::min<std::int64_t>(count, INT32_MAX));
}

inline int Held(const RE::TESObjectREFR& vehicle, const RE::TESBoundObject& item)
{
    const std::int64_t both = static_cast<std::int64_t>(Count(RE::PlayerCharacter::GetSingleton(), item)) + Count(&vehicle, item);
    return static_cast<int>(std::min<std::int64_t>(both, INT32_MAX));
}

inline void Take(RE::TESObjectREFR& vehicle, RE::TESBoundObject& item, int count)
{
    for (RE::TESObjectREFR* holder : {static_cast<RE::TESObjectREFR*>(RE::PlayerCharacter::GetSingleton()), &vehicle}) {
        const int taken = std::min(count, Count(holder, item));
        if (taken <= 0) continue;
        RE::TESObjectREFR::RemoveItemData removal{&item, taken};
        holder->RemoveItem(removal);
        count -= taken;
    }
}
}
