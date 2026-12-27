// SPDX-FileCopyrightText: 2026 Kenta IDA <fuga@fugafuga.org>
// SPDX-License-Identifier: BSL-1.0

#pragma once

#include <cstdint>
#include <driver/gpio.h>
#include <driver/uart.h>
#include <optional>
#include <tl/expected.hpp>

namespace stackchan::board {

enum class Error : uint8_t { Power, Display, ServoPower };
enum class BoardKind : uint8_t { M5Base, TakaoBase };
struct BoardProfile {
    bool has_camera;
};
constexpr BoardProfile profile_for(BoardKind kind) {
    return {kind == BoardKind::M5Base};
}

struct ServoBusConfig {
    uart_port_t uart;
    gpio_num_t tx, rx;
    uint32_t baud;
    bool echo_cancel;
};

struct Acceleration {
    float x, y, z; // Robot axes, m/s²
};

class Board {
  public:
    static tl::expected<Board, Error> begin();
    Board(const Board&) = delete;
    Board& operator=(const Board&) = delete;
    Board(Board&&) = default;

    BoardKind kind() const { return kind_; }
    ServoBusConfig servo_bus_config() const;
    bool hasImu() const { return imu_; }
    bool hasTouchPanel() const { return panel_; }

    // Callers hold i2cBus() throughout each operation.
    tl::expected<void, Error> set_servo_power(bool on);
    std::optional<unsigned> batteryPercent() const;
    std::optional<bool> powerKey() const;
    std::optional<Acceleration> acceleration() const;
    bool readPanel(uint8_t* channels, unsigned count) const;
    bool setSensitivity(unsigned type, unsigned level) const;

  private:
    explicit Board(BoardKind kind) : kind_(kind) {}
    bool beginPanel();
    BoardKind kind_;
    bool imu_{}, panel_{}, ina226_{};
};

} // namespace stackchan::board
