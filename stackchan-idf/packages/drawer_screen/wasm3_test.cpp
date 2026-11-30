#include "../../sdk/include/stackchan/mod_abi.h"
#include "../../sdk/include/stackchan/widget_abi.h"
#include "stackchan/mod_loader.hpp"
#include <cassert>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <vector>

struct Host {
    uint32_t session{}, nextSession{}, delay{};
    uint16_t nextId = 0, back{}, message{}, show{};
    std::map<unsigned, sc_widget> widgets;
    bool registered{};
    static int32_t call(void* user, uint32_t op, uint8_t* p, uint32_t size) {
        return static_cast<Host*>(user)->handle(op, p, size);
    }
    int32_t handle(uint32_t op, uint8_t* p, uint32_t n) {
        switch (op) {
        case SC_DRAWER_ADD: {
            auto& item = *reinterpret_cast<sc_drawer_button*>(p);
            assert(std::string(item.key) == "drawer-screen" && std::string(item.label) == "Message screen");
            registered = true;
            break;
        }
        case SC_DRAWER_REMOVE:
            assert(std::string(reinterpret_cast<char*>(p), n) == "drawer-screen");
            registered = false;
            break;
        case SC_DRAWER_CLOSE:
            break;
        case SC_MAIN_OPEN:
            nextId = 0;
            session = ++nextSession;
            reinterpret_cast<sc_mini_app_view*>(p)->handle = session;
            break;
        case SC_MAIN_CURRENT:
            *reinterpret_cast<uint32_t*>(p) = session;
            break;
        case SC_MAIN_CLOSE:
            assert(*reinterpret_cast<uint32_t*>(p) == session);
            session = delay = 0;
            widgets.clear();
            break;
        case SC_WIDGET_CREATE: {
            auto& item = *reinterpret_cast<sc_widget*>(p);
            assert(session && session == item.session && (!item.parent || widgets.count(item.parent)));
            item.id = ++nextId;
            widgets[item.id] = item;
            if (std::string(item.text) == "Back")
                back = item.parent;
            if (std::string(item.text) == "Ready")
                message = item.id;
            if (std::string(item.text) == "Show message")
                show = item.parent;
            break;
        }
        case SC_WIDGET_LABEL: {
            auto& item = *reinterpret_cast<sc_widget*>(p);
            assert(item.id == message && session == item.session);
            widgets.at(item.id) = item;
            break;
        }
        case SC_WIDGET_SCHEDULE: {
            auto& clock = *reinterpret_cast<sc_widget_delay*>(p);
            assert(session && session == clock.session);
            delay = clock.ms;
            break;
        }
        default:
            return SC_INVALID;
        }
        return SC_OK;
    }
};

int main(int argc, char** argv) {
    assert(argc == 2);
    std::ifstream input(argv[1], std::ios::binary);
    std::vector<uint8_t> package{std::istreambuf_iterator<char>(input), {}};
    assert(package.size() > 20);
    Host h;
    stackchan::mod_loader::Module mod;
    assert(mod.open(package.data() + 20, package.size() - 20, Host::call, &h));
    auto run = [&](unsigned event) {
        if (!mod.event(event)) {
            std::fprintf(stderr, "event %x: %s\n", event, mod.error());
            std::exit(1);
        }
    };
    run(SC_LAUNCH);
    run(SC_CONTEXT_CREATED);
    assert(h.registered);
    for (unsigned i = 0; i < 4; ++i) {
        run(SC_DRAWER_ACTION_BASE + 1);
        assert(h.delay == 1);
        run(SC_WIDGET_TIMEOUT);
        assert(h.widgets.size() == 6 && h.widgets.at(h.back).bounds.y == 4 &&
               h.widgets.at(h.show).bounds.y == 124);
        assert(std::string(h.widgets.at(h.message).text) == "Ready");
        auto generation = h.session;
        run(SC_DRAWER_ACTION_BASE + 1);
        assert(generation == h.session);
        run(SC_WIDGET_TAP_BASE + h.show);
        assert(h.delay == 1500 && std::string(h.widgets.at(h.message).text) == "Hello!");
        run(SC_WIDGET_TIMEOUT);
        assert(std::string(h.widgets.at(h.message).text) == "Ready");
        run(SC_WIDGET_TAP_BASE + h.show);
        run(SC_WIDGET_TAP_BASE + h.back);
        assert(!h.session && !h.delay);
    }
    run(SC_CLOSE);
    assert(!h.registered);
    std::puts("PASS drawer_screen SCMOD: six widgets, duplicate-open guard, Hello!, timeout, Back, reopen "
              "and cleanup");
}
