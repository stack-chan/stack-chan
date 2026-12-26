// SPDX-FileCopyrightText: 2026 Kenta IDA <fuga@fugafuga.org>
// SPDX-License-Identifier: BSL-1.0

#pragma once

#include <cstdint>
#include <tl/expected.hpp>

#include "scs_servo/scs_bus.hpp"
#include "scs_servo/scs_error.hpp"

namespace stackchan::scs_servo {

// SCS0009 default servo IDs for Stack-chan CoreS3 base.
inline constexpr std::uint8_t kYawId = 1;
inline constexpr std::uint8_t kPitchId = 2;

class ScsServo {
  public:
    ScsServo(ScsBus& bus, std::uint8_t id) noexcept : bus_{bus}, id_{id} {}

    tl::expected<void, ScsError> ping();
    tl::expected<void, ScsError> enable_torque(bool on);
    tl::expected<void, ScsError> write_goal_position(std::uint16_t raw, std::uint16_t time_ms,
                                                     std::uint16_t speed);
    tl::expected<std::uint16_t, ScsError> read_present_position();

  private:
    ScsBus& bus_;
    std::uint8_t id_;
};

} // namespace stackchan::scs_servo
