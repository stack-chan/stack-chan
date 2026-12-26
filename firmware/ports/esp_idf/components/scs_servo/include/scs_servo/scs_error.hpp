// SPDX-FileCopyrightText: 2026 Kenta IDA <fuga@fugafuga.org>
// SPDX-License-Identifier: BSL-1.0

#pragma once

#include <cstdint>

namespace stackchan::scs_servo {

enum class ScsError : std::uint8_t {
    UartInit,
    Timeout,
    BadHeader,
    BadLength,
    ChecksumMismatch,
    IdMismatch,
    ServoError,
    BufferTooSmall,
    InvalidArgument,
};

} // namespace stackchan::scs_servo
