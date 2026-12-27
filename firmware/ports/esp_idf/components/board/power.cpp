// SPDX-FileCopyrightText: 2026 Kenta IDA <fuga@fugafuga.org>
// SPDX-License-Identifier: BSL-1.0

#include "board/board.hpp"
#include "board/i2c.hpp"
#include "devices.hpp"

namespace stackchan::board {
namespace {
constexpr uint8_t axp2101 = 0x34;
constexpr uint8_t aw9523 = 0x58;
constexpr uint8_t ina226 = 0x41;
constexpr uint8_t batteryPresent = 0x08;
constexpr uint8_t vbusGood = 0x20;

std::optional<uint16_t> readBigEndian(uint8_t address, uint8_t reg) {
    uint8_t bytes[2];
    if (!readRegister(address, reg, bytes, sizeof(bytes)))
        return {};
    return uint16_t((bytes[0] << 8) | bytes[1]);
}

bool configureBusPower() {
    uint8_t status;
    if (!readRegister(axp2101, 0x00, &status, 1))
        return false;
    bool inhibit = false;
    // Preserve the CoreS3 external supply interlock. With USB power and no battery,
    // a TS reading above 2 V inhibits the 5 V bus output (0.5 mV/count, 14-bit ADC).
    if ((status & (batteryPresent | vbusGood)) == vbusGood) {
        auto raw = readBigEndian(axp2101, 0x36);
        if (!raw)
            return false;
        const unsigned ts = *raw & 0x3fff;
        inhibit = ts > 4000 && ts < 16375;
    }
    // The AW9523 output latch can retain BUS_EN across an ESP reset.
    constexpr uint8_t busEnable = 0x02;
    uint8_t outputs;
    return readRegister(aw9523, 0x02, &outputs, 1) &&
           writeRegister8(aw9523, 0x02, inhibit ? outputs & ~busEnable : outputs | busEnable);
}

unsigned batteryFromVoltage(float volts) {
    struct Point {
        float voltage;
        unsigned percent;
    };
    static constexpr Point curve[] = {{3.30f, 0},  {3.40f, 8},  {3.50f, 18}, {3.60f, 30}, {3.70f, 45},
                                      {3.80f, 55}, {3.90f, 65}, {4.00f, 80}, {4.10f, 90}, {4.20f, 100}};
    if (volts <= curve[0].voltage)
        return 0;
    auto low = curve[0];
    for (const auto& high : curve) {
        if (volts <= high.voltage) {
            const float t = (volts - low.voltage) / (high.voltage - low.voltage);
            return low.percent + unsigned((high.percent - low.percent) * t + 0.5f);
        }
        low = high;
    }
    return 100;
}
} // namespace

bool beginPower() {
    // LovyanHAL already enabled the AXP2101 LDOs, camera, SD, display and backlight.
    // Keep the AW9523 reset and speaker outputs intact when enabling the boost converter.
    uint8_t outputs;
    if (!readRegister(aw9523, 0x03, &outputs, 1) || !writeRegister8(aw9523, 0x03, outputs | 0x80))
        return false;
    return writeRegister8(axp2101, 0x92, 13) &&   // ALDO1, 1.8 V AW88298
           writeRegister8(axp2101, 0x93, 28) &&   // ALDO2, 3.3 V ES7210
           writeRegister8(axp2101, 0x27, 0x00) && // power key hold 1 s, shutdown 4 s
           writeRegister8(axp2101, 0x69, 0x11) && // charge indicator
           writeRegister8(axp2101, 0x10, 0x30) && // PMU common configuration
           writeRegister8(axp2101, 0x30, 0x0f) && // voltage ADCs
           configureBusPower();
}

bool beginIna226() {
    auto id = readBigEndian(ina226, 0xff);
    if (!id || *id != 0x2260)
        return false;
    // Continuous bus and shunt measurements, 16 samples, 1.1 ms per conversion.
    constexpr uint8_t config[]{0x05, 0x27};
    constexpr uint8_t calibration[]{0x08, 0x00}; // 10 mΩ shunt, 250 µA/count
    return writeRegister(ina226, 0x00, config, sizeof(config)) &&
           writeRegister(ina226, 0x05, calibration, sizeof(calibration));
}

std::optional<unsigned> Board::batteryPercent() const {
    uint8_t status, level;
    if (readRegister(axp2101, 0x00, &status, 1) && (status & batteryPresent) &&
        readRegister(axp2101, 0xa4, &level, 1) && level <= 100)
        return level;
    if (ina226_) {
        auto raw = readBigEndian(ina226, 0x02);
        if (raw && *raw && !(*raw & 0x8000))
            return batteryFromVoltage(*raw * 0.00125f);
    }
    return {};
}

std::optional<bool> Board::powerKey() const {
    uint8_t status;
    if (!readRegister(axp2101, 0x49, &status, 1))
        return {};
    const uint8_t pressed = status & 0x0c;
    // Only acknowledge the short/long press flags. Other pending IRQs are write-one-to-clear.
    if (pressed && !writeRegister8(axp2101, 0x49, pressed))
        return {};
    return pressed != 0;
}
} // namespace stackchan::board
