// SPDX-FileCopyrightText: 2026 Kenta IDA <fuga@fugafuga.org>
// SPDX-License-Identifier: BSL-1.0
#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

#include "phoneme.hpp"

namespace stackchan::jtts::internal {

constexpr float kNasalPoleHz = 280.0f;
constexpr float kNasalBwHz = 100.0f;

enum class FricationShape : std::uint8_t {
    Formant = 0,
    Sibilant = 1,
    Palatal = 2,
};

struct FormantFrame {
    float f1 = 500.0f, f2 = 1500.0f, f3 = 2500.0f;
    float bw1 = 70.0f, bw2 = 100.0f, bw3 = 150.0f;
    float a1 = 1.0f, a2 = 0.6f, a3 = 0.3f;
    float voicing = 1.0f;
    float frication = 0.0f;
    float f0_hz = 130.0f;
    float nasal = 0.0f;
    float nasal_zero_hz = kNasalPoleHz;
    float aspiration = 0.0f;
    FricationShape fric_shape = FricationShape::Formant;
};

struct Segment {
    FormantFrame start;
    FormantFrame end;
    float duration_ms = 0.0f;

    std::size_t samples(float rate) const {
        return static_cast<std::size_t>(std::lround(duration_ms * 0.001f * rate));
    }
};

bool parse_kana(std::u32string_view kana, std::vector<Mora>& out);

void apply_devoicing(std::vector<Mora>& moras);

class ProsodyCurve {
  public:
    explicit ProsodyCurve(float total_ms);
    float at(float t_ms) const;

  private:
    float total_ms_;
    float rise_ms_;
    float fall_start_ms_;
    float fall_ms_;
};

void apply_prosody(std::vector<Segment>& segs);

void build_segments(std::span<const Mora> moras, std::vector<Segment>& out, float f0);

FormantFrame vowel_frame(Vowel v, bool palatalized);
FormantFrame nasal_frame(Consonant c);
FormantFrame consonant_burst(Consonant c, Vowel next_v);

void render_segments(std::span<const Segment> segs, std::vector<std::int16_t>& out, float sample_rate_hz,
                     float formant_scale);

} // namespace stackchan::jtts::internal
