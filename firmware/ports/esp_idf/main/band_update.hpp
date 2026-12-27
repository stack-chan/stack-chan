#pragma once
#include "stackchan/expression.hpp"
#include <algorithm>
#include <cstdint>
#include <cstring>

namespace stackchan {
struct BandUpdate {
    struct Area {
        int x, y, w, h;
    };
    Area prior{};
    int32_t background = -1;
    int priorWidth = 0, priorHeight = 0;

    static bool blank(const uint16_t* p, uint32_t pair) {
        uint32_t words[4];
        std::memcpy(words, p, sizeof(words));
        return words[0] == pair && words[1] == pair && words[2] == pair && words[3] == pair;
    }

    // Include old ink so moving and disappearing objects erase their previous pixels.
    Area changed(const expression::Surface& band, uint16_t bg, bool force) {
        const int width = band.width, height = band.height;
        if (priorWidth != width || priorHeight != height) {
            prior = {};
            priorWidth = width;
            priorHeight = height;
            force = true;
        }
        const auto pair = uint32_t(bg) * 0x10001u;
        int l = width, r = 0, t = height, b = 0;
        for (int y = 0; y < height; ++y) {
            const auto* row = band.pixels + y * band.stride;
            int x = 0;
            while (x + 8 <= width && blank(row + x, pair))
                x += 8;
            while (x < width && row[x] == bg)
                ++x;
            if (x == width)
                continue;
            l = std::min(l, x);
            int end = width;
            while (end >= x + 8 && blank(row + end - 8, pair))
                end -= 8;
            while (end > x && row[end - 1] == bg)
                --end;
            r = std::max(r, end);
            t = std::min(t, y);
            b = y + 1;
        }
        Area current{l, t, std::max(0, r - l), std::max(0, b - t)};
        if (prior.w) {
            l = std::min(l, prior.x);
            t = std::min(t, prior.y);
            r = std::max(r, prior.x + prior.w);
            b = std::max(b, prior.y + prior.h);
        }
        prior = current;
        bool full = force || background != bg;
        background = bg;
        if (!full && (r <= l || b <= t))
            return {};
        if (full || (r - l) * (b - t) > width * height * 9 / 10)
            return {0, 0, width, height};
        return {l, t, r - l, b - t};
    }
};
} // namespace stackchan
