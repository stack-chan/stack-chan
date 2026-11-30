#include "../../sdk/include/stackchan/balloon_abi.h"
#include "../../sdk/include/stackchan/camera_abi.h"
#include "../../sdk/include/stackchan/input_abi.h"
#include "../../sdk/include/stackchan/localization_abi.h"
#include "../../sdk/include/stackchan/mod_abi.h"
#include "../../sdk/include/stackchan/preference_abi.h"
#include "../../sdk/include/stackchan/widget_abi.h"
#include "stackchan/localization.hpp"
#include "stackchan/mod_loader.hpp"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <string>
#include <vector>
struct Host {
    uint32_t session{}, serial{}, delay{}, mood{};
    bool head = true, camera = true;
    unsigned colors{}, rainbows{}, off{}, torque{}, reads{}, writes{}, inputEnabled{}, released{}, captures{},
        cameraClosed{}, motion{};
    uint32_t pendingScreen{};
    unsigned locale = SC_EN;
    std::string savedLanguage;
    std::vector<sc_widget> nodes;
    std::string screen, balloon, effect, face, hand, said;
    std::map<std::string, unsigned> actions;
    sc_input_event input{};
    static int32_t call(void* self, uint32_t op, uint8_t* data, uint32_t n) {
        return static_cast<Host*>(self)->process(op, data, n);
    }
    int32_t process(uint32_t op, uint8_t* data, uint32_t n) {
        auto number = [&](uint32_t v) { std::memcpy(data, &v, 4); };
        auto get = [&] {
            uint32_t v;
            std::memcpy(&v, data, 4);
            return v;
        };
        auto text = [&] { return std::string(reinterpret_cast<const char*>(data), n); };
        switch (op) {
        case SC_MAIN_OPEN: {
            auto& view = *reinterpret_cast<sc_mini_app_view*>(data);
            session = view.handle = ++serial;
            screen = view.text;
            nodes.clear();
            break;
        }
        case SC_MAIN_CLOSE:
            if (get() == session)
                session = 0;
            break;
        case SC_MAIN_CURRENT:
            number(session);
            break;
        case SC_MAIN_TEXT:
            screen = reinterpret_cast<sc_mini_app_view*>(data)->text;
            break;
        case SC_MAIN_CANVAS:
            assert(get() == session);
            break;
        case SC_SCHEDULE:
            delay = get();
            break;
        case SC_LOCALIZE:
            return stackchan::expression::localizedMessage(data, n);
        case SC_LOCALE_GET:
            number(locale);
            break;
        case SC_LOCALE_SET:
            locale = unsigned(stackchan::expression::normalizeLocale(text()));
            break;
        case SC_WIDGET_SCHEDULE: {
            const auto& timer = *reinterpret_cast<const sc_widget_delay*>(data);
            assert(timer.session == session && timer.ms == 1);
            pendingScreen = session;
            break;
        }
        case SC_WIDGET_CREATE: {
            auto& node = *reinterpret_cast<sc_widget*>(data);
            assert(node.session == session && !node.id && node.parent <= nodes.size() &&
                   nodes.size() < SC_WIDGET_LIMIT);
            node.id = uint16_t(nodes.size() + 1);
            nodes.push_back(node);
            break;
        }
        case SC_PREF_SET: {
            auto& pref = *reinterpret_cast<sc_preference*>(data);
            assert(std::string(pref.domain) == "ui" && std::string(pref.key) == "language" &&
                   pref.kind == SC_PREF_TEXT);
            savedLanguage.assign(reinterpret_cast<char*>(data + sizeof(pref)), pref.length);
            break;
        }
        case SC_CAMERA_AVAILABLE:
            number(camera);
            break;
        case SC_LIGHT_PRESENT:
            number(head);
            break;
        case SC_DRAWER_ADD: {
            auto& b = *reinterpret_cast<sc_drawer_button*>(data);
            assert(*b.label);
            actions[b.key] = b.action_id;
            break;
        }
        case SC_PREF_GET:
            return SC_UNAVAILABLE;
        case SC_INPUT_CAPS: {
            sc_input_caps caps{7, 7};
            std::memcpy(data, &caps, sizeof(caps));
            break;
        }
        case SC_INPUT_LISTEN:
        case SC_INPUT_RUN:
        case SC_DRAWER_CLOSE:
            break;
        case SC_LIGHT_RAINBOW:
            ++rainbows;
            break;
        case SC_LIGHT_OFF:
            ++off;
            break;
        case SC_INPUT_NEXT:
            std::memcpy(data, &input, sizeof(input));
            input = {};
            break;
        case SC_EMOTION:
            mood = get();
            break;
        case SC_EFFECT:
            effect = text();
            break;
        case SC_FACE_DESIGN:
            face = text();
            break;
        case SC_HAND:
            hand = text();
            break;
        case SC_SAY:
            said = text();
            break;
        case SC_BALLOON_SHOW:
            balloon.assign(reinterpret_cast<const char*>(data + sizeof(sc_balloon_header)),
                           n - sizeof(sc_balloon_header));
            break;
        case SC_BALLOON_HIDE:
            balloon.clear();
            break;
        case SC_TORQUE:
            torque = get();
            break;
        case SC_COLOR:
            ++colors;
            break;
        case SC_MOTION_LOOK_AWAY:
        case SC_MOTION_LOOK_AT:
            break;
        case SC_MOTION_GET_POSE:
            std::memset(data, 0, n);
            break;
        case SC_POSE:
            ++motion;
            break;
        case SC_AUDIO_ACQUIRE: {
            sc_budget b{};
            std::memcpy(&b, data, n);
            assert(b.bytes <= 24000);
            break;
        }
        case SC_AUDIO_INPUT:
            inputEnabled = get();
            break;
        case SC_AUDIO_READ:
            assert(inputEnabled);
            std::memset(data + 4, 0x36, n - 4);
            ++reads;
            break;
        case SC_AUDIO_WRITE:
            assert(!inputEnabled && n == 644);
            if (reads)
                assert(data[4] == 0x36);
            ++writes;
            break;
        case SC_AUDIO_DRAIN:
            break;
        case SC_AUDIO_RELEASE:
            ++released;
            break;
        case SC_CAMERA_CAPTURE: {
            auto& f = *reinterpret_cast<sc_camera_frame*>(data);
            f.token = 7;
            f.length = 160 * 120 * 2;
            ++captures;
            break;
        }
        case SC_CAMERA_READ: {
            auto& f = *reinterpret_cast<sc_camera_read*>(data);
            assert(f.token == 7);
            f.length = 2;
            break;
        }
        case SC_CAMERA_RELEASE_FRAME:
        case SC_CAMERA_STOP:
            ++cameraClosed;
            break;
        default:
            std::fprintf(stderr, "unexpected host call %u\n", op);
            return SC_INVALID;
        }
        return SC_OK;
    }
};
int main(int argc, char** argv) {
    assert(argc == 2);
    std::ifstream file(argv[1], std::ios::binary);
    std::vector<uint8_t> package{std::istreambuf_iterator<char>(file), {}};
    assert(package.size() > 20);
    Host h;
    stackchan::mod_loader::Module mod;
    assert(mod.open(package.data() + 20, package.size() - 20, Host::call, &h));
    auto dispatch = [&](unsigned e) {
        if (!mod.event(e)) {
            std::fprintf(stderr, "event %#x failed: %s\n", e, mod.error());
            std::exit(1);
        }
    };
    auto run = [&](unsigned event) {
        dispatch(event);
        while (h.pendingScreen) {
            auto owner = h.pendingScreen;
            h.pendingScreen = 0;
            if (owner == h.session)
                dispatch(SC_WIDGET_TIMEOUT);
        }
    };
    auto action = [&](const char* key) { run(SC_DRAWER_ACTION_BASE + h.actions.at(key)); };
    auto tap = [&](unsigned y) { run(SC_MAIN_TOUCH_BASE + (30 << 8) + y); };
    auto ticks = [&](unsigned n) {
        while (n--)
            run(SC_TIMER);
    };
    run(SC_LAUNCH);
    run(SC_CONTEXT_CREATED);
    assert(h.delay == 3000 && h.session);
    tap(52);
    ticks(1);
    auto find = [&](const char* name) {
        for (const auto& n : h.nodes)
            if (n.kind == SC_WIDGET_TEXT && std::string(n.text) == name)
                return n;
        std::fprintf(stderr, "missing settings label %s\n", name);
        std::abort();
    };
    auto button = [&](const char* name) {
        auto n = find(name);
        assert(n.parent && h.nodes.at(n.parent - 1).kind == SC_WIDGET_BUTTON);
        run(SC_WIDGET_TAP_BASE + n.parent);
    };
    find("Settings");
    find("Wi-Fi Settings");
    find("Volume");
    find("Time Zone");
    ticks(1);
    assert(h.actions.empty());
    button("Display Language");
    button("日本語");
    assert(h.locale == SC_JA && h.savedLanguage == "ja");
    find("表示言語");
    button("简体中文");
    assert(h.locale == SC_ZH_CN && h.savedLanguage == "zh-CN");
    find("显示语言");
    button("English");
    assert(h.locale == SC_EN && h.savedLanguage == "en");
    button("<");
    ticks(1);
    find("Settings");
    h.session = 0;
    run(SC_MAIN_CHANGED);
    ticks(1);
    assert(h.delay == 3000 && h.session && h.screen.find("Settings") != std::string::npos);
    ticks(8);
    assert(!h.session && h.actions.size() == 12 && h.delay == 20);
    action("toggleFace");
    tap(12 + 18);
    assert(h.face == "dog" && !h.session);
    action("cycleEmotion");
    tap(12);
    assert(h.mood == 3 && h.effect == "heart");
    h.input = {SC_IMU, SC_SHAKE};
    run(SC_INPUT_CHANGED);
    assert(h.mood == 7);
    ticks(250);
    assert(h.mood == 3);
    action("handAnimation");
    tap(12 + 36);
    assert(h.hand == "clap");
    action("toggleSpeech");
    assert(h.balloon == "Hello from Stack-chan");
    action("toggleSpeech");
    assert(h.balloon.empty());
    action("speakStackchan");
    assert(!h.said.empty());
    action("cameraPreview");
    ticks(17);
    assert(h.session && h.captures == 1 && h.cameraClosed == 2);
    ticks(250);
    assert(!h.session);
    action("servoTest");
    ticks(260);
    assert(h.motion == 5);
    action("playTone");
    ticks(22);
    assert(h.writes == 20 && h.released == 1);
    action("recordPlayback");
    ticks(203);
    assert(h.reads == 100 && h.writes == 120 && h.released == 2);
    action("toggleLED");
    action("toggleLED");
    assert(h.rainbows == 1 && h.off == 1);
    action("toggleColor");
    tap(36);
    assert(h.colors == 2);
    h.input = {SC_BUTTON, SC_BUTTON_C, 0, 0, 0, 1};
    run(SC_INPUT_CHANGED);
    ticks(1);
    assert(h.colors == 4);
    h.input = {SC_BUTTON, SC_BUTTON_A, 0, 0, 0, 1};
    run(SC_INPUT_CHANGED);
    ticks(2);
    assert(h.torque);
    action("toggleLookAround");
    assert(!h.torque);
    h.input = {SC_TOUCH_PANEL, SC_FORWARD_SWIPE, 500};
    run(SC_INPUT_CHANGED);
    h.input = {SC_TOUCH_PANEL, SC_BACKWARD_SWIPE, 900};
    run(SC_INPUT_CHANGED);
    ticks(265);
    assert(h.motion > 5 && !h.torque);
    run(SC_CLOSE);
    assert(h.delay == 0);
    h = Host{};
    h.head = h.camera = false;
    assert(mod.open(package.data() + 20, package.size() - 20, Host::call, &h));
    run(SC_LAUNCH);
    assert(!h.session && !h.delay);
    run(SC_CONTEXT_CREATED);
    tap(92);
    ticks(8);
    assert(h.actions.size() == 10 && !h.actions.count("toggleLED") && !h.actions.count("cameraPreview"));
    run(SC_CLOSE);
    std::puts("PASS ordinary default behavior SCMOD: launch, menu, expression, inputs, camera, servo, 880Hz "
              "tone and two-second PCM echo");
}
