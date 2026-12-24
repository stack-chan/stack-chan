#pragma once
#include "hands.hpp"

namespace hands {
using face::Rect;

// Only issue transfers for the strips of r outside cut.
template <class F> inline void outside(Rect r, const Placement& cut, F send) {
    if (r.x >= r.r || r.y >= r.b)
        return;
    Rect c = cut.rect();
    if (!cut.visible || c.x >= r.r || c.r <= r.x || c.y >= r.b || c.b <= r.y) {
        send(r);
        return;
    }
    if (r.y < c.y)
        send(Rect{r.x, r.y, r.r, c.y});
    if (c.b < r.b)
        send(Rect{r.x, c.b, r.r, r.b});
    int y = std::max(r.y, c.y), b = std::min(r.b, c.b);
    if (r.x < c.x)
        send(Rect{r.x, y, c.x, b});
    if (c.r < r.r)
        send(Rect{c.r, y, r.r, b});
}

struct Stage {
    Tile tile;
    Motion motion;
    Placement previous[2]{};
    uint16_t* cache = nullptr;

    template <class Send, class Clock>
    int64_t paint(Rect damage, const face::Canvas& canvas, const ui::MenuState& menu, Send send,
                  Clock clock) {
        auto* buf = canvas.pixels;
        auto* now = motion.current;
        auto ground = [&](Rect rect) {
            outside(rect, now[0], [&](Rect strip) {
                outside(strip, now[1], [&](Rect visible) { send(visible, 0, 0, 480, buf); });
            });
        };
        ground(damage);
        for (int i = 0; i < 2; i++) {
            if (previous[i].visible)
                ground(previous[i].rect());
            previous[i] = now[i];
        }
        int64_t draw = 0;
        Placement back{};
        for (int i : {1 - motion.front, motion.front}) {
            const auto& h = now[i];
            if (!h.visible)
                continue;
            auto tick = clock();
            tile.draw(i, h, buf, menu, back, cache, canvas.bookMask);
            auto& front = now[motion.front];
            bool behind = i != motion.front && front.visible;
            if (behind && std::abs(h.x - front.x) < size && std::abs(h.y - front.y) < size) {
                std::copy_n(tile.color, size * size, cache);
                back = h;
            }
            draw += clock() - tick;
            outside(h.rect(), behind ? front : Placement{},
                    [&](Rect r) { send(r, h.x, h.y, size, tile.color); });
        }
        return draw;
    }
};
} // namespace hands
