#pragma once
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

    // Include old ink so moving and disappearing objects erase their previous pixels.
    Area pack(uint16_t* pixels, int width, int height, uint16_t bg, bool force) {
        int l = width, r = 0, t = height, b = 0;
        for (int y = 0; y < height; ++y) {
            auto* row = pixels + y * width;
            int x = 0;
            while (x < width && row[x] == bg)
                ++x;
            if (x == width)
                continue;
            l = std::min(l, x);
            int end = width;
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
        for (int y = t; y < b; ++y)
            std::memmove(pixels + (y - t) * (r - l), pixels + y * width + l, (r - l) * sizeof(uint16_t));
        return {l, t, r - l, b - t};
    }
};
} // namespace stackchan
