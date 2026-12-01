#include "../../../host/runtime/sd_mod_menu.hpp"
#include "../../sdk/include/stackchan/balloon_abi.h"
#include "../../sdk/include/stackchan/camera_abi.h"
#include "../../sdk/include/stackchan/drawer_abi.h"
#include "../../sdk/include/stackchan/input_abi.h"
#include "../../sdk/include/stackchan/localization_abi.h"
#include "../../sdk/include/stackchan/mod_abi.h"
#include "../../sdk/include/stackchan/preference_abi.h"
#include "../../sdk/include/stackchan/widget_abi.h"
#include "stackchan/boot_wifi_abi.h"
#include "stackchan/localization.hpp"
#include "stackchan/mod_loader.hpp"
#include "stackchan/preference_ble_abi.h"
#include "stackchan/volume.hpp"
#include "stackchan/wifi_setup_abi.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>
struct Host {
    bool bootReadError{};
    bool behaviorStartError{};
    unsigned restarts{};
    sc_boot_wifi_status startupNet{0, SC_BOOT_WIFI_SKIPPED, 1, 0, 100, {}};
    unsigned bootRetries{}, bootOfflines{}, bootCloses{};
    uint32_t session{}, serial{}, delay{}, mood{};
    bool head = true, camera = true;
    unsigned colors{}, rainbows{}, off{}, torque{}, reads{}, writes{}, inputEnabled{}, released{}, captures{},
        cameraClosed{}, motion{};
    uint32_t pendingScreen{};
    unsigned locale = SC_EN;
    std::shared_ptr<stackchan::SdModMenu> sd = std::make_shared<stackchan::SdModMenu>();
    std::vector<std::string> files{};
    std::string installed;
    int listStatus = SC_OK, writeStatus = SC_OK;
    unsigned listCalls{}, writesToSd{}, sdCloses{};
    sc_wifi_status wifi{};
    unsigned joins{};
    bool prefAvailable{}, pollFails{};
    unsigned attempts{}, generation{}, active{}, polls{};
    std::vector<unsigned> closes;
    sc_pref_ble_status peer{};
    bool connect(unsigned owner) {
        if (!active || owner != active)
            return false;
        peer.connected = 1;
        return true;
    }
    std::string savedLanguage, savedVolume, savedZone, savedFace;
    bool busy{}, preview{}, leased{};
    unsigned previewFrames{}, previews{}, aborts{}, volumeWrites{};
    std::vector<sc_widget> nodes;
    std::string screen, balloon, effect, face, hand, said;
    std::map<std::string, unsigned> actions;
    std::map<std::string, sc_drawer_item> items;
    std::map<std::string, std::vector<sc_drawer_option>> options;
    sc_drawer_selection selection{};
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
        case SC_BOOT_WIFI_OPEN:
            startupNet.handle = 99;
            number(99);
            break;
        case SC_BOOT_WIFI_READ:
            assert(get() == startupNet.handle);
            if (bootReadError)
                return SC_IO;
            std::memcpy(data, &startupNet, sizeof(startupNet));
            break;
        case SC_BOOT_WIFI_RETRY:
            ++bootRetries;
            startupNet.state = SC_BOOT_WIFI_CONNECTING;
            startupNet.attempt = 1;
            break;
        case SC_BOOT_WIFI_OFFLINE:
            ++bootOfflines;
            startupNet.state = SC_BOOT_WIFI_SKIPPED;
            break;
        case SC_BOOT_WIFI_CLOSE:
            ++bootCloses;
            startupNet.handle = 0;
            break;
        case SC_STARTUP_RESTART:
            assert(get() && get() == session);
            ++restarts;
            break;
        case SC_WIFI_OPEN:
            wifi = {123, 1, SC_WIFI_IDLE, 0, 0};
            number(wifi.handle);
            break;
        case SC_WIFI_READ:
            assert(get() == wifi.handle);
            std::memcpy(data, &wifi, sizeof(wifi));
            break;
        case SC_WIFI_SCAN:
            wifi.state = SC_WIFI_SCANNING;
            ++wifi.revision;
            break;
        case SC_WIFI_CANCEL:
            wifi.state = SC_WIFI_IDLE;
            ++wifi.revision;
            break;
        case SC_WIFI_ROW: {
            auto& row = *reinterpret_cast<sc_wifi_row*>(data);
            assert(row.revision == wifi.revision && row.index < wifi.count);
            std::snprintf(row.name, sizeof(row.name), "Fixture%u", unsigned(row.index));
            row.secured = true;
            row.signal = -60 - int(row.index) * 10;
            break;
        }
        case SC_WIFI_CONNECT: {
            const auto& join = *reinterpret_cast<sc_wifi_connect*>(data);
            assert(join.index == 2 && join.screen == session &&
                   nodes.at(join.keyboard - 1).kind == SC_WIDGET_PASSWORD);
            ++joins;
            ++wifi.revision;
            wifi.state = SC_WIFI_CONNECTING;
            break;
        }
        case SC_WIFI_CLOSE:
            assert(get() == wifi.handle);
            wifi.handle = 0;
            break;
        case SC_SD_MOD_COUNT: {
            ++listCalls;
            uint32_t count{};
            const auto status = sd->refresh(
                [&](void* ctx, auto fn) {
                    for (const auto& name : files)
                        if (!fn(ctx, name.c_str()))
                            break;
                    return listStatus;
                },
                count);
            number(count);
            return status;
        }
        case SC_SD_MOD_NAME:
            return sd->row(*reinterpret_cast<sc_sd_mod_name*>(data));
        case SC_SD_MOD_CLOSE:
            ++sdCloses;
            sd->close();
            break;
        case SC_SD_MOD_INSTALL: {
            auto selected = sd->selected(data, n);
            assert(selected && installed.empty());
            ++writesToSd;
            if (writeStatus == SC_OK)
                installed = selected;
            return writeStatus;
        }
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
            assert(timer.session == session &&
                   (timer.ms == 1 || timer.ms == 40 || timer.ms == 120 || timer.ms == 200));
            if (timer.ms == 1 || timer.ms == 40)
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
        case SC_WIDGET_LABEL: {
            auto n = *reinterpret_cast<sc_widget*>(data);
            assert(n.session == session);
            std::memcpy(nodes.at(n.id - 1).text, n.text, sizeof(n.text));
            if (n.kind == SC_WIDGET_LEVEL_ROW) {
                assert(nodes.at(n.id - 1).kind == n.kind && n.color <= 4);
                nodes.at(n.id - 1).color = n.color;
                nodes.at(n.id - 1).bounds.y = n.bounds.y;
            }
            break;
        }
        case SC_WIDGET_BUTTON_COLOR: {
            sc_widget_button_color change{};
            assert(n == sizeof(change));
            std::memcpy(&change, data, n);
            assert(change.session == session && change.id && change.id <= nodes.size());
            auto& row = nodes.at(change.id - 1);
            assert(row.kind == SC_WIDGET_ROW_BUTTON);
            row.color = change.color;
            break;
        }
        case SC_WIDGET_SCROLL_CHILD_TOP: {
            sc_widget_child_top change{};
            assert(n == sizeof(change));
            std::memcpy(&change, data, n);
            assert(change.session == session);
            auto& child = nodes.at(change.id - 1);
            assert(child.parent && nodes.at(child.parent - 1).kind == SC_WIDGET_SCROLL_REGION);
            child.bounds.y = change.top;
            break;
        }
        case SC_WIDGET_SLIDER_VALUE: {
            auto n = *reinterpret_cast<sc_widget*>(data);
            nodes.at(n.id - 1).color = n.color;
            break;
        }
        case SC_PREF_SET: {
            auto& pref = *reinterpret_cast<sc_preference*>(data);
            if (std::string(pref.domain) == "time") {
                assert(std::string(pref.key) == "timezone" && pref.kind == SC_PREF_TEXT);
                savedZone.assign(reinterpret_cast<char*>(data + sizeof(pref)), pref.length);
                break;
            }
            if (std::string(pref.domain) == "tts" && std::string(pref.key) == "volume") {
                savedVolume.assign(reinterpret_cast<char*>(data + sizeof(pref)), pref.length);
                ++volumeWrites;
                break;
            }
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
        case SC_DRAWER_SET:
            if (!n) {
                items.clear();
                actions.clear();
            }
            break;
        case SC_DRAWER_ADD: {
            auto& b = *reinterpret_cast<sc_drawer_button*>(data);
            assert(*b.label);
            actions[b.key] = b.action_id;
            break;
        }
        case SC_DRAWER_ITEM_ADD: {
            if (behaviorStartError)
                return SC_BUSY;
            sc_drawer_item item{};
            assert(n >= sizeof(item));
            std::memcpy(&item, data, sizeof(item));
            assert(n == sizeof(item) + item.count * sizeof(sc_drawer_option));
            auto key = std::string(item.button.key);
            actions[key] = item.button.action_id;
            items[key] = item;
            auto& choices = options[key];
            choices.resize(item.count);
            if (item.count)
                std::memcpy(choices.data(), data + sizeof(item), item.count * sizeof(sc_drawer_option));
            break;
        }
        case SC_DRAWER_STATE: {
            sc_drawer_toggle update{};
            assert(n == sizeof(update));
            std::memcpy(&update, data, n);
            assert(items.at(update.key).kind == SC_DRAWER_TOGGLE);
            items.at(update.key).active = update.active;
            break;
        }
        case SC_DRAWER_SELECTION_READ:
            if (!selection.token || get() != selection.token)
                return SC_UNAVAILABLE;
            assert(n == sizeof(selection));
            std::memcpy(data, &selection, n);
            selection = {};
            break;
        case SC_PREF_GET: {
            auto& pref = *reinterpret_cast<sc_preference*>(data);
            if (std::string(pref.domain) == "ui" && std::string(pref.key) == "type" && !savedFace.empty()) {
                assert(n >= sizeof(pref) + savedFace.size() + 1);
                pref.kind = SC_PREF_TEXT;
                pref.length = savedFace.size();
                std::memcpy(data + sizeof(pref), savedFace.c_str(), savedFace.size() + 1);
                break;
            }
            if (std::string(pref.domain) == "time") {
                assert(std::string(pref.key) == "timezone" && n >= sizeof(pref) + savedZone.size() + 1);
                pref.kind = savedZone.empty() ? SC_PREF_MISSING : SC_PREF_TEXT;
                pref.length = savedZone.size();
                std::memcpy(data + sizeof(pref), savedZone.c_str(), savedZone.size() + 1);
                break;
            }
            if (std::string(pref.domain) != "tts" || savedVolume.empty())
                return SC_UNAVAILABLE;
            pref.kind = SC_PREF_TEXT;
            pref.length = savedVolume.size();
            std::memcpy(data + sizeof(pref), savedVolume.c_str(), savedVolume.size() + 1);
            break;
        }
        case SC_INPUT_CAPS: {
            sc_input_caps caps{7, 15};
            std::memcpy(data, &caps, sizeof(caps));
            break;
        }
        case SC_PREF_BLE_OPEN:
            assert(!active && !n);
            ++attempts;
            if (!prefAvailable)
                return SC_UNAVAILABLE;
            active = ++generation;
            peer = {};
            break;
        case SC_PREF_BLE_POLL:
            assert(active && n == sizeof(peer));
            ++polls;
            if (pollFails)
                return SC_IO;
            std::memcpy(data, &peer, n);
            break;
        case SC_PREF_BLE_CLOSE:
            assert(active && !n);
            closes.push_back(active);
            active = 0;
            break;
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
            if (busy || leased)
                return SC_BUSY;
            leased = true;
            preview = b.bytes == 5760;
            if (preview)
                ++previews;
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
        case SC_AUDIO_VOLUME: {
            float gain;
            std::memcpy(&gain, data, 4);
            assert(leased && gain == 1);
            break;
        }
        case SC_AUDIO_ABORT:
            assert(leased && preview);
            leased = preview = false;
            ++aborts;
            break;
        case SC_AUDIO_WRITE:
            if (preview) {
                assert(leased && n == 644 && get() == 16000);
                auto samples = reinterpret_cast<const int16_t*>(data + 4);
                assert(samples[0] == 0 && samples[4] > 0 && samples[8] == 0 && samples[12] < 0);
                for (unsigned i = 16; i < 320; ++i)
                    assert(samples[i] == samples[i % 16]);
                previewFrames += 320;
                break;
            }
            assert(!inputEnabled && n == 644);
            if (reads)
                assert(data[4] == 0x36);
            ++writes;
            break;
        case SC_AUDIO_DRAIN:
            break;
        case SC_AUDIO_RELEASE:
            assert(leased);
            leased = false;
            if (preview) {
                preview = false;
                break;
            }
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
    assert(argc == 2 || argc == 3 || argc == 4 || (argc == 5 && std::string(argv[4]) == "--boot"));
    for (unsigned i = 0; i <= 100; ++i) {
        char value[5];
        auto size = stackchan::volume::format(i, value);
        assert(stackchan::volume::percent(value, size) == int(i));
        assert(stackchan::volume::gain(128, i) == (128 * i + 50) / 100);
    }
    assert(stackchan::volume::percent("4e-1", 4) == 40 && stackchan::volume::percent("oops", 4) == 50);
    std::ifstream file(argv[1], std::ios::binary);
    std::vector<uint8_t> package{std::istreambuf_iterator<char>(file), {}};
    assert(package.size() > 20);
    Host h;
    if (argc >= 4)
        h.locale = unsigned(stackchan::expression::normalizeLocale(argv[3]));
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
    unsigned token = 0;
    auto select = [&](const char* key, const char* value) {
        h.selection = {++token, static_cast<uint16_t>(h.actions.at(key)), {}};
        std::snprintf(h.selection.value, sizeof(h.selection.value), "%s", value);
        run(SC_DRAWER_SELECTION_BASE + token);
        assert(!h.selection.token && !h.session);
    };
    auto ticks = [&](unsigned n) {
        while (n--)
            run(SC_TIMER);
    };
    run(SC_LAUNCH);
    run(SC_CONTEXT_CREATED);
    assert(h.delay == 3000 && h.session);

    auto find = [&](const char* name) {
        for (const auto& n : h.nodes)
            if ((sc_widget_is_label(n.kind) || n.kind == SC_WIDGET_LEVEL_ROW) && std::string(n.text) == name)
                return n;
        std::fprintf(stderr, "missing settings label %s\n", name);
        std::abort();
    };
    auto button = [&](const char* name) {
        if (std::string(name) == "<" || std::string(name) == "check") {
            for (const auto& item : h.nodes)
                if (sc_widget_is_button(item.kind) &&
                    std::string(item.text) == (std::string(name) == "<" ? "back" : "check")) {
                    run(SC_WIDGET_TAP_BASE + item.id);
                    return;
                }
        }
        auto n = find(name);
        if (n.kind == SC_WIDGET_LEVEL_ROW) {
            run(SC_WIDGET_TAP_BASE + n.id);
            return;
        }
        assert(n.parent && sc_widget_is_button(h.nodes.at(n.parent - 1).kind));
        run(SC_WIDGET_TAP_BASE + n.parent);
    };
    auto save = [&](const char* name) {
        std::ofstream frame(std::filesystem::path(argv[2]) / name, std::ios::binary);
        frame.write(reinterpret_cast<const char*>(h.nodes.data()), h.nodes.size() * sizeof(sc_widget));
        assert(frame.good());
    };
    if (argc == 5) {
        h.startupNet.state = SC_BOOT_WIFI_CONNECTING;
        ticks(1);
        save("connecting");
        h.startupNet.state = SC_BOOT_WIFI_CHOICE;
        h.startupNet.reason = SC_BOOT_WIFI_NOT_FOUND;
        ticks(1);
        save("not-found");
        for (const auto& n : h.nodes) {
            if (sc_widget_is_button(n.kind) && std::string(n.text) == "retry") {
                run(SC_WIDGET_TAP_BASE + n.id);
                break;
            }
        }
        ticks(1);
        h.startupNet.state = SC_BOOT_WIFI_CHOICE;
        h.startupNet.reason = SC_BOOT_WIFI_CLOCK_ERROR;
        std::memcpy(h.startupNet.server, "fixture.invalid", sizeof("fixture.invalid"));
        ticks(1);
        save("clock");
        h.bootReadError = true;
        ticks(1);
        save("startup-error");
        return 0;
    }
    if (argc == 3 && std::string(argv[2]) != "preference-exit") {
        const bool detached = std::string(argv[2]) == "boot-wifi-detached";
        const bool failed = std::string(argv[2]) == "startup-failure";
        const bool behaviorFailed = std::string(argv[2]) == "startup-behavior-failure";
        assert(detached || failed || behaviorFailed || std::string(argv[2]) == "boot-wifi");
        h.startupNet.state = SC_BOOT_WIFI_CONNECTING;
        ticks(1);
        find("Connecting to Wi-Fi (1/3)");
        if (failed || behaviorFailed) {
            h.bootReadError = failed;
            if (behaviorFailed) {
                h.behaviorStartError = true;
                h.startupNet.state = SC_BOOT_WIFI_ONLINE;
            }
            ticks(1);
            find("Startup failed");
            find(failed ? "Network connection" : "Behavior startup");
            find("Error");
            if (behaviorFailed) {
                const auto lists = h.listCalls;
                h.input = {SC_BUTTON, SC_BUTTON_POWER, 0, 0, 0, 1};
                run(SC_INPUT_CHANGED);
                ticks(1);
                assert(h.listCalls == lists + 1);
                button("<");
                button("<");
            } else {
                button("Restart");
                button("Restart");
            }
            assert(h.restarts == 1 && h.bootCloses == 1);
            const auto owner = h.session;
            h.session = ++h.serial;
            run(SC_MAIN_CHANGED);
            ticks(2);
            assert(h.session != owner && h.restarts == 1);
            return 0;
        }
        assert(std::none_of(h.nodes.begin(), h.nodes.end(),
                            [](const auto& n) { return sc_widget_is_button(n.kind); }));
        h.startupNet.attempt = 3;
        ticks(1);
        find("Connecting to Wi-Fi (3/3)");
        h.startupNet.state = SC_BOOT_WIFI_CHOICE;
        h.startupNet.reason = SC_BOOT_WIFI_NOT_FOUND;
        ticks(1);
        if (detached) {
            const auto old = h.session;
            auto retry = find("Retry");
            h.session = ++h.serial;
            assert(h.session != old);
            run(SC_MAIN_CHANGED);
            run(SC_WIDGET_TIMEOUT);
            run(SC_WIDGET_TAP_BASE + retry.parent);
            ticks(3);
            assert(h.bootCloses == 1 && !h.bootRetries && !h.bootOfflines && h.session != old);
            return 0;
        }
        button("Retry");
        assert(h.bootRetries == 1 && !h.bootOfflines);
        ticks(1);
        find("Connecting to Wi-Fi (1/3)");
        h.startupNet.state = SC_BOOT_WIFI_CHOICE;
        h.startupNet.reason = SC_BOOT_WIFI_CLOCK_ERROR;
        std::memcpy(h.startupNet.server, "fixture.invalid", sizeof("fixture.invalid"));
        ticks(1);
        find("fixture.invalid");
        button("Retry");
        ticks(1);
        h.startupNet.state = SC_BOOT_WIFI_CHOICE;
        std::string hostname;
        for (char c = 'a'; c < 'e'; ++c) {
            if (!hostname.empty())
                hostname += '.';
            hostname.append(62, c);
        }
        hostname.back() = 'z';
        assert(hostname.size() < sizeof(h.startupNet.server));
        std::copy_n(hostname.c_str(), hostname.size() + 1, h.startupNet.server);
        ticks(1);
        auto tailY = [&] {
            for (const auto& n : h.nodes) {
                const std::string text(n.text);
                if (sc_widget_is_label(n.kind) && !text.empty() && text.back() == 'z')
                    return n.bounds.y;
            }
            return int16_t(-100);
        };
        assert(tailY() == 72);
        run(SC_WIDGET_PIXEL_SCROLL_ZERO + 110);
        assert(tailY() == 60);
        run(SC_WIDGET_PIXEL_SCROLL_ZERO - 110);
        assert(tailY() == 72);
        button("Retry");
        ticks(1);
        h.startupNet.state = SC_BOOT_WIFI_CHOICE;
        h.startupNet.reason = SC_BOOT_WIFI_NOT_FOUND;
        h.startupNet.server[0] = 0;
        ticks(1);
        find("Retry");
        button("Offline");
        ticks(1);
        assert(h.bootOfflines == 1 && h.bootCloses == 1 && !h.session);
        return 0;
    }
    auto splashSettings = [&] {
        const char* titles[] = {"設定", "Settings", "设置"};
        auto settings = find(titles[h.locale]);
        assert(settings.parent && h.nodes.at(settings.parent - 1).bounds.x == 164);
        auto brand = find("Stack-chan[・＿・]");
        assert(brand.kind == SC_WIDGET_BRAND_TEXT && brand.bounds.y == 66 && brand.bounds.height == 42);
        button(titles[h.locale]);
        ticks(1);
    };
    if (argc == 3 && std::string(argv[2]) == "preference-exit") {
        auto leave = [&] {
            button("<");
            ticks(1);
            find("MODs");
        };
        splashSettings();
        find("Wi-Fi Settings");
        leave();
        assert(h.attempts == 1 && !h.polls && h.closes.empty());
        h.prefAvailable = true;
        for (unsigned owner = 1; owner <= 3; ++owner) {
            splashSettings();
            find("Wi-Fi Settings");
            assert(h.active == owner && !h.peer.connected);
            assert(!h.connect(owner - 1) && h.connect(owner));
            auto polls = h.polls;
            h.pollFails = owner == 2;
            ticks(1);
            assert(h.polls == polls + 1);
            if (h.pollFails)
                assert(!h.active && h.closes.size() == owner);
            else
                assert(h.active == owner && h.closes.size() == owner - 1);
            leave();
            assert(!h.active && !h.connect(owner));
            assert(h.closes.size() == owner && h.closes.back() == owner);
            h.pollFails = false;
        }
        assert(h.attempts == 4);
        std::puts("4 entries, 1 unavailable, 3 connected sessions, 1 poll failure, closes [1, 2, 3]");
        return 0;
    }
    if (argc == 2) {
        auto list = [&] { button("MODs"); };
        run(SC_WIDGET_TIMEOUT);
        list();
        run(SC_WIDGET_TIMEOUT);
        find("No SCMOD files in /mods");
        assert(h.actions.empty() && !h.writesToSd);
        ticks(1);
        find("No SCMOD files in /mods");
        h.listStatus = SC_IO;
        button("Retry");
        find("Cannot read the SD card");
        h.listStatus = SC_OK;
        h.files = {"h.scmod", "g.scmod", "c.scmod", "f.scmod", "e.scmod", "d.scmod", "b.scmod", "a.scmod"};
        button("Retry");
        run(SC_WIDGET_TIMEOUT);
        assert(find("a.scmod").parent < find("b.scmod").parent);
        button("b.scmod");
        find("Install b.scmod?");
        button("Cancel");
        find("a.scmod");
        run(SC_WIDGET_PIXEL_SCROLL_ZERO + 175);
        button("h.scmod");
        find("Install h.scmod?");
        h.writeStatus = SC_INVALID;
        button("Install");
        find("This SCMOD cannot be used");
        button("Retry");
        find("Install h.scmod?");
        h.writeStatus = SC_IO;
        button("Install");
        find("Write verification failed");
        button("Retry");
        button("<");
        ticks(1);
        assert(h.sdCloses == 1 && h.delay == 3000 && h.writesToSd == 2);
    }
    if (argc == 4) {
        auto select = [&](const char* icon) {
            for (const auto& n : h.nodes) {
                if (sc_widget_is_button(n.kind) && std::strcmp(n.text, icon) == 0) {
                    run(SC_WIDGET_TAP_BASE + n.id);
                    return;
                }
            }
            assert(false);
        };
        save("splash");
        h.listStatus = SC_IO;
        select("apps");
        save("card-error");
        h.listStatus = SC_OK;
        select("retry");
        save("card-empty");
        select("back");
        ticks(1);
        splashSettings();
        save("menu");
        select("clock");
        save("timezone");
        select("back");
        ticks(1);
        select("volume");
        save("volume");
        select("back");
        ticks(1);
        select("language");
        save("language");
        return 0;
    }
    splashSettings();
    find("Settings");
    find("Wi-Fi Settings");
    find("Volume");
    find("Time Zone");
    ticks(1);
    assert(h.actions.empty());
    button("Wi-Fi Settings");
    assert(find("No networks").color == 0);
    button("Scan");
    button("Cancel");
    button("Scan");
    ++h.wifi.revision;
    h.wifi.count = 4;
    h.wifi.state = SC_WIFI_LIST;
    run(SC_WIDGET_TIMEOUT);
    assert(find("Fixture0").color == 4);
    assert(find("Fixture1").color == 3);
    assert(find("Fixture2").color == 2);
    run(SC_WIDGET_PIXEL_SCROLL_ZERO + 9);
    assert(find("Fixture0").bounds.y == -9);
    run(SC_WIDGET_PIXEL_SCROLL_ZERO + 230);
    assert(find("Fixture3").color == 1);
    assert(find("Fixture1").bounds.y == -6);
    button("Fixture2");
    find("Wi-Fi Password");
    button("<");
    assert(h.joins == 0);
    button("Fixture2");
    button("check");
    assert(h.joins == 1);
    button("Cancel");
    button("Offline");
    find("Clear and Start");
    button("Cancel");
    h.locale = SC_JA;
    button("Offline");
    find("保存済みのSSIDとパスワードを消去して");
    find("オフラインで起動しますか？");
    button("キャンセル");
    h.locale = SC_ZH_CN;
    button("オフライン");
    find("清除已保存的SSID和密码");
    find("并离线启动吗？");
    button("取消");
    h.locale = SC_EN;
    button("<");
    assert(!h.wifi.handle);
    button("Volume");
    find("Volume: 10%");
    button("<");
    ticks(1);
    h.savedVolume = "0.5";
    button("Volume");
    find("Volume: 50%");
    auto slider = [&](unsigned percent, bool release) {
        for (auto n : h.nodes)
            if (n.kind == SC_WIDGET_SLIDER) {
                run(SC_WIDGET_SLIDE_BASE + (unsigned(n.id) << 8) + (release ? 128 : 0) + percent);
                return;
            }
        assert(false);
    };
    slider(75, false);
    find("Volume: 75%");
    assert(!h.volumeWrites && !h.leased);
    slider(75, true);
    assert(h.savedVolume == "0.75" && h.previewFrames == 1920);
    slider(75, true);
    assert(h.volumeWrites == 1);
    slider(25, true);
    slider(33, true);
    assert(h.previews == 1 && h.savedVolume == "0.33");
    run(SC_WIDGET_TIMEOUT);
    assert(h.previews == 2 && h.previewFrames == 3840 && h.leased);
    button("<");
    ticks(1);
    assert(!h.leased && h.aborts == 1);
    button("Volume");
    find("Volume: 33%");
    h.busy = true;
    slider(0, true);
    assert(h.savedVolume == "0" && !h.leased && h.previews == 2);
    h.busy = false;
    slider(100, true);
    assert(h.savedVolume == "1" && h.leased);
    run(SC_WIDGET_TIMEOUT);
    assert(!h.leased);
    button("<");
    ticks(1);
    button("Time Zone");
    auto selectedZone = [&](const char* text, bool selected) {
        const auto label = find(text);
        assert(label.parent && label.bounds.x == 42);
        const auto& row = h.nodes.at(label.parent - 1);
        assert(row.kind == SC_WIDGET_ROW_BUTTON && std::string(row.text) == "clock");
        assert(row.color == (selected ? 0x31a7 : 0x2125));
    };
    selectedZone("Honolulu  UTC-10:00", false);
    constexpr const char* cities[]{"Honolulu", "Los Angeles", "Denver", "Chicago", "New York", "São Paulo",
                                   "London",   "Paris",       "Cairo",  "Moscow",  "Dubai",    "Delhi",
                                   "Bangkok",  "Beijing",     "Tokyo",  "Sydney",  "Auckland"};
    std::set<std::string> seen;
    const auto zoneNodes = h.nodes.size();
    for (int page = 0; page < 6; ++page) {
        for (const auto& n : h.nodes)
            if (sc_widget_is_label(n.kind)) {
                const std::string caption = n.text;
                for (const char* city : cities)
                    if (caption.find(std::string(city) + "  UTC") == 0)
                        seen.insert(city);
            }
        assert(h.nodes.size() == zoneNodes && zoneNodes <= SC_WIDGET_LIMIT);
        run(SC_WIDGET_PIXEL_SCROLL_ZERO + 132);
    }
    assert(seen.size() == 17);
    selectedZone("Tokyo  UTC+09:00", true);
    button("Auckland  UTC+12:00");
    selectedZone("Auckland  UTC+12:00", true);
    button("<");
    ticks(1);
    assert(h.savedZone.empty());
    button("Time Zone");
    run(SC_WIDGET_PIXEL_SCROLL_ZERO + 220);
    run(SC_WIDGET_PIXEL_SCROLL_ZERO + 220);
    button("Delhi  UTC+05:30");
    assert(h.savedZone.empty());
    button("Save");
    ticks(1);
    assert(h.savedZone == "delhi");
    button("Time Zone");
    run(SC_WIDGET_PIXEL_SCROLL_ZERO + 220);
    run(SC_WIDGET_PIXEL_SCROLL_ZERO + 220);
    selectedZone("Delhi  UTC+05:30", true);
    button("<");
    ticks(1);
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
    assert(h.delay == 3000 && h.session);
    find("Settings");
    ticks(8);
    assert(!h.session && h.actions.size() == 12 && h.delay == 20);
    assert(h.items.at("toggleFace").kind == SC_DRAWER_CHOICE);
    assert(std::string(h.items.at("toggleFace").value) == "simple" && h.options.at("toggleFace").size() == 5);
    assert(std::string(h.options.at("toggleFace")[1].label) == "Dog");
    assert(std::string(h.items.at("cycleEmotion").value) == "0" && h.options.at("cycleEmotion").size() == 6);
    assert(std::string(h.options.at("cycleEmotion").front().label) == "Neutral");
    assert(std::string(h.items.at("handAnimation").value) == "none" &&
           h.options.at("handAnimation").size() == 4);
    assert(h.items.at("toggleColor").kind == SC_DRAWER_SWATCH && h.options.at("toggleColor").size() == 2);
    assert(std::string(h.items.at("toggleColor").value) == "light");
    assert(h.options.at("toggleColor")[0].has_color && h.options.at("toggleColor")[0].color == 0xffff);
    assert(h.options.at("toggleColor")[1].has_color && h.options.at("toggleColor")[1].color == 0);
    select("toggleFace", "dog");
    select("toggleFace", "unknown");
    run(SC_DRAWER_SELECTION_BASE + token);
    assert(h.face == "dog" && !h.session);
    select("cycleEmotion", "3");
    assert(h.mood == 3 && h.effect == "heart");
    h.input = {SC_IMU, SC_SHAKE};
    run(SC_INPUT_CHANGED);
    assert(h.mood == 7);
    ticks(250);
    assert(h.mood == 3);
    select("handAnimation", "clap");
    assert(h.hand == "clap");
    action("toggleSpeech");
    assert(h.balloon == "Hello from Stack-chan" && h.items.at("toggleSpeech").active);
    action("toggleSpeech");
    assert(h.balloon.empty() && !h.items.at("toggleSpeech").active);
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
    assert(h.items.at("toggleLED").active);
    action("toggleLED");
    assert(!h.items.at("toggleLED").active);
    assert(h.rainbows == 1 && h.off == 1);
    select("toggleColor", "dark");
    assert(h.colors == 2);
    h.input = {SC_BUTTON, SC_BUTTON_C, 0, 0, 0, 1};
    run(SC_INPUT_CHANGED);
    ticks(1);
    assert(h.colors == 4 && std::string(h.items.at("toggleColor").value) == "light");
    h.input = {SC_BUTTON, SC_BUTTON_A, 0, 0, 0, 1};
    run(SC_INPUT_CHANGED);
    ticks(2);
    assert(h.torque && h.items.at("toggleLookAround").active);
    action("toggleLookAround");
    assert(!h.torque && !h.items.at("toggleLookAround").active);
    h.input = {SC_TOUCH_PANEL, SC_FORWARD_SWIPE, 500};
    run(SC_INPUT_CHANGED);
    h.input = {SC_TOUCH_PANEL, SC_BACKWARD_SWIPE, 900};
    run(SC_INPUT_CHANGED);
    ticks(265);
    assert(h.motion > 5 && !h.torque);
    run(SC_CLOSE);
    assert(h.delay == 0);
    const auto savedTimezone = h.savedZone;
    h = Host{};
    h.savedZone = savedTimezone;
    h.savedFace = "jitome";
    h.head = h.camera = false;
    assert(mod.open(package.data() + 20, package.size() - 20, Host::call, &h));
    run(SC_LAUNCH);
    assert(!h.session && !h.delay);
    run(SC_CONTEXT_CREATED);
    splashSettings();
    button("Time Zone");
    run(SC_WIDGET_PIXEL_SCROLL_ZERO + 220);
    run(SC_WIDGET_PIXEL_SCROLL_ZERO + 220);
    selectedZone("Delhi  UTC+05:30", true);
    button("<");
    ticks(1);
    button("<");
    ticks(1);
    ticks(8);
    assert(h.actions.size() == 10 && !h.actions.count("toggleLED") && !h.actions.count("cameraPreview"));
    assert(h.face == "jitome" && std::string(h.items.at("toggleFace").value) == "jitome");
    h.input = {SC_BUTTON, SC_BUTTON_POWER, 0, 0, 0, 1};
    const std::string filename = std::string(64, 'a') + ".scmod";
    h.files = {filename};
    run(SC_INPUT_CHANGED);
    ticks(1);
    button((std::string(60, 'a') + "...").c_str());
    button("Install");
    run(SC_WIDGET_TIMEOUT);
    assert(h.installed == filename && h.writesToSd == 1);
    run(SC_CLOSE);
    std::puts("PASS 17 timezones, bounded scroll, cancellation, Delhi UTC+05:30, save and restart");
    std::puts("PASS ordinary default behavior SCMOD: launch, menu, expression, inputs, camera, servo, 880Hz "
              "tone and two-second PCM echo");
}
