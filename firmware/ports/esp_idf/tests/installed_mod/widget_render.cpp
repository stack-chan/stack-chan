#include "stackchan/timezone.hpp"
#include "stackchan_approval_view.hpp"
#include "stackchan_face_button.hpp"
#include "stackchan_password_keys.hpp"
#include "stackchan_usb_caption.hpp"
#include "stackchan_widgets.hpp"
#include "ui_font_samples.hpp"
#include <algorithm>
#include <array>
#include <cassert>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <thread>
#include <vector>
#include <zlib.h>
using namespace stackchan;

void settingsFrame(const char* path, const char* locale, const char* output, int pressX, int pressY) {
    expression::DrawerModel model;
    model.setLocale(expression::normalizeLocale(locale));
    sc_mini_app_view screen{};
    assert(model.setMain(screen));
    std::ifstream input(path, std::ios::binary);
    sc_widget node;
    bool password = false;
    std::vector<sc_widget> flatButtons;
    while (input.read(reinterpret_cast<char*>(&node), sizeof(node))) {
        const auto id = node.id;
        password |= node.kind == SC_WIDGET_PASSWORD;
        node.session = screen.handle;
        node.id = 0;
        assert(model.createWidget(node) == SC_OK && node.id == id);
        if (node.kind == SC_WIDGET_FLAT_BUTTON && node.bounds.width > 32)
            flatButtons.push_back(node);
    }
    assert(input.eof() && !input.gcount());
    widgets::Display display;
    std::array<uint16_t, 320 * 30> scratch{};
    std::array<uint16_t, 320 * 240> lcd{};
    auto flush = [&](expression::Surface s) {
        for (int y = 0; y < s.height; ++y)
            std::copy_n(s.pixels + y * s.stride, s.width, lcd.data() + (s.originY + y) * 320 + s.originX);
    };
    assert(display.draw(model, model.snapshot(), scratch.data(), sizeof(scratch), true, flush));
    for (const auto& button : flatButtons) {
        auto x = button.bounds.x + 8, y = button.bounds.y + 8;
        using Drag = widgets::Display::Drag;
        assert(display.button(screen.handle, x, y) == button.id);
        display.buttonPointer(Drag::begin, x, y, true);
        display.buttonPointer(Drag::move, x + 4, y + 8, true);
        assert(display.buttonPointer(Drag::end, x + 4, y + 8, true) == button.id);
        display.buttonPointer(Drag::begin, x, y, true);
        display.buttonPointer(Drag::move, x + 5, y + 8, true);
        assert(!display.buttonPointer(Drag::end, x, y, true));
    }
    if (password) {
        std::this_thread::sleep_for(std::chrono::milliseconds(980));
        assert(display.draw(model, model.snapshot(), scratch.data(), sizeof(scratch), false, flush));
    }
    if (pressX >= 0 && pressY >= 0) {
        assert(display.button(screen.handle, pressX, pressY));
        display.buttonPointer(widgets::Display::Drag::begin, pressX, pressY, true);
        assert(display.draw(model, model.snapshot(), scratch.data(), sizeof(scratch), true, flush));
    }
    std::ofstream file(output, std::ios::binary);
    file.write(reinterpret_cast<const char*>(lcd.data()), sizeof(lcd));
    assert(file.good());
}

void startupFrameContract(expression::DrawerModel& model) {
    widgets::Display display;
    std::array<uint16_t, 320 * 30> scratch{};
    std::array<uint16_t, 320 * 240> lcd{};
    auto flush = [&](expression::Surface band) {
        for (int y = 0; y < band.height; ++y)
            std::copy_n(band.pixels + y * band.stride, band.width,
                        lcd.data() + (band.originY + y) * 320 + band.originX);
    };
    assert(display.draw(model, model.snapshot(), scratch.data(), sizeof(scratch), true, flush));
    assert(display.originY() == 0);
    const auto background = lcd.front();
    assert(background != 0 && lcd.back() == background);
    const auto brandBegin = lcd.begin() + 66 * 320, brandEnd = lcd.begin() + 108 * 320;
    assert(std::all_of(lcd.begin(), brandBegin, [=](uint16_t pixel) { return pixel == background; }));
    assert(std::any_of(brandBegin, brandEnd, [=](uint16_t pixel) { return pixel != background; }));
}

static void approvalScreenContract() {
    expression::DrawerModel model;
    widgets::Display display;
    usb::ApprovalView view(&model);
    conversation::ApprovalQueue queue;
    const std::string body(340, 'x');
    assert(queue.request({"one", "確認", "要約本文", body, true}));
    assert(queue.request({"two", "次の要求", "二件目", "詳細本文"}));
    std::array<uint16_t, 320 * 30> scratch{};
    std::array<uint16_t, 320 * 240> lcd{};
    auto flush = [&](expression::Surface band) {
        for (int y = 0; y < band.height; ++y)
            std::copy_n(band.pixels + y * band.stride, band.width,
                        lcd.begin() + (band.originY + y) * 320 + band.originX);
    };
    auto draw = [&] {
        view.update(queue);
        assert(display.draw(model, model.snapshot(), scratch.data(), sizeof(scratch), true, flush));
        queue.displayed(view.revision());
    };
    auto compare = [&](uint32_t expected) {
        auto actual = crc32(0, reinterpret_cast<const Bytef*>(lcd.data()), sizeof(lcd));
        if (actual != expected)
            std::fprintf(stderr, "Approval frame %08lx expected %08x\n", actual, expected);
        assert(actual == expected);
    };
    draw();
    compare(0xff4e1f52);
    const auto first = view.session();
    const auto accept = display.button(first, 232, 202);
    const auto detail = display.button(first, 130, 202);
    assert(accept && detail && accept != detail);
    assert(lcd[192 * 320 + 220] == 0x1082 && lcd[200 * 320 + 224] == 0x464f);
    using Drag = widgets::Display::Drag;
    display.buttonPointer(Drag::begin, 232, 202, true);
    draw();
    assert(lcd[200 * 320 + 224] == 0x31a7);
    display.buttonPointer(Drag::move, 241, 202, true);
    assert(!display.buttonPointer(Drag::end, 232, 202, true));
    assert(view.tap(queue, first, SC_WIDGET_TAP_BASE + detail));
    draw();
    compare(0x6cc3cbd6);
    expression::WidgetTree tree;
    assert(model.copyWidgets(view.session(), view.widgets(), tree));
    assert(std::strlen(tree.text(3)) > 64 && std::string(tree.text(4)) == "詳細 1/2");
    assert(!view.tap(queue, first, SC_WIDGET_TAP_BASE + accept));
    assert(view.tap(queue, view.session(), SC_WIDGET_TAP_BASE + display.button(view.session(), 130, 202)));
    draw();
    compare(0xd8cb3c86);
    assert(model.copyWidgets(view.session(), view.widgets(), tree) && std::string(tree.text(4)) == "詳細 2/2");
    assert(view.tap(queue, view.session(), SC_WIDGET_TAP_BASE + display.button(view.session(), 232, 202)));
    draw();
    compare(0xd76778b9);
    assert(queue.active()->decision == conversation::ApprovalDecision::approve);
    assert(display.button(view.session(), 232, 202) == 0);
    queue.resolve("one");
    draw();
    compare(0xc7c0825c);
    assert(model.copyWidgets(view.session(), view.widgets(), tree) && std::string(tree.text(3)) == "二件目");
    queue.suspend("two");
    draw();
    compare(0xfb4f0f5a);
    assert(!display.button(view.session(), 130, 202));
    queue.resolve("two");
    view.update(queue);
    assert(!model.currentMain());
}

static void fullScreenButtonContract() {
    approvalScreenContract();
    expression::DrawerModel drawer;
    widgets::Display display;
    sc_mini_app_view screen{};
    assert(drawer.setMain(screen));
    sc_widget background{screen.handle, 0, 0, SC_WIDGET_SCREEN_BACKGROUND, 0x1082, {0, 0, 320, 240}, {}};
    assert(drawer.createWidget(background) == SC_OK);
    sc_widget action{screen.handle, 0, 0, SC_WIDGET_ACTION_BUTTON, 0x2125, {8, 4, 148, 44}, {}};
    assert(drawer.createWidget(action) == SC_OK);
    drawer.tick(10);
    assert(drawer.snapshot().fullScreen && !drawer.snapshot().appBarVisible);
    std::array<uint16_t, 320 * 8> scratch{};
    std::array<uint16_t, 320 * 240> pixels{};
    auto draw = [&] {
        auto flush = [&](expression::Surface band) {
            assert(band.originY >= 0 && band.originY + band.height <= 240);
            for (int y = 0; y < band.height; ++y)
                std::copy_n(band.pixels + y * band.stride, band.width,
                            pixels.begin() + (y + band.originY) * 320 + band.originX);
        };
        assert(display.draw(drawer, drawer.snapshot(), scratch.data(), sizeof(scratch), false, flush));
    };
    draw();
    assert(display.originY() == 0 && pixels[4 * 320 + 8] == 0x1082 && pixels[12 * 320 + 30] == 0x2125);
    using Drag = widgets::Display::Drag;
    display.buttonPointer(Drag::begin, 30, 12, true);
    display.buttonPointer(Drag::move, 38, 12, true);
    draw();
    assert(pixels[12 * 320 + 30] == 0x31a7);
    display.buttonPointer(Drag::move, 39, 12, true);
    draw();
    assert(pixels[12 * 320 + 30] == 0x2125 && !display.buttonPointer(Drag::end, 30, 12, true));
    drawer.touchBegin(30, 12);
    display.buttonPointer(Drag::begin, 30, 12, true);
    assert(display.buttonPointer(Drag::end, 30, 12, true) == action.id);
    const auto hit = drawer.touchEnd(30, 12);
    assert(hit.mainSession == screen.handle && hit.event == SC_MAIN_TOUCH_BASE + (30 << 8) + 12);

    sc_widget region{screen.handle, 0, 0, SC_WIDGET_SCROLL_REGION, 1, {0, 126, 320, 114}, {}};
    assert(drawer.createWidget(region) == SC_OK);
    sc_widget row{screen.handle, 0, region.id, SC_WIDGET_LEVEL_ROW, 0, {0, 0, 320, 40}, "No networks"};
    assert(drawer.createWidget(row) == SC_OK);
    draw();
    auto sample = [&](int x, int y) { return pixels[y * 320 + x]; };
    assert(sample(315, 165) == 0x1082 && !display.button(screen.handle, 310, 146));
    assert(!drawer.widgetButton(screen.handle, row.id));
    std::snprintf(row.text, sizeof(row.text), "First");
    row.color = 3;
    assert(drawer.setWidgetLabel(row));
    draw();
    assert(display.button(screen.handle, 310, 146) == row.id && drawer.widgetButton(screen.handle, row.id));
    for (int i = 0; i < 4; ++i) {
        const int x = 10 + 6 * i, top = 150 - 4 * i;
        const uint16_t color = i < 3 ? 0xffff : 0x632d;
        assert(sample(x, top) == color && sample(x + 3, 154) == color);
        assert(sample(x, top - 1) == 0x2125 && sample(x + 4, 154) == 0x2125);
    }
    assert(sample(315, 165) == 0x31a7);
    display.beginScroll(180, 180);
    assert(!display.moveScroll(180, 173));
    assert(display.scrollEvent(display.moveScroll(180, 171)) == SC_WIDGET_PIXEL_SCROLL_ZERO + 9);
    assert(display.scrollEvent(display.moveScroll(180, 175)) == SC_WIDGET_PIXEL_SCROLL_ZERO - 4);
    assert(display.endScroll());
    display.buttonPointer(Drag::begin, 200, 140, true);
    display.buttonPointer(Drag::move, 200, 148, true);
    assert(!display.buttonPointer(Drag::end, 200, 140, true));
    row.color = 0;
    row.text[0] = 0;
    assert(drawer.setWidgetLabel(row));
    draw();
    assert(!display.button(screen.handle, 310, 146));
    for (int y = 126; y < 166; ++y)
        for (int x = 0; x < 320; ++x)
            assert(sample(x, y) == 0x1082);
}

void widgetRenderContract() {
    {
        expression::BalloonModel balloon;
        uint64_t revision{};
        expression::BalloonLayout state;
        auto compareCaption = [&](std::string_view caption, uint32_t expected) {
            assert(usb::showCaptionBalloon(balloon, caption));
            balloon.snapshot(revision, state);
            std::array<uint16_t, 284 * 24> body{};
            expression::drawBalloon({body.data(), 284, 24, 284, 18, 202}, state, {0xffff, 0});
            assert(crc32(0, reinterpret_cast<const Bytef*>(body.data()), sizeof(body)) == expected);
        };
        compareCaption("first line\nsecond line", 0x5e8f66d3);
        compareCaption("A\tB", 0xd95cf04d);
        compareCaption("A\x01" "B", 0xd95cf04d);
        compareCaption("A\x7f" "B", 0xd95cf04d);
        compareCaption(std::string_view("A\0B", 3), 0x97976e24);
    }
    {
        expression::DrawerModel model;
        sc_face_button spec{0, 88, 168, 144, 40, 0x21a8, 0x134e, 0xffff, "押して話す"};
        assert(model.addFaceButton(spec) == SC_OK && spec.token);
        widgets::FaceButtonDisplay control;
        std::array<uint16_t, 320 * 240> frame;
        auto pixels = [&] {
            auto snapshot = model.snapshot();
            control.update(snapshot);
            frame.fill(0x0800);
            for (int y = 0; y < 240; y += 8)
                control.compose({frame.data() + 320 * y, 320, 8, 320, 0, y}, snapshot.faceButton);
            if (snapshot.faceButton.token) {
                uint32_t crc{};
                for (int y = spec.y; y < spec.y + spec.height; ++y)
                    crc = crc32(crc, reinterpret_cast<const Bytef*>(frame.data() + y * 320 + spec.x),
                                spec.width * 2);
                std::fprintf(stderr, "Original PTT overlay %08x, C++ %08x\n",
                             snapshot.faceButtonPressed ? 0x431a5f2d : 0x2371fd37, crc);
                assert(crc == (snapshot.faceButtonPressed ? 0x431a5f2du : 0x2371fd37u));
            }
        };
        pixels();
        assert(frame[168 * 320 + 87] == 0x0800 && frame[168 * 320 + 88] == 0x21a8);
        assert(frame[207 * 320 + 231] == 0x21a8 && frame[208 * 320 + 231] == 0x0800);
        assert(std::count(frame.begin(), frame.end(), 0xffff) > 20);
        assert(model.touchBegin(88, 168).event == SC_FACE_BUTTON_EVENT + 2 * spec.token + 1);
        pixels();
        assert(frame[168 * 320 + 88] == 0x134e);
        model.touchMove(4, 239);
        assert(model.touchEnd(4, 239).event == SC_FACE_BUTTON_EVENT + 2 * spec.token);
        pixels();
        assert(frame[168 * 320 + 88] == 0x21a8);
        model.touchBegin(100, 180);
        assert(model.removeFaceButton(spec.token));
        auto old = spec.token;
        spec.token = 0;
        assert(model.addFaceButton(spec) == SC_OK && spec.token != old);
        assert(!model.ownsFaceButton(old) && !model.touchEnd(100, 180).event);
        model.reset();
        pixels();
        assert(std::count(frame.begin(), frame.end(), 0x0800) == 320 * 240);
    }
    {
        expression::DrawerModel model;
        sc_mini_app_view screen{};
        assert(model.setMain(screen));
        sc_widget node{screen.handle, 0, 0, SC_WIDGET_IMAGE64, 0, {8, 4, 64, 64}, {}};
        assert(model.createWidget(node) == SC_OK);
        thumbnail::Image picture;
        std::fill_n(picture.pixels, 64 * 32, 0xf800);
        std::fill_n(picture.pixels + 64 * 32, 64 * 32, 0x001f);
        assert(model.setThumbnail(screen.handle, node.id, picture));
        widgets::Display display;
        std::array<uint16_t, 320 * 8> scratch{};
        std::array<uint16_t, 320 * 240> lcd{};
        auto flush = [&](expression::Surface band) {
            for (int y = 0; y < band.height; ++y)
                std::copy_n(band.pixels + y * band.stride, band.width,
                            lcd.data() + (y + band.originY) * 320 + band.originX);
        };
        assert(display.draw(model, model.snapshot(), scratch.data(), sizeof(scratch), true, flush));
        auto first = (display.originY() + 4) * 320 + 8;
        assert(lcd[first] == 0xf800 && lcd[first + 32 * 320] == 0x001f);
        model.closeMain(screen.handle);
        auto retired = screen.handle;
        assert(model.setMain(screen) && screen.handle != retired);
        assert(!model.setThumbnail(retired, node.id, picture));
    }
    fullScreenButtonContract();
    expression::DrawerModel drawer;
    constexpr int64_t utc = 1704139200; // 2024-01-01 20:00 UTC
    auto checkClock = [&](const char* id, int hour, int minute) {
        auto city = stackchan::timezone::index(id, std::strlen(id));
        const auto wall = stackchan::timezone::clock(utc, stackchan::timezone::cities[city].minutes);
        drawer.setStatus(wall.hour, wall.minute, 60);
        const auto status = drawer.snapshot();
        assert(status.hour == hour && status.minute == minute);
    };
    checkClock("delhi", 1, 30);
    checkClock("honolulu", 10, 0);
    checkClock("london", 20, 0);
    checkClock("unrecognized", 5, 0);
    assert(stackchan::timezone::clock(0, 330).hour == -1);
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
    assert(!drawer.setButtonColor({screen.handle, message.id, 0x31a7}));
    assert(!drawer.setButtonColor({screen.handle, 0, 0x31a7}));
    assert(!drawer.setButtonColor({screen.handle, SC_WIDGET_LIMIT + 1, 0x31a7}));
    assert(drawer.setButtonColor({screen.handle, back.id, 0x31a7}));
    assert(display.draw(drawer, drawer.snapshot(), scratch.data(), sizeof(scratch), false, flush));
    assert(lcd[5 * 320 + 25] == 0x31a7);
    assert(drawer.setButtonColor({screen.handle, back.id, 0xdefb}));
    assert(display.draw(drawer, drawer.snapshot(), scratch.data(), sizeof(scratch), false, flush));
    assert(lcd == ready);
    transferred = 0;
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
    auto child = add(SC_WIDGET_BUTTON, scrollArea.id, {0, 0, 140, 38}, 0xdefb, "");
    assert(!drawer.setScrollChildTop({screen.handle, back.id, -7}));
    assert(drawer.setScrollChildTop({screen.handle, child.id, -7}));
    assert(display.draw(drawer, drawer.snapshot(), scratch.data(), sizeof(scratch), false, flush));
    // A child can overlap a button behind its viewport. Only the visible
    // part owns taps, and a scroll must restore the pixels it vacated.
    assert(display.button(screen.handle, 30, 39) == back.id);
    assert(display.button(screen.handle, 30, 40) == child.id);
    assert(display.button(screen.handle, 30, 70) == child.id);
    assert(display.button(screen.handle, 30, 71) == 0);
    assert(drawer.setScrollChildTop({screen.handle, child.id, 40}));
    assert(display.draw(drawer, drawer.snapshot(), scratch.data(), sizeof(scratch), false, flush));
    assert(lcd[60 * 320 + 30] == scrollArea.color && lcd[82 * 320 + 30] == child.color);
    assert(!display.button(screen.handle, 30, 60) && display.button(screen.handle, 30, 82) == child.id);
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
    assert(!drawer.setButtonColor({message.session, back.id, 0x31a7}));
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
    add(SC_WIDGET_CONTAINER, 0, {0, 40, 320, 156}, 0x1082, "");
    auto slider = add(SC_WIDGET_SLIDER, 0, {12, 98, 296, 52}, 50, "");
    assert(display.draw(drawer, drawer.snapshot(), scratch.data(), sizeof(scratch), false, flush));
    auto drag = [&](widgets::Display::Drag phase, int x, bool enabled = true) {
        return display.slide(phase, x, 124, enabled);
    };
    auto checkSlider = [&](unsigned percent) {
        assert(display.draw(drawer, drawer.snapshot(), scratch.data(), sizeof(scratch), false, flush));
        const int knob = 24 + int((272 * percent + 50) / 100);
        for (int y = 98; y < 150; ++y) {
            for (int x = 12; x < 308; ++x) {
                uint16_t color = 0x1082;
                if (y >= 122 && y < 126 && x >= 24 && x < 296)
                    color = x < knob ? 0x45fd : 0x4a8b;
                if (y >= 113 && y < 135 && x >= knob - 7 && x < knob + 7)
                    color = 0xffff;
                assert(lcd[y * 320 + x] == color);
            }
        }
    };
    auto base = uint32_t(SC_WIDGET_SLIDE_BASE + (slider.id << 8));
    checkSlider(50);
    assert(drag(widgets::Display::Drag::begin, 160) == base + 50);
    assert(drag(widgets::Display::Drag::move, 160) == 0);
    assert(drag(widgets::Display::Drag::move, 24) == base);
    checkSlider(0);
    assert(drag(widgets::Display::Drag::end, 300) == base + 128 + 100);
    checkSlider(100);
    assert(drag(widgets::Display::Drag::move, 300) == 0);
    assert(!drag(widgets::Display::Drag::begin, 160, false));
    assert(drag(widgets::Display::Drag::begin, 24) == base);
    assert(drag(widgets::Display::Drag::move, 24, false) == base + 50);
    assert(!drag(widgets::Display::Drag::end, 25));
    assert(drag(widgets::Display::Drag::begin, 94) == base + 26);
    slider.color = 35;
    assert(drawer.setWidgetSlider(slider));
    checkSlider(26);
    assert(drag(widgets::Display::Drag::move, 900, false) == base + 35);
    checkSlider(35);
    assert(!drag(widgets::Display::Drag::end, 900));
    assert(!display.button(screen.handle, 160, 124));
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
    const auto submit = add(SC_WIDGET_PLAIN_BUTTON, 0, {260, 185, 40, 10}, 0x2125, "");
    auto key = add(SC_WIDGET_PASSWORD, 0, {0, 0, 320, 188}, submit.id, "");
    auto draw = [&] {
        assert(display.draw(drawer, drawer.snapshot(), scratch.data(), sizeof(scratch), false, flush));
    };
    auto settle = [&](unsigned ms) {
        std::this_thread::sleep_for(std::chrono::milliseconds(ms));
        draw();
    };
    auto checkKeys = [&](uint32_t expected, bool expanded = false) {
        std::vector<uint16_t> keys(lcd.begin() + 24 * 320, lcd.begin() + 188 * 320);
        for (int row = 0; row < 3; ++row) {
            const int width = expanded ? 40 : 28;
            for (int col = 0; col < (row == 1 ? 9 : 10); ++col) {
                const int left = (row == 1 ? 22 : 6) + (expanded ? 3 : 0) + col * (width + 3);
                for (int y = 7 + row * 40; y < 37 + row * 40; ++y) {
                    int x = std::clamp(left + 2, 0, 320), end = std::clamp(left + width - 2, 0, 320);
                    std::fill(keys.begin() + 320 * y + x, keys.begin() + 320 * y + end, 0);
                }
            }
        }
        if (!expanded)
            for (int y = 127; y < 157; ++y)
                std::fill(keys.begin() + 320 * y + 275, keys.begin() + 320 * y + 311, 0);
        auto actual = crc32(0, reinterpret_cast<const Bytef*>(keys.data()), keys.size() * sizeof(uint16_t));
        std::printf("XS keyboard non-text pixels expected=%08x got=%08lx\n", expected, actual);
        assert(actual == expected);
    };
    auto press = [&](int x, int y) {
        uint16_t ready{};
        assert(display.keyboardPointer(true, x, y, true, ready));
        assert(display.keyboardPointer(false, x, y, true, ready));
        draw();
        return ready;
    };
    auto enterFirst = [&] {
        assert(!press(20, 46));
        settle(205);
        assert(!press(25, 46));
        settle(205);
    };
    char privateText[65]{};
    draw();
    // Row coordinates captured by seeking the original XS timeline on a 320x240 display.
    constexpr int positions[][5] = {
        {0, 244, 448, 652, 856},  {55, 172, 376, 580, 784}, {110, 121, 325, 529, 733},
        {165, 90, 294, 498, 702}, {220, 80, 284, 488, 692}, {250, 80, 284, 488, 692},
        {360, 80, 161, 365, 569}, {470, 80, 120, 324, 528}, {500, 80, 120, 324, 528},
        {610, 80, 120, 201, 405}, {720, 80, 120, 160, 364}, {750, 80, 120, 160, 364},
        {860, 80, 120, 160, 241}, {970, 80, 120, 160, 200}};
    for (const auto& at : positions)
        for (unsigned row = 0; row < 4; ++row)
            assert(80 + 40 * int(row) + widgets::PasswordKeys::rowOffset(row, at[0], 164) == at[1 + row]);
    const int top = 0;
    auto field = [&] {
        return std::vector<uint16_t>(lcd.begin() + top * 320, lcd.begin() + (top + 20) * 320);
    };
    settle(1000);
    checkKeys(0xcddc99e5);
    const auto blank = field();
    // Stable key interiors and separators sampled from the original XS password screen.
    for (int row = 0; row < 3; ++row) {
        int left = row == 1 ? 22 : 6;
        for (int col = 0; col < (row == 1 ? 9 : 10); ++col) {
            int x = left + 31 * col, y = 28 + 40 * row;
            assert(lcd[(y + 4) * 320 + x + 5] == 0xdedb);
            assert(lcd[(y + 4) * 320 + x + 28] == 0x5acb);
        }
    }
    for (int x : {12, 55, 236, 279})
        assert(lcd[154 * 320 + x] == 0x9cd3);
    assert(lcd[154 * 320 + 110] == 0xdedb);
    enterFirst();
    assert(drawer.takePassword(screen.handle, key.id, privateText) && std::string(privateText) == "q");
    const auto revealed = field();
    settle(330);
    const auto masked = field();
    assert(revealed != blank && masked != revealed && masked != blank);
    press(250, 166);
    assert(field() == blank);
    press(26, 166);
    checkKeys(0x6ac22143);
    enterFirst();
    assert(drawer.takePassword(screen.handle, key.id, privateText) && std::string(privateText) == "Q");
    settle(330);
    assert(field() == masked);
    press(74, 166);
    checkKeys(0x879d7232);
    enterFirst();
    press(160, 166);
    press(250, 166);
    assert(drawer.takePassword(screen.handle, key.id, privateText) && std::string(privateText) == "Q1");
    press(20, 46);
    settle(205);
    assert(!press(292, 166));
    settle(205);
    assert(press(292, 166) == key.id);
    press(74, 166);
    for (int i = 0; i < 10; ++i) {
        const int x = 20 + 31 * i;
        press(x, 46);
        settle(205);
        if (!i)
            checkKeys(0xcc52318d, true);
        press(x, 46);
        settle(205);
    }
    assert(drawer.takePassword(screen.handle, key.id, privateText) &&
           std::string(privateText) == "Q1qwertyuiop");
    const auto done = SC_WIDGET_TAP_BASE + submit.id;
    assert(!display.deferPasswordSubmit(screen.handle + 1, done));
    assert(display.deferPasswordSubmit(screen.handle, done));
    assert(display.deferPasswordSubmit(screen.handle, SC_WIDGET_TAP_BASE + key.id));
    settle(475);
    assert(!display.completedPasswordSubmit());
    settle(525);
    assert(display.completedPasswordSubmit() == uint32_t(done));
    display.acknowledgePasswordSubmit();
    assert(display.deferPasswordSubmit(screen.handle, done));
    assert(!display.completedPasswordSubmit());
    drawer.closeMain(screen.handle);
    assert(!drawer.takePassword(screen.handle, key.id, privateText));
    assert(drawer.setMain(screen));
    key = add(SC_WIDGET_PASSWORD, 0, {0, 0, 320, 188}, 0, "");
    draw();
    settle(200);
    assert(display.deferPasswordSubmit(screen.handle, SC_WIDGET_TAP_BASE + key.id));
    drawer.closeMain(screen.handle);
    assert(drawer.setMain(screen));
    add(SC_WIDGET_CONTAINER, 0, {0, 0, 320, 188}, 0, "");
    draw();
    settle(300);
    assert(!display.completedPasswordSubmit());
}
