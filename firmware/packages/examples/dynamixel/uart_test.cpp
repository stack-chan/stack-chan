#include "../../../ports/esp_idf/components/robot_io/servo_drivers.hpp"
#include "../../../runtime/dynamixel_host.hpp"
#include "stackchan/mod_loader.hpp"
#include <algorithm>
#include <cassert>
#include <deque>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace {
using namespace stackchan::robot_io;
using namespace stackchan::robot_io::servo;
using Bytes = std::vector<uint8_t>;
struct Exchange {
    Bytes request, reply;
};
Bytes decode(const std::string& hex) {
    assert(hex.size() % 2 == 0);
    Bytes bytes;
    for (size_t i = 0; i < hex.size(); i += 2)
        bytes.push_back(uint8_t(std::stoul(hex.substr(i, 2), nullptr, 16)));
    return bytes;
}
struct Uart final : Wire {
    std::vector<Exchange> exchanges;
    std::deque<uint8_t> rx;
    size_t sent{}, loseAck{};
    bool cleaning{};
    std::vector<std::pair<unsigned, unsigned>> released;
    bool send(const uint8_t* bytes, size_t n) override {
        if (cleaning) {
            assert(n == 13 && bytes[7] == 3 && bytes[10] == 0);
            released.emplace_back(bytes[4], bytes[8]);
            const auto& ack = exchanges[bytes[4] == 1 ? 0 : 2].reply;
            rx.assign(ack.begin(), ack.end());
            return true;
        }
        const auto& next = exchanges.at(sent++);
        assert(std::equal(next.request.begin(), next.request.end(), bytes, bytes + n));
        if (sent != loseAck)
            rx.assign(next.reply.begin(), next.reply.end());
        return true;
    }
    bool next(uint8_t& byte) override {
        if (rx.empty())
            return false;
        byte = rx.front();
        rx.pop_front();
        return true;
    }
};
struct Host {
    Uart uart;
    PacketRegisters regs{Driver::dynamixel, uart};
    SerialMotion motion;
    unsigned timers{};
    explicit Host(Driver driver) : motion(driver, regs, 1, 2) {}
    static int32_t call(void* opaque, uint32_t op, uint8_t* data, uint32_t n) {
        auto& h = *static_cast<Host*>(opaque);
        if (op == SC_DYNAMIXEL_REGISTER)
            return dynamixelCall(&h.motion, data, n);
        if (op == SC_RENDERED_FRAMES) {
            assert(n == sizeof(uint32_t));
            std::memset(data, 0, n);
        } else {
            assert(op == SC_SCHEDULE && n == sizeof(uint32_t));
            uint32_t ms{};
            std::memcpy(&ms, data, n);
            assert(ms == 1000);
            ++h.timers;
        }
        return SC_OK;
    }
};
} // namespace
int main(int argc, char** argv) {
    assert(argc == 3);
    std::ifstream package(argv[1], std::ios::binary), oracle(argv[2]);
    const Bytes wasm{std::istreambuf_iterator<char>(package), {}};
    std::vector<Exchange> trace;
    std::string tx, rx;
    while (oracle >> tx >> rx)
        trace.push_back({decode(tx), decode(rx)});
    assert(wasm.size() > 20);
    if (trace.size() == 4) {
        Host host(Driver::dynamixel);
        host.uart.exchanges = trace;
        stackchan::mod_loader::Module guest;
        assert(guest.open(wasm.data() + 20, wasm.size() - 20, Host::call, &host));
        assert(guest.event(SC_LAUNCH) && host.uart.sent == trace.size() && host.timers == 0);
        return 0;
    }
    assert(trace.size() == 34);
    for (int scenario = 0; scenario < 3; ++scenario) {
        Host host(scenario == 2 ? Driver::scservo : Driver::dynamixel);
        host.uart.exchanges = trace;
        if (scenario == 1)
            host.uart.loseAck = 9;
        stackchan::mod_loader::Module guest;
        assert(guest.open(wasm.data() + 20, wasm.size() - 20, Host::call, &host));
        assert(guest.event(SC_LAUNCH) == (scenario != 1));
        if (scenario != 1)
            assert(guest.event(SC_CONTEXT_CREATED));
        if (scenario == 0) {
            for (int i = 0; i < 3; ++i)
                assert(guest.event(SC_TIMER));
            assert(host.uart.sent == trace.size() && host.timers == 4);
        } else {
            assert(host.uart.sent == (scenario == 1 ? 9u : 0u) && host.timers == 0);
        }
        host.uart.cleaning = true;
        ServoMaintenance& maintenance = host.motion;
        maintenance.closeDynamixel();
        const auto releases = host.uart.released;
        maintenance.closeDynamixel();
        assert(host.uart.released == releases);
        if (scenario != 2) {
            assert((releases.front() == std::pair<unsigned, unsigned>(1, 64)));
            assert((releases.back() == std::pair<unsigned, unsigned>(2, 64)));
            assert(releases.size() == (scenario == 0 ? 3u : 2u));
        } else
            assert(releases.empty());
    }
}
