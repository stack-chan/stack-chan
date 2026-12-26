#include "../../../../../runtime/stackchan_inputs.hpp"
#include <board/board.hpp>
#include <board/cores3.hpp>
#include <board/i2c.hpp>
#include <board/py32.hpp>
#include <freertos/task.h>

#include <array>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace {
using namespace stackchan;
using namespace stackchan::board;

constexpr uint8_t py32 = 0x6f, imu = 0x69, panel = 0x68, axp = 0x34, aw = 0x58, ina = 0x41;

struct Hardware {
    std::array<std::array<uint8_t, 257>, 128> registers{};
    unsigned elapsed{}, readyAt{}, transferred{};
    bool reset{}, failedTransfer{}, stuckServo{}, failedDirection{}, servoRaised{}, failedKey{},
        failedPanel{};
    uint8_t imuStatus{1};

    Hardware() {
        registers[py32][0x02] = 1;
        registers[py32][0x05] = 0x43; // simulate previous ESP boot with power still on
        registers[aw][0x02] = 5;
        registers[aw][0x03] = 3;
        registers[imu][0] = 0x24;
        registers[ina][0xff] = 0x22;
        registers[ina][0x100] = 0x60;
    }
} hw;

bool online(uint8_t device, uint32_t hz) {
    assert(hw.reset);
    if (device == py32 || device == panel)
        assert(hz <= 100'000);
    return device != py32 || hw.elapsed >= hw.readyAt;
}

template <class T> sc_status call(input::Port& port, unsigned op, T& data) {
    return port.call(op, reinterpret_cast<uint8_t*>(&data), sizeof(data));
}

void testStartup() {
    hw.readyAt = 1200;
    auto board = Board::begin();
    assert(board && board->kind() == BoardKind::M5Base && profile_for(board->kind()).has_camera);
    auto cfg = board->servo_bus_config();
    assert(cfg.uart == UART_NUM_1 && cfg.tx == GPIO_NUM_6 && cfg.rx == GPIO_NUM_7 && !cfg.echo_cancel);
    assert(!hw.servoRaised && hw.registers[py32][0x05] == 0x42);
    assert(board->set_servo_power(true) && hw.registers[py32][0x05] == 0x43);
    assert(board->set_servo_power(false) && hw.registers[py32][0x05] == 0x42);
    assert(hw.registers[aw][0x02] == 7 && hw.registers[aw][0x03] == 0x83);

    hw = {};
    hw.stuckServo = true;
    auto failed = Board::begin();
    assert(!failed && failed.error() == Error::ServoPower && !hw.servoRaised);
    hw = {};
    hw.failedDirection = true;
    assert(!Board::begin() && !hw.servoRaised);
    hw = {};
    hw.registers[py32][0x02] = 0xff;
    assert(!Board::begin() && !hw.servoRaised);

    hw = {};
    hw.readyAt = 2000;
    auto takao = Board::begin();
    assert(takao && takao->kind() == BoardKind::TakaoBase && !profile_for(takao->kind()).has_camera);
    cfg = takao->servo_bus_config();
    assert(cfg.uart == UART_NUM_1 && cfg.tx == GPIO_NUM_2 && cfg.rx == GPIO_NUM_1 && cfg.echo_cancel);
    assert(!takao->batteryPercent());
    assert(takao->set_servo_power(true) && !hw.servoRaised);

    for (uint8_t outputs : {0x05, 0x07}) {
        hw = {};
        hw.registers[aw][0x02] = outputs;
        hw.registers[axp][0x00] = 0x20; // USB, no battery
        hw.registers[axp][0x36] = 0x12; // TS > 2 V
        assert(Board::begin() && hw.registers[aw][0x02] == 0x05);
    }
}

void testImu() {
    hw = {};
    hw.failedTransfer = true;
    auto failed = Board::begin();
    assert(failed && !failed->hasImu() && !failed->acceleration());
    hw = {};
    hw.imuStatus = 3; // config error is nonzero
    auto rejected = Board::begin();
    assert(rejected && !rejected->hasImu());
}

void testPowerAndLeds(Board& board) {
    auto& status = hw.registers[axp][0x00];
    status = 0x08;
    hw.registers[axp][0xa4] = 83;
    hw.registers[ina][0x02] = 0x0b;
    hw.registers[ina][0x03] = 0xe0; // 3040 counts = 3.8 V
    assert(board.batteryPercent() == 83);
    status = 0;
    assert(board.batteryPercent() == 55);
    hw.registers[ina][0x02] = hw.registers[ina][0x03] = 0;
    assert(!board.batteryPercent());

    HeadLeds strip;
    assert(strip.begin());
    strip.set(0, 255, 0, 0);
    strip.set(11, 0, 255, 0);
    assert(strip.show());
    const auto& led = hw.registers[py32];
    assert(led[0x30] == 0 && led[0x31] == 0xf8 && led[0x46] == 0xe0 && led[0x47] == 0x07);
    assert(led[0x24] == (12 | 0x40) && !hw.servoRaised);
}

void testInput(Board& board) {
    auto& port = input::device(board);
    sc_input_caps caps{};
    assert(call(port, SC_INPUT_CAPS, caps) == SC_OK && caps.sources == (SC_IMU | SC_TOUCH_PANEL | SC_BUTTON));
    sc_input_command button{SC_BUTTON, 1};
    assert(call(port, SC_INPUT_LISTEN, button) == SC_OK);
    hw.registers[axp][0x49] = 0x84;
    assert(port.poll(100) && port.pending());
    sc_input_event event{};
    assert(call(port, SC_INPUT_NEXT, event) == SC_OK && event.kind == SC_BUTTON && event.pressed);
    assert(hw.registers[axp][0x49] == 0x80);
    hw.failedKey = true;
    assert(!port.poll(200));
    hw.failedKey = false;
    assert(port.poll(300) && port.pending());
    assert(call(port, SC_INPUT_NEXT, event) == SC_OK && event.kind == SC_BUTTON && !event.pressed);

    sc_panel_config config{50, 12, 1, 5};
    assert(call(port, SC_INPUT_CONFIGURE_PANEL, config) == SC_OK);
    hw.registers[panel][0x10] = 0x27;
    hw.registers[panel][0x12] = 0xc0;
    port.poll(400);
    sc_panel_sample sample{};
    assert(call(port, SC_INPUT_PANEL_SAMPLE, sample) == SC_OK);
    assert(sample.count == 12 && sample.channels[0] == 3 && sample.channels[1] == 1 &&
           sample.channels[2] == 2 && sample.channels[11] == 3);
    hw.failedPanel = true;
    config = {50, 3, 0, 3};
    assert(call(port, SC_INPUT_CONFIGURE_PANEL, config) == SC_IO);
    assert(hw.registers[panel][0x02] == 0xdd);

    sc_input_command motion{SC_IMU, 1};
    assert(call(port, SC_INPUT_LISTEN, motion) == SC_OK && call(port, SC_INPUT_RUN, motion) == SC_OK);
    hw.registers[imu][0x03] = 0x80;
    hw.registers[imu][0x11] = 0xf0; // -1 g on sensor Z
    auto a = board.acceleration();
    assert(a && std::fabs(a->x + 9.80665f) < 0.001f && a->y == 0 && a->z == 0);
    port.poll(500);
    port.poll(600);
    assert(port.poll(700) && port.pending());
    assert(call(port, SC_INPUT_NEXT, event) == SC_OK && event.kind == SC_IMU &&
           event.code == SC_FALLEN_RIGHT);
}
} // namespace

void vTaskDelay(unsigned ticks) {
    hw.elapsed += ticks;
}

namespace stackchan::board {
bool beginCoreS3() {
    hw.reset = true;
    return true;
}

bool readRegister(uint8_t device, uint8_t reg, uint8_t* data, size_t length, uint32_t hz) {
    if (!online(device, hz) || (device == axp && reg == 0x49 && hw.failedKey))
        return false;
    std::memcpy(data, &hw.registers[device][reg], length);
    return true;
}

bool writeRegister8(uint8_t device, uint8_t reg, uint8_t value, uint32_t hz) {
    return writeRegister(device, reg, &value, 1, hz);
}

bool writeRegister(uint8_t device, uint8_t reg, const uint8_t* data, size_t length, uint32_t hz) {
    if (!online(device, hz))
        return false;
    auto& regs = hw.registers[device];
    if (device == py32 && reg == 0x03 && hw.failedDirection)
        return false;
    if (device == py32 && reg == 0x05 && hw.stuckServo)
        return true;
    if (device == panel && reg == 0x04 && hw.failedPanel) {
        hw.failedPanel = false;
        return false;
    }
    if (device == imu && reg == 0x5e) {
        const unsigned address = (regs[0x5b] | (regs[0x5c] << 4)) * 2;
        assert(address == hw.transferred);
        if (hw.failedTransfer && address)
            return false;
        hw.transferred += length;
        return true;
    }
    if (device == imu && reg == 0x59 && *data && hw.transferred == 8192)
        regs[0x21] = hw.imuStatus;
    if (device == axp && reg == 0x49)
        regs[reg] &= ~*data;
    else
        std::memcpy(&regs[reg], data, length);
    if (device == py32 && (regs[0x03] & regs[0x05] & 1))
        hw.servoRaised = true;
    return true;
}
} // namespace stackchan::board

int main() {
    testStartup();
    testImu();
    hw = {};
    auto board = Board::begin();
    assert(board && board->hasImu() && board->hasTouchPanel());
    testPowerAndLeds(*board);
    testInput(*board);
    std::puts("PASS base selection, servo shutdown, LEDs, battery, Si12T, power key and BMI270");
}
