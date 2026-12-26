// SPDX-FileCopyrightText: 2026 Kenta IDA <fuga@fugafuga.org>
// SPDX-License-Identifier: BSL-1.0
#pragma once

#include <cstdint>
#include <functional>
#include <span>
#include <string_view>

namespace stackchan::jtts {

enum class Voice : std::uint8_t { Male, Female };

struct Options {
    std::uint32_t sample_rate_hz = 16000;
    Voice voice = Voice::Male;
};

// The PCM span is valid only during the callback. Returning false stops synthesis.
using PcmSink = std::function<bool(std::span<const std::int16_t>)>;

// Render one clause at a time, including the pause before the next clause.
// Returns false for an unreadable input or when the sink stops early.
bool synthesize_stream(std::u32string_view kana, const PcmSink& sink, const Options& options);

} // namespace stackchan::jtts
