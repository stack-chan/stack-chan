#include "../../sdk/include/stackchan/timezone.hpp"
#include "stackchan_widgets.hpp"
#include "ui_font_samples.hpp"
#include <algorithm>
#include <array>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <zlib.h>
using namespace stackchan;

void widgetRenderContract() {
    expression::DrawerModel drawer;
    constexpr int64_t utc = 1704139200; // 2024-01-01 20:00 UTC
    auto checkClock = [&](const char* id, int hour, int minute) {
        auto city = timezone::index(id, std::strlen(id));
        const auto wall = timezone::clock(utc, timezone::cities[city].minutes);
        drawer.setStatus(wall.hour, wall.minute, 60);
        const auto status = drawer.snapshot();
        assert(status.hour == hour && status.minute == minute);
    };
    checkClock("delhi", 1, 30);
    checkClock("honolulu", 10, 0);
    checkClock("london", 20, 0);
    checkClock("unrecognized", 5, 0);
    assert(timezone::clock(0, 330).hour == -1);
    widgets::Display display;
    std::array<uint16_t, 320 * 30> scratch;
    std::array<uint16_t, 320 * 196> lcd{};
    sc_mini_app_view screen{};
    assert(drawer.setMain(screen));
    auto add = [&](uint16_t kind, uint16_t parent, sc_widget_rect rect, uint16_t color, const char* text) {
        sc_widget n{screen.handle, 0, parent, kind, color, rect, {}};
        std::snprintf(n.text, sizeof(n.text), "%s", text);
        assert(drawer.createWidget(n) == SC_OK);
        return n;
    };
    auto container = add(SC_WIDGET_CONTAINER, 0, {0, 0, 320, 196}, 0xffff, "");
    auto back = add(SC_WIDGET_BUTTON, container.id, {24, 4, 272, 44}, 0xdefb, "");
    add(SC_WIDGET_TEXT, back.id, {0, 0, 272, 44}, 0x1082, "Back");
    auto message = add(SC_WIDGET_TEXT, container.id, {0, 74, 320, 40}, 0x1082, "Ready");
    auto show = add(SC_WIDGET_BUTTON, container.id, {24, 124, 272, 44}, 0xdefb, "");
    add(SC_WIDGET_TEXT, show.id, {0, 0, 272, 44}, 0x1082, "Show message");
    auto snap = drawer.snapshot();
    unsigned transferred{};
    auto flush = [&](expression::Surface band) {
        assert(band.originY >= 44 && band.originY + band.height <= 240 && band.originX >= 0 &&
               band.originX + band.width <= 320);
        transferred += band.width * band.height;
        for (int y = 0; y < band.height; ++y)
            std::copy_n(band.pixels + y * band.stride, band.width,
                        lcd.data() + (band.originY - 44 + y) * 320 + band.originX);
    };
    assert(display.draw(drawer, snap, scratch.data(), sizeof(scratch), false, flush));
    const auto ready = lcd;
    const unsigned readyR[] = {0, 12, 10, 10, 10, 12, 10, 10, 10, 10, 0, 0};
    for (int y = 0; y < 12; ++y)
        for (int x = 0; x < 4; ++x)
            assert(lcd[(132 - 44 + y) * 320 + 150 + x] == ((readyR[y] & (8u >> x)) ? 0x1082 : 0xffff));
    const auto crc = [&] { return crc32(0, reinterpret_cast<const uint8_t*>(lcd.data()), lcd.size() * 2); };
    const auto readyCrc = crc();
    assert(transferred == lcd.size() && lcd[0] == 0xffff && lcd[5 * 320 + 25] == 0xdefb);
    assert(std::count(lcd.begin(), lcd.end(), 0x1082) > 0);
    assert(display.button(screen.handle, 160, 26) == back.id &&
           display.button(screen.handle, 160, 146) == show.id);
    assert(!display.button(screen.handle, 160, 94));
    transferred = 0;
    assert(display.draw(drawer, snap, scratch.data(), sizeof(scratch), false, flush) && !transferred);
    std::strcpy(message.text, "Hello!");
    assert(drawer.setWidgetLabel(message));
    assert(display.draw(drawer, drawer.snapshot(), scratch.data(), sizeof(scratch), false, flush));
    assert(lcd != ready && transferred > 0 && transferred < lcd.size());
    std::printf("Widget pixels Ready=%08lx Hello=%08lx modified=%u/%zu\n",
                static_cast<unsigned long>(readyCrc), static_cast<unsigned long>(crc()), transferred,
                lcd.size());
    std::strcpy(message.text, "Ready");
    assert(drawer.setWidgetLabel(message));
    assert(display.draw(drawer, drawer.snapshot(), scratch.data(), sizeof(scratch), false, flush) &&
           lcd == ready);
    auto scrollArea = add(SC_WIDGET_SCROLL_REGION, 0, {0, 40, 140, 110}, 0xffff, "");
    add(SC_WIDGET_BUTTON, scrollArea.id, {0, 0, 140, 38}, 0xdefb, "");
    assert(display.draw(drawer, drawer.snapshot(), scratch.data(), sizeof(scratch), false, flush));
    display.beginScroll(30, 110);
    assert(display.moveScroll(30, 70) == 1);
    assert(display.moveScroll(30, 30) == 1);
    assert(display.endScroll());
    display.beginScroll(240, 100);
    assert(display.moveScroll(240, 50) == 0 && !display.endScroll());
    display.beginScroll(20, 50);
    assert(display.moveScroll(60, 51) == 0 && !display.endScroll());
    drawer.closeMain(screen.handle);
    assert(drawer.setMain(screen) && screen.handle != message.session);
    assert(!drawer.setWidgetLabel(message) && !display.button(screen.handle, 160, 26));
    sc_widget invalid{screen.handle, 0, 42, SC_WIDGET_BUTTON, 0xffff, {0, 0, 12, 12}, {}};
    assert(drawer.createWidget(invalid) == SC_INVALID);
    for (unsigned i = 0; i < SC_WIDGET_LIMIT; ++i)
        add(SC_WIDGET_CONTAINER, 0, {0, 0, 12, 12}, 0xffff, "");
    invalid.parent = 0;
    assert(drawer.createWidget(invalid) == SC_LIMIT);
    display.reset();
    assert(!display.session());

    drawer.closeMain(screen.handle);
    assert(drawer.setMain(screen));
    auto slider = add(SC_WIDGET_SLIDER, 0, {12, 60, 296, 52}, 50, "");
    assert(display.draw(drawer, drawer.snapshot(), scratch.data(), sizeof(scratch), false, flush));
    auto drag = [&](widgets::Display::Drag phase, int x, bool enabled = true) {
        return display.slide(phase, x, 80, enabled);
    };
    auto base = uint32_t(SC_WIDGET_SLIDE_BASE + (slider.id << 8));
    assert(drag(widgets::Display::Drag::begin, 160) == base + 50);
    assert(drag(widgets::Display::Drag::move, 160) == 0);
    assert(drag(widgets::Display::Drag::move, 24) == base);
    assert(drag(widgets::Display::Drag::end, 300) == base + 128 + 100);
    assert(drag(widgets::Display::Drag::move, 300) == 0);
    assert(!drag(widgets::Display::Drag::begin, 160, false));
    assert(drag(widgets::Display::Drag::begin, 24) == base);
    assert(drag(widgets::Display::Drag::move, 24, false) == base + 50);
    assert(!drag(widgets::Display::Drag::end, 25));
    assert(!display.button(screen.handle, 160, 80));
    auto label = add(SC_WIDGET_TEXT, 0, {0, 0, 32, 32}, 0x1082, "日");
    for (const auto& glyph : fontSamples) {
        std::snprintf(label.text, sizeof(label.text), "%s", glyph.text);
        assert(drawer.setWidgetLabel(label));
        assert(display.draw(drawer, drawer.snapshot(), scratch.data(), sizeof(scratch), false, flush));
        bool matched = false;
        for (unsigned y = 0; y + glyph.height <= 32; ++y) {
            for (unsigned x = 0; x + glyph.width <= 32; ++x) {
                bool same = true;
                for (unsigned row = 0; row < glyph.height; ++row)
                    for (unsigned col = 0; col < glyph.width; ++col) {
                        const bool ink = glyph.rows[row] & (1u << (glyph.width - col - 1));
                        same &= (lcd[(y + row) * 320 + x + col] == 0x1082) == ink;
                    }
                matched |= same;
            }
        }
        assert(matched);
        auto custom = drawer.snapshot();
        std::snprintf(custom.view.text, sizeof(custom.view.text), "%s", glyph.text);
        std::array<uint16_t, 320 * 14> lines{};
        expression::drawDrawer({lines.data(), 320, 14, 320, 0, 60}, custom);
        for (unsigned y = 0; y < glyph.height; ++y)
            for (unsigned x = 0; x < glyph.width; ++x) {
                const bool ink = glyph.rows[y] & (1u << (glyph.width - x - 1));
                assert((lines[y * 320 + 12 + x] == 0xffff) == ink);
            }
    }
    drawer.closeMain(screen.handle);
    assert(drawer.setMain(screen));
    auto key = add(SC_WIDGET_PASSWORD, 0, {0, 56, 320, 140}, 0, "");
    assert(display.draw(drawer, drawer.snapshot(), scratch.data(), sizeof(scratch), false, flush));
    auto press = [&](int x, int y) {
        uint16_t ready{};
        assert(display.keyboardPointer(true, x, y, true, ready));
        assert(display.keyboardPointer(false, x, y, true, ready));
        return ready;
    };
    press(45, 94);
    char privateText[65]{};
    assert(drawer.takePassword(screen.handle, key.id, privateText) && privateText[0] && !privateText[1]);
    assert(display.draw(drawer, drawer.snapshot(), scratch.data(), sizeof(scratch), false, flush));
    const auto typed = lcd;
    drawer.closeMain(screen.handle);
    assert(!drawer.takePassword(screen.handle, key.id, privateText));
    assert(drawer.setMain(screen));
    key = add(SC_WIDGET_PASSWORD, 0, {0, 56, 320, 140}, 0, "");
    assert(display.draw(drawer, drawer.snapshot(), scratch.data(), sizeof(scratch), false, flush));
    press(76, 94);
    assert(display.draw(drawer, drawer.snapshot(), scratch.data(), sizeof(scratch), false, flush));
    assert(std::equal(typed.begin() + 320 * 56, typed.begin() + 320 * 82, lcd.begin() + 320 * 56));
    assert(press(297, 181) == key.id);
    assert(drawer.takePassword(screen.handle, key.id, privateText) && privateText[0] == 'w');
    drawer.closeMain(screen.handle);
    assert(drawer.setMain(screen));
    key = add(SC_WIDGET_PASSWORD, 0, {0, 56, 320, 140}, 0, "");
    assert(display.draw(drawer, drawer.snapshot(), scratch.data(), sizeof(scratch), false, flush));
    for (unsigned i = 0; i < 10; ++i)
        press(((7 + 4 * i) * 320 + 26) / 52, 94);
    assert(drawer.takePassword(screen.handle, key.id, privateText) &&
           !std::strcmp(privateText, "qwertyuiop"));
}
