// SPDX-FileCopyrightText: 2026 Kenta IDA <fuga@fugafuga.org>
// SPDX-License-Identifier: BSL-1.0

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace stackchan::board {

class HeadLeds {
  public:
    static constexpr unsigned count = 12;

    static constexpr uint16_t rgb565(uint8_t r, uint8_t g, uint8_t b) {
        return uint16_t(((r & 0xf8) << 8) | ((g & 0xfc) << 3) | (b >> 3));
    }
    bool begin();
    void set(size_t index, uint8_t r, uint8_t g, uint8_t b);
    bool show() const;

  private:
    std::array<uint8_t, count * 2> bytes_{};
};
} // namespace stackchan::board
