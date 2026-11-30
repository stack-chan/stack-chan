#include "../../host/runtime/beacon_packet.hpp"
#include "stackchan/mod_abi.h"
#include "stackchan/mod_loader.hpp"
#include <cassert>
#include <deque>
#include <fstream>
#include <iterator>
#include <optional>
#include <set>
#include <string>
#include <vector>
namespace {
struct Radio {
    bool advertising{};
    std::optional<stackchan::peer::BeaconInbox> scan;
    std::vector<sc_beacon> packets;
};
struct Device {
    Radio& radio;
    bool transmitter;
    uint32_t buttons{};
    std::deque<sc_input_event> input;
    std::set<std::string> drawer;
    std::vector<std::string> speech;
    std::vector<uint8_t> package;
    static int32_t call(void* user, uint32_t op, uint8_t* data, uint32_t size) {
        auto& self = *static_cast<Device*>(user);
        auto& radio = self.radio;
        sc_beacon packet{};
        switch (op) {
        case SC_INPUT_CAPS: {
            sc_input_caps caps{SC_BUTTON, self.buttons};
            std::memcpy(data, &caps, sizeof(caps));
            break;
        }
        case SC_INPUT_NEXT: {
            sc_input_event event{};
            if (!self.input.empty()) {
                event = self.input.front();
                self.input.pop_front();
            }
            std::memcpy(data, &event, sizeof(event));
            break;
        }
        case SC_DRAWER_ADD: {
            sc_drawer_button button;
            std::memcpy(&button, data, sizeof(button));
            self.drawer.emplace(button.key);
            break;
        }
        case SC_DRAWER_REMOVE:
            self.drawer.erase(std::string(reinterpret_cast<char*>(data), size));
            break;
        case SC_SAY:
            self.speech.emplace_back(reinterpret_cast<char*>(data), size);
            break;
        case SC_BEACON_ADVERTISE: {
            assert(size == sizeof(packet) && self.transmitter);
            std::memcpy(&packet, data, sizeof(packet));
            uint8_t bytes[25];
            stackchan::peer::encodeBeacon(packet, bytes);
            radio.advertising = true;
            radio.packets.push_back(packet);
            assert(self.speech.size() == radio.packets.size());
            if (radio.scan) {
                radio.scan->offer(bytes, sizeof(bytes));
                radio.scan->offer(bytes, sizeof(bytes));
            }
            break;
        }
        case SC_BEACON_SCAN:
            assert(!self.transmitter && size == sizeof(packet));
            std::memcpy(&packet, data, sizeof(packet));
            radio.scan.emplace(packet);
            break;
        case SC_BEACON_NEXT:
            if (!radio.scan->next(packet))
                return SC_BUSY;
            std::memcpy(data, &packet, sizeof(packet));
            break;
        case SC_BEACON_CLOSE:
            if (self.transmitter)
                radio.advertising = false;
            else
                radio.scan.reset();
            break;
        case SC_SCHEDULE:
        case SC_DRAWER_CLOSE:
        case SC_INPUT_LISTEN:
            break;
        default:
            return SC_INVALID;
        }
        return SC_OK;
    }
};
using stackchan::mod_loader::Module;
void open(Module& mod, const char* path, Device& device) {
    std::ifstream file(path, std::ios::binary);
    auto& bytes = device.package;
    bytes.assign(std::istreambuf_iterator<char>(file), {});
    assert(bytes.size() > 20 && mod.open(bytes.data() + 20, bytes.size() - 20, Device::call, &device));
    assert(mod.event(SC_CONTEXT_CREATED));
}
} // namespace
int main(int argc, char** argv) {
    assert(argc == 3);
    for (unsigned buttons : {0u, 1u, 2u, 3u}) {
        Radio radio;
        Device tx{radio, true, buttons}, rx{radio, false};
        Module send, receive;
        open(receive, argv[2], rx);
        open(send, argv[1], tx);
        assert(tx.drawer.count("beacon-hello") == !(buttons & 1u));
        assert(tx.drawer.count("beacon-bye") == !(buttons & 2u));
        unsigned count = 0;
        for (unsigned cmd : {1u, 2u, 1u}) {
            if (buttons & (1u << (cmd - 1))) {
                for (unsigned down : {1u, 0u})
                    tx.input.push_back({SC_BUTTON, cmd - 1, 0, 0, 0, down});
                assert(send.event(SC_INPUT_CHANGED));
            } else
                assert(send.event(SC_DRAWER_ACTION_BASE + cmd));
            ++count;
            assert(receive.event(SC_TIMER) && receive.event(SC_TIMER));
            assert(rx.speech.size() == count && radio.packets.size() == count);
            const auto& sent = radio.packets.back();
            assert(sent.major == count && sent.minor == cmd && sent.tx_power == -40);
        }
        assert(receive.event(SC_CLOSE) && !radio.scan);
        assert(send.event(SC_DRAWER_ACTION_BASE + 2));
        assert(rx.speech.size() == count);
        Module reopened;
        Device nextRx{radio, false};
        open(reopened, argv[2], nextRx);
        assert(reopened.event(SC_TIMER) && nextRx.speech.empty());
        assert(send.event(SC_DRAWER_ACTION_BASE + 1));
        assert(reopened.event(SC_TIMER) && nextRx.speech.size() == 1);
        assert(send.event(SC_CLOSE));
        Device nextTx{radio, true};
        Module resumed;
        radio.packets.clear();
        open(resumed, argv[1], nextTx);
        assert(!radio.advertising && resumed.event(SC_DRAWER_ACTION_BASE + 2));
        assert(radio.packets.size() == 1 && radio.packets.front().major == 1);
        assert(reopened.event(SC_TIMER) && nextRx.speech.size() == 2);
        assert(resumed.event(SC_CLOSE) && reopened.event(SC_CLOSE));
        assert(tx.drawer.empty() && !radio.advertising && !radio.scan);
    }
}
