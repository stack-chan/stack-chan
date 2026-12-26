// SPDX-FileCopyrightText: 2026 Kenta IDA <fuga@fugafuga.org>
// SPDX-License-Identifier: BSL-1.0

#include "board/py32.hpp"
#include "board/board.hpp"
#include "board/i2c.hpp"
#include "devices.hpp"

namespace stackchan::board {
namespace {
constexpr uint8_t py32 = 0x6f;
constexpr uint32_t hz = 100'000;
constexpr uint8_t servoEnable = 1u << 0; // PY32 P0
constexpr uint8_t head = 1u << (13 - 8); // PY32 P13
constexpr uint8_t outputLow = 0x05;

bool changeBits(uint8_t reg, uint8_t mask, bool on) {
    uint8_t value;
    return readRegister(py32, reg, &value, 1, hz) &&
           writeRegister8(py32, reg, on ? value | mask : value & ~mask, hz);
}

bool configureOutput(uint8_t bank, uint8_t mask) {
    return changeBits(0x03 + bank, mask, true) &&  // output
           changeBits(0x0b + bank, mask, false) && // no pull-down
           changeBits(0x09 + bank, mask, true);    // pull-up
}
} // namespace

bool readPy32Version(uint8_t& version) {
    return readRegister(py32, 0x02, &version, 1, hz);
}

bool disableServosAtBoot() {
    // Set the output latch low before switching direction. The PY32 can survive an ESP reset.
    uint8_t value;
    return changeBits(outputLow, servoEnable, false) && readRegister(py32, outputLow, &value, 1, hz) &&
           !(value & servoEnable) && configureOutput(0, servoEnable) &&
           readRegister(py32, 0x03, &value, 1, hz) && (value & servoEnable) &&
           readRegister(py32, outputLow, &value, 1, hz) && !(value & servoEnable);
}

tl::expected<void, Error> Board::set_servo_power(bool on) {
    if (kind_ == BoardKind::M5Base && !changeBits(outputLow, servoEnable, on))
        return tl::unexpected{Error::ServoPower};
    return {};
}

bool HeadLeds::begin() {
    return configureOutput(1, head) && changeBits(0x14, head, false) && // push-pull
           writeRegister8(py32, 0x24, count, hz);
}

void HeadLeds::set(size_t index, uint8_t r, uint8_t g, uint8_t b) {
    if (index >= count)
        return;
    const auto color = rgb565(r, g, b);
    bytes_[index * 2] = uint8_t(color);
    bytes_[index * 2 + 1] = uint8_t(color >> 8);
}

bool HeadLeds::show() const {
    // PY32 expects one little-endian RGB565 burst followed by the count with bit 6 set.
    return writeRegister(py32, 0x30, bytes_.data(), bytes_.size(), hz) &&
           writeRegister8(py32, 0x24, count | 0x40, hz);
}

} // namespace stackchan::board
