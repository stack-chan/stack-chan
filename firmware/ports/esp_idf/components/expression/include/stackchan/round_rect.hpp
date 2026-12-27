#pragma once
#include <algorithm>
#include <cstdint>

namespace stackchan::graphics {
// One quadrant of Piu RoundRect's radius-6 outline, measured as RGB565 coverage (0..31).
inline constexpr uint8_t cornerCoverage[6][6] = {
    {0, 0, 0, 12, 22, 28},    {0, 3, 23, 31, 31, 31},   {0, 23, 31, 31, 31, 31},
    {12, 31, 31, 31, 31, 31}, {22, 31, 31, 31, 31, 31}, {28, 31, 31, 31, 31, 31},
};
inline uint16_t blendCorner(uint16_t background, uint16_t foreground, unsigned weight) {
    constexpr uint32_t mask = 0x07e0f81fu;
    const uint32_t dst = (uint32_t(background) << 16 | background) & mask;
    const uint32_t src = (uint32_t(foreground) << 16 | foreground) & mask;
    uint32_t mixed = weight * (src - dst) + 31 * dst + 0x02008010u;
    mixed += (mixed >> 5) & mask;
    mixed = (mixed >> 5) & mask;
    return uint16_t(mixed | (mixed >> 16));
}
inline void paintRoundRectSpan(uint16_t* row, int x, int y, int width, int height, int count, uint16_t fill) {
    const int dy = std::min(y, height - 1 - y);
    if (dy >= 6) {
        std::fill_n(row, count, fill);
        return;
    }
    for (; count; --count, ++x, ++row) {
        const int dx = std::min(x, width - 1 - x);
        const unsigned weight = dx < 6 ? cornerCoverage[dy][dx] : 31;
        if (weight == 31)
            *row = fill;
        else if (weight)
            *row = blendCorner(*row, fill, weight);
    }
}
} // namespace stackchan::graphics
