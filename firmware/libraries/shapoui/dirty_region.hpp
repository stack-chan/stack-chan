#pragma once
#include "shapoui.hpp"

namespace shapoui {
// Fixed storage. Never drop damage, even if a frame invalidates too many components.
template<unsigned Capacity = 4>
struct DirtyRegion {
    static_assert(Capacity > 0);
    Rect viewport;
    std::array<Rect, Capacity> areas{};
    unsigned count = 0;

    void clear() { count = 0; }
    void full() {
        areas[0] = viewport;
        count = !viewport.empty();
    }
    void add(Rect rect) {
        rect = rect.intersect(viewport);
        if (rect.empty()) return;
        for (unsigned i = 0; i < count;) {
            if (areas[i].intersect(rect).empty()) {
                ++i;
                continue;
            }
            rect.include(areas[i]);
            areas[i] = areas[--count];
            i = 0;
        }
        if (count == Capacity) full();
        else areas[count++] = rect;
    }
    template<class Draw>
    bool render(uint16_t* pixels, size_t capacity, Draw draw) const {
        for (unsigned i = 0; i < count; ++i)
            if (!pixels || capacity < size_t(areas[i].w)) return false;
        for (unsigned i = 0; i < count; ++i) {
            const auto r = areas[i];
            const int rows = std::min<size_t>(r.h, capacity / r.w);
            for (int y = r.y; y < r.y + r.h; y += rows)
                draw(Band{pixels, r.w, std::min(rows, r.y + r.h - y), r.w, r.x, y});
        }
        return true;
    }
    void moved(Rect before, Rect after) {
        add(before);
        add(after);
    }
};
}
