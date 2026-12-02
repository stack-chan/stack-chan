#include "../../../ports/esp_idf/components/robot_io/servo_drivers.hpp"
#include "../../../runtime/stackchan_scs_calibration.hpp"
#include "stackchan/mod.hpp"
#include <array>
#include <cassert>
#include <tuple>
#include <vector>

extern "C" int32_t stackchan_event(uint32_t);
using namespace stackchan;
using namespace robot_io::servo;
using Transfer = std::tuple<char, unsigned, unsigned, unsigned>;
struct RegistersMock final : Registers {
    std::vector<Transfer> transactions;
    unsigned raw[2]{400, 640}, current[2]{17, 27}, stored[2]{17, 27};
    bool unlocked[2]{};
    unsigned failAt{};
    bool write(uint8_t id, uint8_t reg, const uint8_t* bytes, size_t n) override {
        unsigned v = n == 2 ? unsigned(bytes[0] * 256 + bytes[1]) : bytes[0];
        transactions.emplace_back('W', id, reg, v);
        if (transactions.size() == failAt)
            return false;
        const auto i = id - 1;
        if (reg == 48)
            unlocked[i] = !v;
        if (reg == 31) {
            current[i] = v;
            if (unlocked[i])
                stored[i] = v;
        }
        return true;
    }
    bool read(uint8_t id, uint8_t reg, uint8_t* bytes, size_t n) override {
        assert(n == 2 && (reg == 56 || reg == 31));
        const unsigned v = (reg == 56 ? raw : current)[id - 1];
        transactions.emplace_back('R', id, reg, v);
        if (transactions.size() == failAt)
            return false;
        bytes[0] = uint8_t(v >> 8);
        bytes[1] = uint8_t(v);
        return true;
    }
} regs;
SerialMotion motion(Driver::scservo, regs, 1, 2);
uint64_t now{};
uint32_t delayMs{}, physical = 7, drawerAdded{};
sc_input_event input{};
double observed[4]{};
extern "C" int32_t stackchan_call(uint32_t op, void* p, uint32_t size) {
    switch (op) {
    case SC_SCS_CALIBRATION: {
        assert(size == sizeof(sc_scs_request));
        auto& request = *static_cast<sc_scs_request*>(p);
        auto result = scsCalibration(motion, request, observed);
        request.now_ms = now;
        return result;
    }
    case SC_INPUT_CAPS:
        *static_cast<sc_input_caps*>(p) = {SC_BUTTON, physical};
        break;
    case SC_INPUT_LISTEN:
        break;
    case SC_INPUT_NEXT:
        *static_cast<sc_input_event*>(p) = input;
        input = {};
        break;
    case SC_SCHEDULE:
        delayMs = *static_cast<uint32_t*>(p);
        break;
    case SC_DRAWER_ADD:
        ++drawerAdded;
        break;
    case SC_DRAWER_REMOVE:
        --drawerAdded;
        break;
    default:
        return SC_UNAVAILABLE;
    }
    return SC_OK;
}
void button(sc_button_name name, bool down) {
    input.kind = SC_BUTTON;
    input.code = name;
    input.pressed = down;
    assert(stackchan_event(SC_INPUT_CHANGED) == SC_OK);
}
void expect(std::initializer_list<Transfer> expected) {
    assert(regs.transactions == std::vector<Transfer>(expected));
    regs.transactions.clear();
}
int main() {
    assert(stackchan_event(SC_CONTEXT_CREATED) == SC_OK && delayMs == 1000);
    expect({{'W', 1, 31, 0}, {'W', 2, 31, 0}});
    assert(regs.stored[0] == 17 && regs.stored[1] == 27);
    button(SC_BUTTON_A, false);
    button(SC_BUTTON_B, false);
    expect({});
    button(SC_BUTTON_A, true);
    expect({{'R', 1, 56, 400}, {'W', 1, 31, 0x800b}, {'W', 1, 48, 0}, {'W', 1, 31, 0x800b}, {'W', 1, 48, 1}});
    assert(regs.stored[0] == 0x800b && regs.stored[1] == 27);
    button(SC_BUTTON_B, true);
    expect({{'R', 2, 56, 640}, {'W', 2, 31, 35}, {'W', 2, 48, 0}, {'W', 2, 31, 35}, {'W', 2, 48, 1}});
    assert(regs.stored[1] == 35 && !regs.unlocked[1]);
    now = 700;
    button(SC_BUTTON_C, false);
    expect({});
    button(SC_BUTTON_C, true);
    expect({{'W', 2, 42, 691}, {'W', 1, 42, 451}});
    assert(delayMs == 300);
    now = 1000;
    assert(stackchan_event(SC_TIMER) == SC_OK && delayMs == 200);
    expect({{'R', 1, 56, 400}, {'R', 2, 56, 640}, {'R', 1, 31, 0x800b}, {'R', 2, 31, 35}});
    assert(observed[0] == 90 && observed[1] == 90 && observed[2] == -11 && observed[3] == 35);
    now = 1199;
    assert(stackchan_event(SC_TIMER) == SC_OK && delayMs == 1);
    expect({});
    now = 1200;
    assert(stackchan_event(SC_TIMER) == SC_OK && delayMs == 800);
    expect({{'W', 2, 40, 0}, {'W', 1, 40, 0}});
    regs.failAt = 1;
    button(SC_BUTTON_B, true);
    expect({{'R', 2, 56, 640}});
    regs.failAt = 4;
    button(SC_BUTTON_B, true);
    expect({{'R', 2, 56, 640}, {'W', 2, 31, 0}, {'W', 2, 48, 0}, {'W', 2, 31, 0}, {'W', 2, 48, 1}});
    assert(!regs.unlocked[1] && regs.stored[1] == 35);
    regs.failAt = 1;
    button(SC_BUTTON_C, true);
    expect({{'W', 2, 42, 512}});
    assert(stackchan_event(SC_CLOSE) == SC_OK && delayMs == 0);
    expect({});
    regs.failAt = 0;
    physical = 0;
    assert(stackchan_event(SC_CONTEXT_CREATED) == SC_OK && drawerAdded == 3);
    expect({{'W', 1, 31, 0}, {'W', 2, 31, 0}});
    assert(stackchan_event(SC_DRAWER_ACTION_BASE + 3) == SC_OK);
    expect({{'W', 2, 42, 512}, {'W', 1, 42, 512}});
    assert(stackchan_event(SC_CLOSE) == SC_OK && drawerAdded == 0);
    expect({{'W', 2, 40, 0}, {'W', 1, 40, 0}});
    for (auto protocol : {Driver::board, Driver::none, Driver::pwm, Driver::rs30x, Driver::dynamixel}) {
        SerialMotion other(protocol, regs, 1, 2);
        assert(scsCalibration(other, {SC_SCS_ZERO, 0, 0}, observed) == SC_UNAVAILABLE);
    }
    assert(scsCalibration(motion, {999, 0, 0}, observed) == SC_INVALID);
    assert(scsCalibration(motion, {SC_SCS_CAPTURE, 2, 0}, observed) == SC_INVALID);
    expect({});
}
