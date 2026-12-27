// SPDX-FileCopyrightText: 2026 Kenta IDA <fuga@fugafuga.org>
// SPDX-License-Identifier: BSL-1.0
#include <algorithm>

#include "internal.hpp"

namespace stackchan::jtts::internal {

namespace {

constexpr float kRiseMs = 130.0f;
constexpr float kRiseStart = 0.90f;
constexpr float kPeak = 1.05f;
constexpr float kPreFall = 0.94f;
constexpr float kFallMs = 280.0f;
constexpr float kFallRatio = 0.78f;

} // namespace

ProsodyCurve::ProsodyCurve(float total_ms) : total_ms_(total_ms) {
    rise_ms_ = std::min(kRiseMs, total_ms * 0.25f);
    fall_ms_ = std::min(kFallMs, total_ms * 0.50f);
    fall_start_ms_ = total_ms - fall_ms_;
}

float ProsodyCurve::at(float t_ms) const {
    if (total_ms_ <= 0.0f)
        return 1.0f;
    if (t_ms < rise_ms_) {
        float u = t_ms / rise_ms_;
        return kRiseStart + (kPeak - kRiseStart) * u;
    }
    if (t_ms <= fall_start_ms_) {
        float span = fall_start_ms_ - rise_ms_;
        float u = (span > 0.0f) ? (t_ms - rise_ms_) / span : 1.0f;
        return kPeak + (kPreFall - kPeak) * u;
    }
    float u = (t_ms - fall_start_ms_) / fall_ms_;
    if (u > 1.0f)
        u = 1.0f;
    return kPreFall * (1.0f - u * (1.0f - kFallRatio));
}

void apply_prosody(std::vector<Segment>& segs) {
    if (segs.empty())
        return;

    float total_ms = 0.0f;
    for (const auto& s : segs)
        total_ms += s.duration_ms;
    if (total_ms <= 0.0f)
        return;

    const ProsodyCurve curve(total_ms);
    float cursor_ms = 0.0f;
    for (auto& seg : segs) {
        const float seg_start = cursor_ms;
        const float seg_end = cursor_ms + seg.duration_ms;
        cursor_ms = seg_end;
        seg.start.f0_hz *= curve.at(seg_start);
        seg.end.f0_hz *= curve.at(seg_end);
    }
}

} // namespace stackchan::jtts::internal
