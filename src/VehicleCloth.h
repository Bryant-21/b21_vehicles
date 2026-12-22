#pragma once

#include "GameIDs.h"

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
}
