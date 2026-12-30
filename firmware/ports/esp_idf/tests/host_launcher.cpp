#include "../../../runtime/host_startup.hpp"
#include "stackchan/boot_wifi.hpp"
#include "../main/boot_wifi_session.hpp"
#include "stackchan/boot_wifi_abi.h"
#include "stackchan/localization_abi.h"
#include "stackchan/mod_abi.h"
#include "stackchan/preference_abi.h"
#include "stackchan/preference_ble_abi.h"
#include "stackchan/sd_mods_abi.h"
#include "stackchan/widget_abi.h"
#include "stackchan/wifi_setup_abi.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <string_view>
#include <vector>

using host_launcher::Entry;
using host_launcher::Result;

struct Device {
    uint32_t serial{}, session{}, timer{}, draw{}, locale{SC_EN};
    std::vector<sc_widget> widgets;
    bool languageSaved{}, timezoneSaved{}, volumeSaved{};
    bool scanned{}, connected{}, wifi{}, ble{}, sd{}, power{}, listening{}, noBle{}, bleFault{};
    stackchan::wifi::BootSession boot;
    using Action = stackchan::wifi::BootSession::Action;
    int64_t now{};
    unsigned installs{};
    unsigned retries{}, offline{}, restarts{};

    int32_t call(uint32_t op, uint8_t* bytes, uint32_t size) {
        auto write = [&](auto value) {
            assert(sizeof(value) == size);
            std::memcpy(bytes, &value, size);
        };
        switch (op) {
        case SC_MAIN_OPEN:
            session = ++serial;
            widgets.clear();
            draw = 0;
            write(sc_mini_app_view{session, {}, {}});
            break;
        case SC_MAIN_CURRENT:
            write(session);
            break;
        case SC_MAIN_CLOSE:
            assert(*reinterpret_cast<uint32_t*>(bytes) == session);
            session = draw = 0;
            widgets.clear();
            break;
        case SC_WIDGET_CREATE: {
            auto& node = *reinterpret_cast<sc_widget*>(bytes);
            assert(node.session == session && widgets.size() < SC_WIDGET_LIMIT);
            node.id = uint16_t(widgets.size() + 1);
            widgets.push_back(node);
            break;
        }
        case SC_WIDGET_LABEL: {
            auto& node = *reinterpret_cast<sc_widget*>(bytes);
            assert(node.session == session);
            std::strcpy(widgets.at(node.id - 1).text, node.text);
            break;
        }
        case SC_WIDGET_SCHEDULE:
            draw = reinterpret_cast<sc_widget_delay*>(bytes)->ms;
            break;
        case SC_SCHEDULE:
            timer = *reinterpret_cast<uint32_t*>(bytes);
            break;
        case SC_WIDGET_SLIDER_VALUE:
        case SC_WIDGET_BUTTON_COLOR:
        case SC_WIDGET_SCROLL_CHILD_TOP:
        case SC_PREF_GET:
            break;
        case SC_PREF_SET: {
            auto& p = *reinterpret_cast<sc_preference*>(bytes);
            assert(p.kind == SC_PREF_TEXT && p.length);
            std::string_view key(p.key);
            std::string_view value(reinterpret_cast<const char*>(bytes + sizeof(p)), p.length);
            if (key == "language")
                languageSaved = value == "ja";
            if (key == "volume")
                volumeSaved = value == "0.54";
            if (key == "timezone")
                timezoneSaved = true;
            break;
        }
        case SC_LOCALE_GET:
            write(locale);
            break;
        case SC_LOCALE_SET:
            locale = std::string_view(reinterpret_cast<char*>(bytes), size) == "ja" ? SC_JA : SC_EN;
            break;
        case SC_LOCALIZE: {
            sc_message h{};
            std::memcpy(&h, bytes, sizeof(h));
            const uint32_t length = h.key_size;
            std::memmove(bytes + sizeof(length), bytes + sizeof(h), length);
            std::memcpy(bytes, &length, sizeof(length));
            break;
        }
        case SC_INPUT_CAPS:
            write(sc_input_caps{SC_BUTTON, 1u << SC_BUTTON_POWER});
            break;
        case SC_INPUT_LISTEN:
            listening = reinterpret_cast<sc_input_command*>(bytes)->enabled;
            break;
        case SC_INPUT_NEXT: {
            sc_input_event e{};
            if (power && listening) {
                power = false;
                e.kind = SC_BUTTON;
                e.code = SC_BUTTON_POWER;
                e.pressed = 1;
            }
            write(e);
            break;
        }
        case SC_WIFI_OPEN:
            assert(!boot.active() && !wifi);
            wifi = true;
            write(2u);
            break;
        case SC_WIFI_SCAN:
            scanned = true;
            break;
        case SC_WIFI_READ:
            write(sc_wifi_status{2, scanned ? 2u : 1u, scanned ? SC_WIFI_LIST : SC_WIFI_IDLE, scanned, connected});
            break;
        case SC_WIFI_ROW:
            write(sc_wifi_row{2, 2, 0, -48, "test AP", 1});
            break;
        case SC_WIFI_CONNECT: {
            auto& r = *reinterpret_cast<sc_wifi_connect*>(bytes);
            assert(r.screen == session && r.keyboard == find(SC_WIDGET_PASSWORD));
            connected = true;
            break;
        }
        case SC_WIFI_CLOSE:
            assert(wifi);
            wifi = false;
            break;
        case SC_BOOT_WIFI_OPEN:
            assert(!boot.active() && !wifi);
            write(boot.open(true));
            break;
        case SC_BOOT_WIFI_READ: {
            assert(boot.owns(reinterpret_cast<sc_boot_wifi_status*>(bytes)->handle));
            boot.poll(now, false);
            auto status = boot.snapshot();
            if (status.reason == SC_BOOT_WIFI_CLOCK_ERROR)
                std::memset(status.server, 'a', sizeof(status.server) - 1);
            write(status);
            break;
        }
        case SC_BOOT_WIFI_RETRY:
            ++retries;
            assert(boot.choose(true));
            break;
        case SC_BOOT_WIFI_OFFLINE:
            ++offline;
            assert(boot.choose(false));
            break;
        case SC_BOOT_WIFI_CLOSE:
            assert(boot.active());
            boot.close();
            break;
        case SC_SD_MOD_COUNT:
            sd = true;
            write(1u);
            break;
        case SC_SD_MOD_NAME:
            write(sc_sd_mod_name{0, 10, "demo.scmod"});
            break;
        case SC_SD_MOD_INSTALL:
            assert(std::string_view(reinterpret_cast<char*>(bytes), size) == "demo.scmod");
            ++installs;
            return SC_IO;
        case SC_SD_MOD_CLOSE:
            sd = false;
            break;
        case SC_STARTUP_RESTART:
            ++restarts;
            break;
        case SC_PREF_BLE_OPEN:
            if (noBle)
                return SC_UNAVAILABLE;
            assert(!ble);
            ble = true;
            break;
        case SC_PREF_BLE_POLL:
            assert(ble);
            if (bleFault)
                return SC_IO;
            write(sc_pref_ble_status{1, 0});
            break;
        case SC_PREF_BLE_CLOSE:
            assert(ble);
            ble = false;
            break;
        default:
            return SC_UNAVAILABLE;
        }
        return SC_OK;
    }

    unsigned find(unsigned kind, const char* name = "") const {
        for (auto& node : widgets)
            if (node.kind == kind && (!*name || std::strcmp(node.text, name) == 0))
                return node.id;
        std::fprintf(stderr, "Missing widget %u %s on screen %u\n", kind, name, session);
        for (auto& node : widgets)
            std::fprintf(stderr, "%u %u %s\n", node.id, node.kind, node.text);
        std::abort();
    }

    void drain() {
        for (unsigned i = 0; draw == 1; ++i) {
            assert(i < 64);
            draw = 0;
            assert(host_launcher::event(SC_WIDGET_TIMEOUT) == Result::running);
        }
    }

    void begin(Entry entry) {
        auto route = [](void* self, uint32_t op, uint8_t* bytes, uint32_t size) {
            return static_cast<Device*>(self)->call(op, bytes, size);
        };
        assert(host_launcher::start(entry, route, this) == Result::running);
        drain();
    }

    void tick(Result result = Result::running) {
        assert(timer);
        timer = 0;
        assert(host_launcher::event(SC_TIMER) == result);
        drain();
    }

    void tap(unsigned kind, const char* name = "", Result result = Result::running) {
        assert(host_launcher::event(SC_WIDGET_TAP_BASE + find(kind, name)) == result);
        if (timer == 1 && result == Result::running)
            tick();
        drain();
    }

    void back(Result result = Result::running) { tap(SC_WIDGET_PLAIN_BUTTON, "back", result); }

    void timeOut(bool sntp) {
        for (int attempt = 0; attempt != 3; ++attempt) {
            if (attempt) {
                now += 500000;
                assert(boot.poll(now, false) == Action::connect);
            }
            if (sntp)
                assert(boot.joined(now, false) == Action::synchronize);
            now += 15000000;
            assert(boot.poll(now, false) == Action::stop);
        }
        tick();
        find(SC_WIDGET_LEFT_TEXT, sntp ? "boot.timeSyncFailed" : "boot.wifiFailed");
    }

    void end() {
        host_launcher::close();
        host_launcher::close();
        assert(!ble && !sd && !wifi && !boot.active() && !listening && !session && !timer && !draw);
    }
};

static host_launcher::Startup startup;
extern "C" int32_t stackchan_call(uint32_t op, void* data, uint32_t size) {
    if (op != SC_HOST_STARTUP)
        return host_launcher::call(op, data, size);
    return startup.call(static_cast<uint8_t*>(data), size);
}

struct Guest {
    bool custom = true;
    bool fails = false;
    bool event(uint32_t kind) const {
        const stackchan::Mod mod{custom ? stackchan::useHostStartup : nullptr, nullptr, nullptr, nullptr};
        return stackchan::dispatch(mod, kind) == SC_OK && !fails;
    }
    const char* error() const { return "launch error"; }
};

int main() {
    Device d;
    Guest custom, legacy{false}, broken{true, true};
    unsigned screens{};
    auto run = [&](Entry entry) {
        ++screens;
        d.begin(entry);
        if (entry == Entry::bleOnly) {
            d.back(Result::launch);
            d.end();
            return Result::launch;
        }
        assert(entry == Entry::splash);
        d.tick();
        d.timeOut(false);
        assert(host_launcher::event(SC_WIDGET_TAP_BASE + d.find(SC_WIDGET_ACTION_BUTTON, "offline")) == Result::running);
        d.tick(Result::offline);
        d.end();
        return Result::offline;
    };
    assert(stackchan::useHostStartup().isErr());
    assert(!startup.launch(legacy, 0, 1, run));
    assert(!screens && !startup.ownsPower() && stackchan::startupOffline().isErr());
    startup.setupOnBoot();
    assert(!startup.launch(legacy, 0, 1, run));
    assert(screens == 1 && !startup.ownsPower());
    assert(!startup.launch(custom, 1, 2, run));
    assert(screens == 2 && startup.ownsPower() && stackchan::startupOffline().value());
    assert(stackchan::useHostStartup().isErr());
    startup.resumeAfterManager(1, 2);
    assert(startup.launch(custom, 0, 3, run));
    assert(startup.launch(custom, 1, 4, run));
    assert(!startup.launch(custom, 1, 2, run));
    startup.finishSelection();
    assert(screens == 2 && stackchan::startupOffline().value());
    assert(startup.launch(broken, 0, 3, run));
    assert(!startup.launch(legacy, 0, 3, run));
    assert(!startup.ownsPower() && stackchan::startupOffline().isErr());
    d = {};
    d.begin(Entry::splash);
    assert(d.timer == 3000);
    d.tap(SC_WIDGET_ACTION_BUTTON, "settings");
    d.tap(SC_WIDGET_ROW_BUTTON, "wifi");
    d.tap(SC_WIDGET_ACTION_BUTTON, "scan");
    assert(d.scanned);
    d.tap(SC_WIDGET_LEVEL_ROW);
    d.tap(SC_WIDGET_PLAIN_BUTTON, "check");
    assert(d.connected);
    d.back();
    d.tap(SC_WIDGET_ROW_BUTTON, "volume");
    auto slide = SC_WIDGET_SLIDE_BASE + d.find(SC_WIDGET_SLIDER) * 256 + 128 + 54;
    assert(host_launcher::event(slide) == Result::running);
    assert(d.volumeSaved);
    d.back();
    d.tap(SC_WIDGET_ROW_BUTTON, "language");
    d.tap(SC_WIDGET_ROW_BUTTON, "language");
    assert(d.locale == SC_JA && d.languageSaved);
    d.back();
    d.tap(SC_WIDGET_ROW_BUTTON, "clock");
    d.tap(SC_WIDGET_ROW_BUTTON, "clock");
    d.tap(SC_WIDGET_ACTION_BUTTON, "check");
    assert(d.timezoneSaved);
    d.back();
    d.tap(SC_WIDGET_ACTION_BUTTON, "apps");
    d.back();
    assert(!d.sd && d.timer == 3000);
    d.tick();
    d.timeOut(false);
    d.tap(SC_WIDGET_ACTION_BUTTON, "settings");
    assert(!d.boot.active());
    d.back();
    d.tick();
    d.timeOut(false);
    d.tap(SC_WIDGET_ACTION_BUTTON, "retry");
    assert(d.retries == 1);
    d.timeOut(true);
    assert(host_launcher::event(SC_WIDGET_TAP_BASE + d.find(SC_WIDGET_ACTION_BUTTON, "offline")) == Result::running);
    assert(d.offline == 1);
    d.tick(Result::offline);
    d.end();

    d.begin(Entry::splash);
    d.tick();
    d.timeOut(true);
    d.tap(SC_WIDGET_ACTION_BUTTON, "retry");
    d.boot.joined(d.now, true);
    d.tick(Result::launch);
    d.end();

    d.begin(Entry::failure);
    d.power = true;
    assert(host_launcher::event(SC_INPUT_CHANGED) == Result::running);
    d.drain();
    assert(d.sd && !d.listening);
    d.back();
    assert(!d.sd && d.listening);
    d.tap(SC_WIDGET_ACTION_BUTTON, "apps");
    d.back();
    d.tap(SC_WIDGET_ACTION_BUTTON, "retry");
    assert(d.restarts == 1);
    d.end();

    d.begin(Entry::manager);
    d.tap(SC_WIDGET_ACTION_BUTTON, "apps");
    d.tap(SC_WIDGET_ACTION_BUTTON, "check");
    assert(d.draw == 40);
    d.draw = 0;
    assert(host_launcher::event(SC_WIDGET_TIMEOUT) == Result::running);
    d.drain();
    assert(d.installs == 1);
    d.back();
    d.back(Result::launch);
    d.end();

    d.locale = SC_EN;
    d.begin(Entry::ble);
    assert(d.ble);
    d.tick();
    d.find(SC_WIDGET_LEFT_TEXT, "BLE connected");
    d.back();
    assert(!d.ble && d.timer == 3000);
    d.end();
    d.begin(Entry::ble);
    d.bleFault = true;
    d.tick();
    assert(!d.ble);
    d.end();
    d.begin(Entry::ble);
    d.end();
    d.begin(Entry::bleOnly);
    d.back(Result::launch);
    d.end();
    d.noBle = true;
    d.begin(Entry::ble);
    d.find(SC_WIDGET_LEFT_TEXT, "BLE unavailable");
    d.end();
    std::puts("Host startup, settings, network recovery, SD manager and BLE passed");
}
