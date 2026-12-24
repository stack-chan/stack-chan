#pragma once
#include "menu.hpp"
#include <initializer_list>
constexpr int cycleFrames = ui::sceneCount * 60 + 80;
// Optional serial replay of the same Drawer interactions as the desktop test.
inline void gestureReplay(int i, int& n, int& x, int& y) {
    auto drag = [&](int start, int x1, int y1, int x2, int y2) {
        if (i < start || i > start + 7)
            return;
        n = 1;
        x = x1 + (x2 - x1) * (i - start) / 7;
        y = y1 + (y2 - y1) * (i - start) / 7;
    };
    auto tap = [&](int at, int px, int py) {
        if (i == at || i == at + 1) {
            n = 1;
            x = px;
            y = py;
        }
    };
    for (int at : {10, 110, 214, 345, 417, 455})
        drag(at, 477, 215, 272, 222);
    tap(24, 352, 47);
    tap(45, 333, 116);
    tap(129, 331, 177);
    tap(232, 326, 238);
    tap(360, 326, 299);
    drag(372, 91, 401, 222, 185);
    drag(386, 389, 401, 241, 208);
    drag(399, 240, 200, 373, 320);
    tap(433, 320, 360);
    tap(474, 340, 421);
}

// Drawer -> Scenes -> Play, then reopen after one full wrap to stop.
inline void cycleReplay(int tick, int& n, int& x, int& y) {
    constexpr int stop = cycleFrames - 44;
    int t = tick >= stop ? tick - stop : tick;
    if (t < 8) {
        n = 1;
        x = 477 - 32 * t;
        y = 218;
    }
    if (tick >= 13 && tick <= 15) {
        n = 1;
        x = 382;
        y = 46;
    }
    if (t >= 23 && t <= 25) {
        n = 1;
        x = 329;
        y = 115;
    }
}
