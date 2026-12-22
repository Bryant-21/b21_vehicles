#pragma once

#include <algorithm>
#include <cstddef>

namespace fusionhud::teamlayout {
    struct Grid {
        std::size_t count, columns, rows;
        float side, pitch;

        float Column(std::size_t i) const { return static_cast<float>(i / rows); }
        float AboveBottom(std::size_t i) const {
            const auto end = std::min(count, (i / rows + 1) * rows);
            return static_cast<float>(end - i - 1) * pitch;
        }
    };

    // Keep the text at its normal size. Two balanced columns leave the crosshair clear even when large
    // portraits need to shrink. More columns are only needed when the text itself no longer fits.
    inline Grid Fit(std::size_t count, float height, float side, float gap, float minPitch) {
        const float pitch = std::max(minPitch, side + gap);
        if (pitch * static_cast<float>(count) <= height) return {count, 1, count, side, pitch};
        const auto capacity = std::max<std::size_t>(1, static_cast<std::size_t>(height / minPitch));
        const auto columns = std::max<std::size_t>(2, (count + capacity - 1) / capacity);
        const auto rows = (count + columns - 1) / columns;
        const float fit = std::min(pitch, height / static_cast<float>(rows));
        return {count, columns, rows, std::min(side, fit - gap), fit};
    }
}
