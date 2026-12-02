#pragma once
#include "stackchan/drawer_model.hpp"
#include <algorithm>
#include <array>
#include <cassert>

namespace stackchan::expression::test {
inline void faceBarPixels() {
    DrawerModel model;
    model.tick(0);
    model.setStatus(9, 5, 64);
    // FNV-1a over the 320x44 RGB565 pixels captured from the c8fc50f1 XS AppBar.
    auto frame = [&] {
        uint32_t hash = 2166136261u;
        std::array<uint16_t, 320 * 7> band;
        const auto state = model.snapshot();
        for (int y = 0; y < 44; y += 7) {
            band.fill(0xae7d);
            const int rows = std::min(7, 44 - y);
            drawDrawer({band.data(), 320, rows, 320, 0, y}, state, 0xae7d);
            for (int i = 0; i < rows * 320; ++i)
                hash = (hash ^ band[i]) * 16777619u;
        }
        return hash;
    };
    assert(frame() == 0x44faf3cd);
    model.setChatStatus(3, 0);
    model.tick(0);
    assert(frame() == 0x59c8922b);
    model.tick(250);
    assert(frame() == 0x837e2ecf);
    model.tick(500);
    assert(frame() == 0xa6c0c10f);
    model.tick(750);
    assert(frame() == 0xde622b13);
    model.tick(5000);
    model.setChatStatus(5, 0);
    assert(frame() == 0x168623cd);
    model.setChatStatus(5, 1000);
    assert(frame() == 0x606b506d);
    model.setChatStatus(5, 2000);
    assert(frame() == 0x5b817b0d);
    model.setChatStatus(6, 0);
    assert(frame() == 0xeee79cc5);
    model.touchBegin(120, 150);
    model.touchEnd(120, 150);
    sc_mini_app app{1, "app", "App", 0, 0};
    assert(model.registerMiniApp(&app, sizeof(app)));
    assert(frame() == 0xcc09bd25);
    model.touchBegin(250, 20);
    assert(frame() == 0x023ec5ad);
    model.touchMove(258, 20);
    assert(frame() == 0x023ec5ad);
    model.touchMove(259, 20);
    assert(frame() == 0xcc09bd25);
    model.touchEnd(250, 20);
    assert(model.snapshot().screen == ScreenKind::face);
    model.touchBegin(290, 20);
    assert(frame() == 0x90db0a5d);
    model.touchMove(301, 20);
    model.touchEnd(301, 20);
    assert(!model.snapshot().opened);
    model.setStatus(-1, -1, 0);
    assert(frame() == 0xc2acc265);
    assert(model.unregisterMiniApp("app"));
    model.setStatus(12, 34, 0);
    assert(frame() == 0x129a0c55);
    model.tick(10000);
    assert(frame() == 0xeee79cc5);
    model.touchBegin(120, 160);
    model.touchEnd(120, 160);
    assert(model.registerMiniApp(&app, sizeof(app)));
    model.touchBegin(274, 20);
    model.touchMove(280, 20);
    model.touchEnd(280, 20);
    assert(model.snapshot().screen == ScreenKind::launcher && !model.snapshot().opened);
}
} // namespace stackchan::expression::test
