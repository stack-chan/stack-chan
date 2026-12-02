#include "../../../ports/esp_idf/components/robot_io/servo_drivers.hpp"
#include "../../../runtime/rs30x_pan.hpp"
#include "stackchan/mod_loader.hpp"
#include <cassert>
#include <deque>
#include <fstream>
#include <iomanip>
#include <iterator>
#include <sstream>
#include <vector>

namespace {
using namespace stackchan::robot_io;
using namespace stackchan::robot_io::servo;
struct Uart final : Wire {
    std::vector<std::string> frames;
    std::deque<uint8_t> ack;
    bool send(const uint8_t* bytes, size_t size) override {
        std::ostringstream hex;
        for (size_t i = 0; i < size; ++i)
            hex << std::hex << std::setw(2) << std::setfill('0') << unsigned(bytes[i]);
        frames.push_back(hex.str());
        ack = {0xfd, 0xdf, 7, 0, 30, 0, 1, 24};
        return true;
    }
    bool next(uint8_t& byte) override {
        if (ack.empty())
            return false;
        byte = ack.front();
        ack.pop_front();
        return true;
    }
};
struct Host {
    Uart uart;
    PacketRegisters regs;
    SerialMotion motion;
    sc_input_event input{};
    bool hasA, listening{};
    Host(Driver driver, bool button) : regs(driver, uart), motion(driver, regs, 7, 19), hasA(button) {}
    static int32_t call(void* ctx, uint32_t op, uint8_t* data, uint32_t n) {
        auto& h = *static_cast<Host*>(ctx);
        if (op == SC_INPUT_CAPS) {
            sc_input_caps caps{SC_BUTTON, h.hasA ? 1u << SC_BUTTON_A : 0u};
            assert(n == sizeof(caps));
            std::memcpy(data, &caps, n);
        } else if (op == SC_INPUT_LISTEN) {
            sc_input_command cmd{};
            assert(n == sizeof(cmd));
            std::memcpy(&cmd, data, n);
            h.listening = cmd.enabled;
        } else if (op == SC_INPUT_NEXT) {
            assert(n == sizeof(h.input));
            std::memcpy(data, &h.input, n);
            h.input = {};
        } else {
            return rs30xPanCall(&h.motion, op, data, n);
        }
        return SC_OK;
    }
};
} // namespace
int main(int argc, char** argv) {
    assert(argc == 3);
    std::ifstream package(argv[1], std::ios::binary), capture(argv[2]);
    const std::vector<uint8_t> bytes{std::istreambuf_iterator<char>(package), {}};
    const std::vector<std::string> expected{std::istream_iterator<std::string>(capture), {}};
    assert(bytes.size() > 20 && expected.size() == 3);
    for (auto driver :
         {Driver::rs30x, Driver::scservo, Driver::pwm, Driver::board, Driver::dynamixel, Driver::none}) {
        for (bool button : {true, false}) {
            Host host(driver, button);
            sc_rs30x_timed_angle request{-10, .3f};
            auto* data = reinterpret_cast<uint8_t*>(&request);
            assert(rs30xPanCall(&host.motion, SC_RS30X_PAN_TIMED_ANGLE, data, 1) == SC_INVALID);
            if (driver != Driver::rs30x)
                assert(rs30xPanCall(&host.motion, SC_RS30X_PAN_TIMED_ANGLE, data, sizeof(request)) ==
                       SC_UNAVAILABLE);
            request.centiseconds = -1;
            assert(rs30xPanCall(&host.motion, SC_RS30X_PAN_TIMED_ANGLE, data, sizeof(request)) == SC_INVALID);
            assert(host.uart.frames.empty());
            stackchan::mod_loader::Module guest;
            assert(guest.open(bytes.data() + 20, bytes.size() - 20, Host::call, &host));
            assert(guest.event(SC_CONTEXT_CREATED));
            const bool active = driver == Driver::rs30x && button;
            assert(host.listening == active && host.uart.frames.empty());
            auto input = [&](uint32_t code, bool pressed) {
                host.input = {SC_BUTTON, code, 0, 0, 0, pressed};
                assert(guest.event(SC_INPUT_CHANGED));
            };
            input(SC_BUTTON_B, true);
            input(SC_BUTTON_A, false);
            assert(host.uart.frames.empty());
            for (bool pressed : {true, false, true, true})
                input(SC_BUTTON_A, pressed);
            assert(guest.event(SC_CLOSE) && !host.listening);
            if (active)
                assert(host.uart.frames == expected);
            else
                assert(host.uart.frames.empty());
        }
    }
}
