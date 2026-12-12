#pragma once
// C++ side of the provider ABI (fusionhud/Abi.h) for plugins that feed Fusion HUD.
#include "fusionhud/Abi.h"

#include <Windows.h>

namespace fusionhud {
    // Fusion HUD's API, or null while FusionHUD.dll is not loaded. Call after F4SE's kPostLoad.
    inline const FUSIONHUD_Api* FindHost() {
        const auto module = GetModuleHandleW(L"FusionHUD.dll");
        const auto get = module ? reinterpret_cast<FUSIONHUD_GetApiFn>(GetProcAddress(module, FUSIONHUD_GET_API)) : nullptr;
        const auto* api = get ? get() : nullptr;
        return api && api->size >= sizeof(FUSIONHUD_Api) && api->abiVersion >= FUSIONHUD_ABI_VERSION ? api : nullptr;
    }

    // Writes a field the host allocated and claims it.
    template <class Out, class Field, class Value>
    void Claim(Out* out, uint32_t bit, Field Out::*field, const Value& value) {
        out->*field = static_cast<Field>(value);
        out->set |= bit;
    }
}
