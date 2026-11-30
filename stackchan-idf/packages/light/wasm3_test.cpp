#include "stackchan/mod_abi.h"
#include "stackchan/mod_loader.hpp"
#include <array>
#include <cassert>
#include <cstring>
#include <deque>
#include <fstream>
#include <iterator>
#include <set>
#include <string>
#include <vector>

namespace {
struct Host {
    unsigned buttons{}, rejectAction{};
    bool led{true};
    std::set<std::string> drawer;
    std::deque<sc_input_event> events;
    std::vector<unsigned> output;
    static int32_t call(void* user, uint32_t op, uint8_t* data, uint32_t size) {
        auto& h = *static_cast<Host*>(user);
        switch (op) {
        case SC_LIGHT_PRESENT: {
            uint32_t present = h.led;
            std::memcpy(data, &present, sizeof(present));
            break;
        }
        case SC_INPUT_CAPS: {
            sc_input_caps caps{SC_BUTTON, h.buttons};
            std::memcpy(data, &caps, sizeof(caps));
            break;
        }
        case SC_INPUT_LISTEN:
            break;
        case SC_INPUT_NEXT: {
            sc_input_event value{};
            if (!h.events.empty()) {
                value = h.events.front();
                h.events.pop_front();
            }
            std::memcpy(data, &value, sizeof(value));
            break;
        }
        case SC_DRAWER_ADD: {
            sc_drawer_button button;
            std::memcpy(&button, data, sizeof(button));
            if (button.action_id == h.rejectAction)
                return SC_LIMIT;
            h.drawer.insert(button.key);
            break;
        }
        case SC_DRAWER_REMOVE:
            h.drawer.erase(std::string(reinterpret_cast<char*>(data), size));
            break;
        case SC_LIGHT_ON:
        case SC_LIGHT_OFF:
        case SC_LIGHT_RAINBOW: {
            sc_light light;
            std::memcpy(&light, data, sizeof(light));
            assert(size == sizeof(light) && light.index == 0 && light.count == 12 && !light.duration_ms);
            h.output.push_back(op == SC_LIGHT_ON    ? ((light.r << 16) | (light.g << 8) | light.b)
                               : op == SC_LIGHT_OFF ? 0
                                                    : 0x1000000);
            break;
        }
        default:
            return SC_INVALID;
        }
        return SC_OK;
    }
};
} // namespace

int main(int argc, char** argv) {
    assert(argc == 2);
    std::ifstream in(argv[1], std::ios::binary);
    std::vector<uint8_t> bytes{std::istreambuf_iterator<char>(in), {}};
    assert(bytes.size() > 20);
    for (unsigned mask : {0u, 1u, 7u}) {
        Host h;
        h.buttons = mask;
        stackchan::mod_loader::Module mod;
        assert(mod.open(bytes.data() + 20, bytes.size() - 20, Host::call, &h));
        assert(mod.event(SC_CONTEXT_CREATED));
        constexpr std::array<const char*, 3> keys{"light-color", "light-off", "light-rainbow"};
        for (unsigned i = 0; i < keys.size(); ++i)
            assert(h.drawer.count(keys[i]) == !(mask & (1u << i)));
        for (unsigned id : {1u, 1u, 2u, 3u, 1u, 1u}) {
            if (mask & (1u << (id - 1))) {
                for (unsigned pressed : {0u, 1u})
                    h.events.push_back({SC_BUTTON, id - 1, 0, 0, 0, pressed});
                assert(mod.event(SC_INPUT_CHANGED));
            } else
                assert(mod.event(SC_DRAWER_ACTION_BASE + id));
        }
        const std::vector<unsigned> expected{0xff0000, 0x00ff00, 0, 0x1000000, 0x0000ff, 0xff0000};
        assert(h.output == expected);
        assert(mod.event(SC_CLOSE));
        assert(h.drawer.empty() && h.output.back() == 0);
        h.output.clear();
        h.events.push_back({SC_BUTTON, SC_BUTTON_A, 0, 0, 0, 1});
        assert(mod.event(SC_INPUT_CHANGED) && h.output.empty());
    }
    for (bool led : {false, true}) {
        Host h;
        h.led = led;
        h.rejectAction = 2;
        stackchan::mod_loader::Module mod;
        assert(mod.open(bytes.data() + 20, bytes.size() - 20, Host::call, &h));
        assert(!mod.event(SC_CONTEXT_CREATED) && h.drawer.empty());
    }
}
