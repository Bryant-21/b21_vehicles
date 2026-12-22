#pragma once
// Needs CommonLibF4.
#include <RE/P/PlayerCamera.h>
#include <RE/P/PlayerCharacter.h>

namespace fusionhud {
    // The yaw FO4's compass and its own markers face, in angle.z's terms (radians clockwise from +Y): PlayerCamera's
    // heading. A third-person body need not face it (a free camera orbits the body); in first person it is the body's yaw.
    inline float ViewYaw(const RE::PlayerCharacter& player) {
        const auto* camera = RE::PlayerCamera::GetSingleton();
        return camera ? camera->heading : player.data.angle.z;
    }
}
