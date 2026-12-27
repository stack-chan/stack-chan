// SPDX-FileCopyrightText: 2026 Kenta IDA <fuga@fugafuga.org>
// SPDX-License-Identifier: BSL-1.0
#include "jtts/jtts.hpp"
#include "internal.hpp"

#include <algorithm>
#include <memory>
#include <new>
#include <vector>

namespace stackchan::jtts {

namespace {
void apply_formant_scale(std::vector<internal::Segment>& segs, float scale) {
    if (scale == 1.0f)
        return;
    auto scale_frame = [scale](internal::FormantFrame& f) {
        f.f1 *= scale;
        f.f2 *= scale;
        f.f3 *= scale;
        f.bw1 *= scale;
        f.bw2 *= scale;
        f.bw3 *= scale;
        f.nasal_zero_hz *= scale;
    };
    for (auto& s : segs) {
        scale_frame(s.start);
        scale_frame(s.end);
    }
}

std::vector<std::u32string_view> split_clauses(std::u32string_view text) {
    std::vector<std::u32string_view> clauses;
    std::vector<Mora> scratch;
    std::size_t start = 0;
    for (std::size_t end = 1; end <= text.size(); ++end) {
        constexpr std::u32string_view punctuation = U"、。，,．.";
        if (end < text.size() && punctuation.find(text[end - 1]) == punctuation.npos)
            continue;

        auto part = text.substr(start, end - start);
        if (internal::parse_kana(part, scratch)) {
            clauses.push_back(part);
        } else if (clauses.empty()) {
            continue;
        } else {
            auto& previous = clauses.back();
            previous = {previous.data(), previous.size() + part.size()};
        }
        start = end;
    }
    return clauses;
}
} // namespace

StreamResult synthesize_stream(std::u32string_view kana, const PcmSink& sink, const Options& options) {
    const float rate = static_cast<float>(options.sample_rate_hz);
    const float f0 = options.voice == Voice::Female ? 210.0f : 130.0f;
    const float scale = options.voice == Voice::Female ? 1.17f : 1.0f;
    const auto clauses = split_clauses(kana);
    bool emitted = false;
    for (std::size_t i = 0; i < clauses.size(); ++i) {
        std::vector<Mora> moras;
        internal::parse_kana(clauses[i], moras);
        internal::apply_devoicing(moras);
        std::vector<internal::Segment> segments;
        internal::build_segments(moras, segments, f0);
        if (segments.empty())
            continue;
        apply_formant_scale(segments, scale);
        internal::apply_prosody(segments);

        const std::size_t pause = i + 1 < clauses.size() ? options.sample_rate_hz * 420 / 1000 : 0;
        std::size_t samples = pause;
        for (const auto& segment : segments)
            samples += segment.samples(rate);
        std::unique_ptr<std::int16_t[]> storage{new (std::nothrow) std::int16_t[samples]};
        if (!storage)
            return StreamResult::OutOfMemory;
        const std::span pcm{storage.get(), samples};
        internal::render_segments(segments, pcm.first(samples - pause), rate, scale);
        std::fill_n(pcm.last(pause).begin(), pause, 0);
        if (!sink(pcm))
            return StreamResult::Cancelled;
        emitted = true;
    }
    return emitted ? StreamResult::Complete : StreamResult::InvalidKana;
}
} // namespace stackchan::jtts
