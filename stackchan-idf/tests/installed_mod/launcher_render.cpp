#include "stackchan_widgets.hpp"
#include <algorithm>
#include <array>
#include <cassert>
#include <cstdio>

void launcherRenderContract() {
    using namespace stackchan;
    expression::DrawerModel drawer;
    widgets::Display display;
    std::array<uint16_t, 320 * 30> scratch{};
    std::array<uint16_t, 320 * 196> lcd{};
    unsigned transferred = 0;
    auto flush = [&](expression::Surface band) {
        transferred += band.width * band.height;
        for (int y = 0; y < band.height; ++y)
            std::copy_n(band.pixels + band.stride * y, band.width,
                        &lcd[(band.originY + y - 44) * 320 + band.originX]);
    };
    auto draw = [&] {
        assert(display.draw(drawer, drawer.snapshot(), scratch.data(), sizeof(scratch), false, flush));
    };
    auto pixel = [&](int x, int y) { return lcd[(y - 44) * 320 + x]; };
    for (unsigned i = 6; i > 0; --i) {
        sc_mini_app app{i};
        std::snprintf(app.title, sizeof(app.title), "App %u", i);
        std::snprintf(app.id, sizeof(app.id), "app.%u", i);
        app.icon = i == 1 ? SC_MINI_ICON_CAMERA : SC_MINI_ICON_DEFAULT;
        assert(drawer.registerMiniApp(&app, sizeof(app)));
    }
    drawer.openMiniAppLauncher();
    draw();
    assert(pixel(1, 51) == 0x1082 && pixel(1, 52) == 0x2125 && pixel(1, 95) == 0x31a7);
    assert(pixel(14, 73) == 0xffff && pixel(17, 73) == 0x1082);
    assert(std::any_of(lcd.begin() + (74 - 44) * 320 + 42, lcd.begin() + (74 - 44) * 320 + 90,
                       [](uint16_t p) { return p != 0x2125; }));
    transferred = 0;
    draw();
    assert(transferred == 0);
    drawer.touchBegin(100, 210);
    draw();
    assert(pixel(1, 210) == 0x31a7);
    drawer.touchMove(100, 90);
    assert(!drawer.touchEnd(100, 90).event);
    draw();
    assert(pixel(1, 231) == 0x31a7 && pixel(1, 232) == 0x1082 && pixel(20, 209) == 0xffff);
    drawer.touchBegin(100, 210);
    assert(drawer.touchEnd(100, 210).event == SC_MINI_APP_CREATE_BASE + 6);
    display.reset();
    assert(!display.active());
}
