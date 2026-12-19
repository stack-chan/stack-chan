#include "stackchan_widgets.hpp"
#include "ui_font_samples.hpp"
#include <algorithm>
#include <array>
#include <cassert>
#include <cstdio>
#include <zlib.h>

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
    drawer.openMiniAppLauncher();
    auto empty = drawer.snapshot();
    assert(empty.screen == expression::ScreenKind::face);
    empty.screen = expression::ScreenKind::launcher;
    assert(display.draw(drawer, empty, scratch.data(), sizeof(scratch), false, flush));
    assert(crc32(0, reinterpret_cast<const uint8_t*>(lcd.data()), sizeof(lcd)) == 0xb056549b);
    for (unsigned i = 6; i > 0; --i) {
        sc_mini_app app{i};
        std::snprintf(app.title, sizeof(app.title), "App %u", i);
        std::snprintf(app.id, sizeof(app.id), "app.%u", i);
        app.icon = i == 1 ? SC_MINI_ICON_CAMERA : SC_MINI_ICON_DEFAULT;
        assert(drawer.registerMiniApp(&app, sizeof(app)));
    }
    drawer.openMiniAppLauncher();
    draw();
    assert(crc32(0, reinterpret_cast<const uint8_t*>(lcd.data()), sizeof(lcd)) == 0x9d7f63e4);
    assert(pixel(1, 51) == 0x1082 && pixel(1, 52) == 0x2125 && pixel(1, 95) == 0x31a7);
    assert(pixel(14, 73) == 0xffff && pixel(17, 73) == 0x1082);
    const auto& firstLetter = fontSamples[0];
    for (unsigned y = 0; y < firstLetter.height; ++y)
        for (unsigned x = 0; x < firstLetter.width; ++x) {
            const bool ink = firstLetter.rows[y] & (1u << (firstLetter.width - x - 1));
            assert(pixel(42 + x, 68 + y) == (ink ? 0xffff : 0x2125));
        }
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

    expression::DrawerSnapshot menu;
    menu.drawerEdge = expression::drawerOpenX;
    menu.count = 1;
    menu.buttons[0] = {1, "hello", "Hello", "play"};
    std::array<uint16_t, 160 * 240> panel{};
    expression::drawDrawerOverlay({panel.data(), 160, 240, 160, 160, 0}, menu);
    assert(crc32(0, reinterpret_cast<const uint8_t*>(panel.data()), sizeof(panel)) == 0xcec8daef);
    expression::DrawerModel wide;
    constexpr const char* titles[] = {"Aあああああああああああああああああああああああああああああああ", "B Camera",
                                      "C Clock", "D Palette", "E Microphone", "F Settings"};
    constexpr uint8_t icons[] = {SC_MINI_ICON_CAMERA, SC_MINI_ICON_PLAY, SC_MINI_ICON_CLOCK,
                                 SC_MINI_ICON_PALETTE, SC_MINI_ICON_MICROPHONE, SC_MINI_ICON_SETTINGS};
    for (unsigned i = 0; i < 6; ++i) {
        sc_mini_app app{i + 1};
        std::snprintf(app.id, sizeof(app.id), "app.%u", i + 1);
        std::snprintf(app.title, sizeof(app.title), "%s", titles[i]);
        app.icon = icons[i];
        assert(wide.registerMiniApp(&app, sizeof(app)));
    }
    auto frame = [&] {
        assert(display.draw(wide, wide.snapshot(), scratch.data(), sizeof(scratch), false, flush));
        return crc32(0, reinterpret_cast<const uint8_t*>(lcd.data()), sizeof(lcd));
    };
    wide.openMiniAppLauncher();
    assert(frame() == 0xdab168a2);
    wide.touchBegin(100, 92);
    assert(frame() == 0xa161b247);
    wide.touchMove(100, 100);
    assert(frame() == 0xa161b247);
    assert(wide.touchEnd(100, 100).event == SC_MINI_APP_CREATE_BASE + 1);
    wide.openMiniAppLauncher();
    wide.touchBegin(100, 72);
    wide.touchMove(109, 72);
    wide.touchMove(100, 72);
    assert(frame() == 0xdab168a2);
    assert(!wide.touchEnd(100, 72).event);
    wide.touchBegin(100, 235);
    wide.touchMove(100, 105);
    assert(!wide.touchEnd(100, 105).event);
    assert(frame() == 0xdab168a2);
    wide.touchBegin(100, 228);
    assert(frame() == 0xf8456046);
    wide.touchMove(100, 105);
    assert(!wide.touchEnd(100, 105).event);
    const int offset = wide.snapshot().listScroll;
    const auto scrolled = frame();
    assert(scrolled == 0xaa307a4c);
    // A replacement between two refreshes keeps the count unchanged.
    assert(wide.unregisterMiniApp("app.6"));
    sc_mini_app replacement{6, "app.6", "F 設定 2", SC_MINI_ICON_SETTINGS, 0};
    assert(wide.registerMiniApp(&replacement, sizeof(replacement)));
    wide.touchBegin(100, 228);
    wide.touchMove(100, 105);
    assert(!wide.touchEnd(100, 105).event);
    assert(wide.snapshot().listScroll == offset);
    assert(frame() != scrolled);
}
