#include "../main/main_view.hpp"
#include "../main/face_damage.hpp"
#include "../main/stackchan_face_button.hpp"
#include "../main/stackchan_widgets.hpp"
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <cstring>
#include "stackchan/chat_audioio_abi.h"
#include <vector>

using namespace stackchan;

static void compareScreenLayers(int variant) {
    using namespace expression;
    DrawerSnapshot menu;
    menu.avatarEnabled = true;
    menu.batteryPercent = 75;
    menu.faceButton = {1, 70, 28, 145, 38, 0x3412, 0x4532, 0xffff, "Menu"};
    if (variant) {
        menu.hour = 23;
        menu.minute = 59;
        menu.appCount = menu.activeHandle = 1;
        menu.apps[0].handle = 1;
        std::strcpy(menu.apps[0].title, "Settings");
        menu.chatState = variant == 1 ? SC_CHAT_UI_CONNECTING : SC_CHAT_UI_SPEAKING;
        menu.chatMeter = 13;
        menu.pressedBarButton = variant == 1 ? FaceBarButton::menu : FaceBarButton::apps;
        menu.count = 12;
        menu.pressed = 3;
        for (auto& item : menu.buttons) {
            std::strcpy(item.label, "Volume");
            std::strcpy(item.icon, "settings");
        }
        auto choices = std::make_unique<DrawerOptions>();
        choices->kind = SC_DRAWER_SWATCH;
        choices->count = 9;
        choices->options = std::make_unique<sc_drawer_option[]>(choices->count);
        for (unsigned i = 0; i < choices->count; ++i) {
            auto& option = choices->options[i];
            option.has_color = true;
            option.color = 0x4000 + i;
            std::strcpy(option.label, "Color");
        }
        menu.items[2].spec.adopt(std::move(choices));
        menu.items[2].selected = 3;
        auto toggle = std::make_unique<DrawerOptions>();
        toggle->kind = SC_DRAWER_TOGGLE;
        menu.items[1].spec.adopt(std::move(toggle));
        menu.items[1].active = true;
        menu.scroll = 27;
        if (variant == 2)
            menu.drawerPage = 2;
        if (variant == 3)
            menu.drawerPage = int(menu.items.size());
    }
    widgets::FaceButtonDisplay button;
    views::MainView screen;
    BalloonLayout speech{}, caption{};
    speech.x = 17;
    speech.y = 20;
    speech.width = 220;
    speech.height = 67;
    speech.text[0] = 'A';
    speech.lines[0] = {0, 1, 39};
    speech.lineCount = 1;
    caption = speech;
    caption.x = 123;
    caption.y = 58;
    caption.lines[0].y = 78;
    caption.tail = SC_BALLOON_BOTTOM_RIGHT;

    constexpr int stride = 324;
    auto fill = [](Surface s) {
        for (int y = 0; y < s.height; ++y)
            std::fill_n(s.pixels + y * s.stride, s.width, 0x0404);
    };
    for (auto kind : {ScreenKind::face, ScreenKind::main, ScreenKind::launcher, ScreenKind::app}) {
        menu.screen = kind;
        button.update(menu);
        for (bool bar : {false, true}) {
            menu.appBarVisible = bar;
            for (int edge : {int(drawerHiddenX), 225, int(drawerOpenX)}) {
                menu.drawerEdge = edge;
                menu.opened = edge == drawerOpenX;
                screen.layout(menu, speech, &caption, false);
                std::vector<uint16_t> expected(stride * 240, 0x4567), actual = expected;
                Surface frame{expected.data(), 320, 240, stride};
                fill(frame);
                if (kind == ScreenKind::face) {
                    drawBalloon(frame, speech, {});
                    drawBalloon(frame, caption, {});
                }
                button.compose(frame, menu.faceButton);
                drawDrawer(frame, menu);
                for (int y = 0; y < 240; y += 13) {
                    Surface band{actual.data() + y * stride, 320, std::min(13, 240 - y), stride, 0, y};
                    screen.paint(band, menu, DrawerUpdate::full, speech, &caption, {}, fill,
                                 [&](Surface s) { button.compose(s, menu.faceButton); }, [](Surface) {});
                }
                assert(actual == expected);
                if (menu.opened && kind == ScreenKind::face) {
                    std::fill(actual.begin(), actual.end(), 0x4567);
                    Surface dst{actual.data(), 320, 240, stride};
                    screen.paint(dst, menu, DrawerUpdate::faceOnly, speech, &caption, {}, fill,
                                 [&](Surface s) { button.compose(s, menu.faceButton); }, [](Surface) {});
                    screen.layoutPanel(menu);
                    screen.paintPanel(dst, menu);
                    assert(actual == expected);
                }
            }
        }
    }
}

static void testComponentHitTargets() {
    expression::DrawerModel model;
    sc_mini_app_view view{};
    assert(model.setMain(view));
    sui_request request{SUI_VERSION, SUI_CREATE, 0, {}};
    auto& node = request.node;
    node.component = SUI_CONTAINER;
    node.session = view.handle;
    node.layout = SUI_ROW;
    node.padding = 4;
    node.gap = 8;
    node.bounds = {8, 6, 96, 44};
    assert(model.applyUI(request) == SC_OK);
    const auto parent = node.id;
    for (unsigned i = 0; i < 3; ++i) {
        node = {};
        node.session = view.handle;
        node.parent = parent;
        node.component = SUI_BUTTON;
        node.bounds = {0, 0, 40, 32};
        assert(model.applyUI(request) == SC_OK);
    }
    widgets::Display display;
    std::vector<uint16_t> buffer(320 * 8);
    auto sink = [](expression::Surface) {};
    assert(display.draw(model, model.snapshot(), buffer.data(), buffer.size() * sizeof(uint16_t), true, sink));
    assert(display.button(view.handle, 12, 10) == 2);
    assert(display.button(view.handle, 55, 10) == 0);
    assert(display.button(view.handle, 60, 10) == 3);
    assert(display.button(view.handle, 108, 10) == 0); // clipped by parent
    assert(display.button(view.handle + 1, 12, 10) == 0);
}

static void checkFaceDamage() {
    using namespace expression;
    views::FaceDamage damage;
    views::MainView view;
    DrawerSnapshot menu;
    BalloonLayout speech;
    views::FaceDamage::State state{1,1,0,{},Emotion{},{}};
    std::vector<uint16_t> lcd(320*240), reference(lcd.size()), buffer(320*16);
    std::string_view animation;
    uint32_t ms = 0;
    HandPairState tracked;
    auto step = [&](bool partial = true) {
        view.layout(menu,speech,nullptr,false);
        damage.update(menu,state,partial,animation,ms,tracked);
        auto paint = [&](Surface s, bool components) {
            auto face = [&](Surface dst) {
                if (components) {
                    damage.draw(dst);
                    return;
                }
                drawFace(dst,state.emotion,state.left,state.right,state.mouth,state.palette,state.motion);
                drawHandAnimation(dst,animation,ms,state.palette);
                drawHandPose(dst,tracked,state.palette);
            };
            auto empty = [](Surface) {};
            view.paint(s,menu,DrawerUpdate::full,speech,nullptr,state.palette,face,empty,empty);
        };
        std::fill(reference.begin(),reference.end(),state.palette.secondary);
        paint({reference.data(),320,240,320,0,0}, false);
        int written = 0;
        assert(damage.paint(buffer.data(), buffer.size(), [&](Surface s) { paint(s, partial); }, [&](Surface s) {
            for (int y=0; y<s.height; ++y)
                std::copy_n(s.pixels+y*s.stride,s.width,lcd.data()+(y+s.originY)*320+s.originX);
            written += s.width*s.height;
        }));
        assert(lcd == reference);
        return written;
    };
    assert(step() == 320*240);
    assert(step() == 0);
    state.mouth = 1;
    assert(step() < 320*44);
    state.left = state.right = 0;
    assert(step() < 320*10 && damage.region.count == 2);
    for (int i=0; i<=100; ++i) {
        state.left = i*.01f;
        state.right = 1-state.left;
        state.motion.breathOffset = (i%13)-6;
        state.motion.left.x = (i%3)-1;
        state.motion.right.y = 1-(i%3);
        state.emotion = Emotion(i%8);
        state.mouth = (i%11)*.1f;
        step();
    }
    state.palette = {0x4a9b, 0x627c};
    assert(step() == 320*240);
    state.mouth = .1f;
    step();
    state.mouth = .1001f;
    assert(step() > 0); // top rounds across a half-pixel boundary
    state.mouth = .1002f;
    assert(step() == 0);
    for (auto name : {"clap", "thinking", "rock-paper-scissors"}) {
        animation = name;
        for (ms = 0; ms < 3200; ms += 40) {
            step();
            assert(step() == 0);
        }
    }
    animation = {};
    assert(step() > 0);
    tracked.left = HandState{HandShape::open,{160,148},0};
    assert(step() == 88*88);
    // A mouth repaint behind a stationary hand must recompose both layers.
    state.mouth = .9f;
    assert(step() > 0);
    tracked.left->rotation = .01f;
    assert(step() == 0);
    tracked.left->rotation = 1;
    assert(step() == 88*88);
    tracked.right = HandState{HandShape::peace,{150,140},0};
    step();
    animation = "clap";
    step();
    tracked.left->position = {5,10};
    step();
    tracked = {};
    animation = {};
    step();
    menu.appCount = 1;
    assert(step() == 320*44);
    menu.appBarVisible = false;
    step();
    state.palette.secondary = 0x1234;
    assert(step() == 320*240);
    assert(step(false) == 320*240);
    assert(step() == 320*240);
}

int main(int argc, char**) {
    checkFaceDamage();
    testComponentHitTargets();
    for (int variant = 0; variant < 4; ++variant)
        compareScreenLayers(variant);
    expression::DrawerModel model;
    sc_mini_app_view view{};
    assert(model.setMain(view));
    auto mount = [&](sui_node& node) {
        node.component = sc_component(node.kind);
        sui_request req{SUI_VERSION, SUI_CREATE, 0, node};
        assert(model.applyUI(req) == SC_OK);
        node = req.node;
    };
    sc_widget parent{view.handle, 0, 0, SC_WIDGET_CONTAINER, 0x0123, {10, 8, 150, 100}, {}};
    mount(parent);
    sc_widget button{view.handle, 0, parent.id, SC_WIDGET_BUTTON, 0x4321, {-8, 4, 60, 36}, {}};
    mount(button);
    sc_widget slider{view.handle, 0, parent.id, SC_WIDGET_SLIDER, 50, {0, 48, 124, 36}, {}};
    mount(slider);

    sui_request update{SUI_VERSION, SUI_SET, SUI_VALUE, slider};
    update.version++;
    assert(model.applyUI(update) == SC_INVALID);
    update.version = SUI_VERSION;
    update.node.session++;
    assert(model.applyUI(update) == SC_INVALID);
    update.node.session = view.handle;
    assert(model.applyUI(update) == SC_OK);
    widgets::Display display;
    std::vector<uint16_t> pixels(320 * 7), lcd(320 * 240);
    unsigned transfers = 0;
    auto flush = [&](expression::Surface band) {
        ++transfers;
        for (int y = 0; y < band.height; ++y)
            std::copy_n(band.pixels + y * band.stride, band.width,
                        lcd.data() + (band.originY + y) * 320 + band.originX);
    };
    auto draw = [&](bool force = false) {
        transfers = 0;
        assert(display.draw(model, model.snapshot(), pixels.data(), pixels.size() * sizeof(uint16_t), force, flush));
        if (argc > 1)
            std::fwrite(lcd.data(), sizeof(uint16_t), lcd.size(), stdout);
        return transfers;
    };
    assert(draw() > 1);
    assert(lcd[(display.originY() + 72) * 320 + 72] == 0xffff);
    assert(lcd[(display.originY() + 72) * 320 + 36] == 0x45fd);
    assert(draw() == 0);
    assert(display.button(view.handle, 9, 14) == 0);
    assert(display.button(view.handle, 10, 14) == button.id);
    using Drag = widgets::Display::Drag;
    assert(display.buttonPointer(Drag::begin, 20, 22, true) == 0);
    assert(draw() > 0);
    assert(display.buttonPointer(Drag::end, 20, 22, true) == button.id);
    assert(draw() > 0);
    assert(display.slide(Drag::begin, 22, 72, true) == SC_WIDGET_SLIDE_BASE + (slider.id << 8));
    assert(draw() > 0);
    assert(display.slide(Drag::end, 122, 72, true) == SC_WIDGET_SLIDE_BASE + (slider.id << 8) + 128 + 100);
    assert(draw() > 0);
    const auto partial = lcd;
    assert(draw(true) > 1);
    assert(lcd == partial);
}
