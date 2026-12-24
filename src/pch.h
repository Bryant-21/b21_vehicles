#pragma once
#include <RE/Fallout.h>
#include "fusionframework/PapyrusCompat.h"
#include "fusionframework/Log.h"
#include <F4SE/F4SE.h>
#include <REL/Relocation.h>

#include <cstdint>
#include <string>
#include <string_view>

// Hooks go in on a loading thread while the main thread reads input. write_vfunc returns the original only after the
// slot has changed, so a hook that runs in between would call null.
template <class Original, class Hook>
void WriteVfunc(REL::Relocation<std::uintptr_t> table, std::size_t slot, Original& original, Hook hook)
{
    original = reinterpret_cast<Original>(reinterpret_cast<const std::uintptr_t*>(table.address())[slot]);
    table.write_vfunc(slot, hook);
}
