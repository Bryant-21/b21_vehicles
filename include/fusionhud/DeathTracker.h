#pragma once
// Fusion HUD's death tracker, through fusionframework::api. Fusion HUD counts every death the engine sees itself; a mod
// that keeps the player from dying (a respawn) or knocks them down reports those here, so each death counts once.
// Append-only: read a field only when FUSIONFRAMEWORK_API_HAS covers it.
#include <cstdint>

inline constexpr auto kFusionHudDeathTrackerApi = "FusionHUD.DeathTracker";

struct FusionHud_DeathTrackerApi {
    std::uint32_t size;
    // The player was killed, but the caller kept the engine's own death from happening. Main thread.
    void (*died)();
    // The player went down and is waiting to be revived. Main thread.
    void (*knockedDown)();
};
