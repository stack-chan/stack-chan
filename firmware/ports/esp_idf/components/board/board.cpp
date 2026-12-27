// SPDX-FileCopyrightText: 2026 Kenta IDA <fuga@fugafuga.org>
// SPDX-License-Identifier: BSL-1.0

#include "board/board.hpp"
#include "board/cores3.hpp"
#include "board/i2c.hpp"
#include "devices.hpp"

#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

namespace stackchan::board {
namespace {
constexpr uint8_t si12t = 0x68;
constexpr uint32_t panelHz = 100'000;
} // namespace

tl::expected<Board, Error> Board::begin() {
    if (!beginCoreS3())
        return tl::unexpected{Error::Display};
    if (!beginPower())
        return tl::unexpected{Error::Power};

    // The PY32 may need up to 1.2 seconds after a cold start.
    bool responded = false, ready = false;
    for (int attempt = 0; attempt < 6; ++attempt) {
        vTaskDelay(pdMS_TO_TICKS(200));
        uint8_t version;
        if (readPy32Version(version)) {
            responded = true;
            if (version != 0 && version != 0xff) {
                ready = true;
                break;
            }
        }
    }
    // An expander which acknowledges but never finishes booting is not a Takao base.
    if (responded && (!ready || !disableServosAtBoot()))
        return tl::unexpected{Error::ServoPower};
    const auto kind = ready ? BoardKind::M5Base : BoardKind::TakaoBase;
    Board board(kind);
    board.ina226_ = kind == BoardKind::M5Base && beginIna226();
    board.panel_ = board.beginPanel();
    board.imu_ = beginBmi270();
    ESP_LOGI("board", "base=%s Si12T=%d BMI270=%d INA226=%d",
             kind == BoardKind::M5Base ? "M5Base" : "TakaoBase", board.panel_, board.imu_, board.ina226_);
    return board;
}

ServoBusConfig Board::servo_bus_config() const {
    if (kind_ == BoardKind::TakaoBase)
        return {UART_NUM_1, GPIO_NUM_2, GPIO_NUM_1, 1'000'000, true};
    return {UART_NUM_1, GPIO_NUM_6, GPIO_NUM_7, 1'000'000, false};
}

bool Board::beginPanel() {
    // Enable all channels, pulse reset, then set a seven-scan debounce and low sensitivity.
    for (uint8_t reg = 0x0a; reg <= 0x0f; ++reg)
        if (!writeRegister8(si12t, reg, 0, panelHz))
            return false;
    return writeRegister8(si12t, 0x09, 0x0f, panelHz) && writeRegister8(si12t, 0x09, 0x07, panelHz) &&
           writeRegister8(si12t, 0x08, 0x25, panelHz) && setSensitivity(0, 3);
}

bool Board::setSensitivity(unsigned type, unsigned level) const {
    const uint8_t value = ((type << 3) | level) * 0x11;
    for (uint8_t reg = 0x02; reg <= 0x06; ++reg)
        if (!writeRegister8(si12t, reg, value, panelHz))
            return false;
    return true;
}

bool Board::readPanel(uint8_t* channels, unsigned count) const {
    uint8_t raw[3]{};
    if (!panel_ || !count || count > 12 || !readRegister(si12t, 0x10, raw, (count + 3) / 4, panelHz))
        return false;
    for (unsigned i = 0; i < count; ++i)
        channels[i] = (raw[i / 4] >> (2 * (i % 4))) & 3;
    return true;
}

} // namespace stackchan::board
