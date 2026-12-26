// SPDX-FileCopyrightText: 2026 Kenta IDA <fuga@fugafuga.org>
// SPDX-License-Identifier: BSL-1.0
#include <algorithm>
#include <cstdint>
#include <random>

#include "internal.hpp"
#include "synth_dsp.hpp"

namespace stackchan::jtts::internal {

void render_segments(std::span<const Segment> segs, std::span<std::int16_t> out, float fs, float fscale) {
    using namespace dsp;
    auto next = out.begin();
    Resonator c1, c2, c3, c4, c5, np;
    AntiResonator nz;
    Biquad p1, p2, p3;
    HighPass1 fric_hp, fric_hp2;
    Biquad fric_peak;
    GlottalSource voice;
    voice.set_oq(0.56f);
    std::mt19937 rng(0xC0DECAFEu);
    auto noise = [&]() {
        std::uint32_t v = rng();
        return (static_cast<float>(v) / static_cast<float>(0xFFFFFFFFu)) * 2.0f - 1.0f;
    };

    c4.set(3300.0f * fscale, 280.0f, fs);
    c5.set(3850.0f * fscale, 320.0f, fs);

    const float nasal_pole_hz = kNasalPoleHz * fscale;
    const float nasal_bw = kNasalBwHz;
    np.set(nasal_pole_hz, nasal_bw, fs);
    nz.set(nasal_pole_hz, nasal_bw, fs);

    constexpr float step_ms = 5.0f;
    const std::size_t step_samples =
        std::max<std::size_t>(1, static_cast<std::size_t>(step_ms * 0.001f * fs));

    constexpr float kNoiseGain = 1.73205081f;
    constexpr float kVoicedMakeup = 0.015f;

    constexpr float kSibilantGain = 0.35f;
    constexpr float kPalatalGain = 0.45f;
    constexpr float kFricPeakMix = 1.0f;

    for (const Segment& seg : segs) {
        std::size_t total = seg.samples(fs);
        if (total == 0)
            continue;

        const FricationShape fshape = seg.start.fric_shape;
        const float fric_fmax = 0.45f * fs;
        auto fclamp = [fric_fmax](float f) { return f < fric_fmax ? f : fric_fmax; };
        if (fshape == FricationShape::Sibilant) {
            fric_hp.set(fclamp(4000.0f * fscale), fs);
            fric_hp2.set(fclamp(4000.0f * fscale), fs);
            fric_peak.set_bpf(fclamp(6500.0f * fscale), 2000.0f, fs);
        } else if (fshape == FricationShape::Palatal) {
            fric_hp.set(fclamp(2000.0f * fscale), fs);
            fric_peak.set_bpf(fclamp(3000.0f * fscale), 1500.0f, fs);
        }

        std::size_t k = 0;
        while (k < total) {
            std::size_t n = std::min(step_samples, total - k);
            float t = static_cast<float>(k + n / 2) / static_cast<float>(total);

            float f1 = lerp(seg.start.f1, seg.end.f1, t);
            float f2 = lerp(seg.start.f2, seg.end.f2, t);
            float f3 = lerp(seg.start.f3, seg.end.f3, t);
            float bw1 = lerp(seg.start.bw1, seg.end.bw1, t);
            float bw2 = lerp(seg.start.bw2, seg.end.bw2, t);
            float bw3 = lerp(seg.start.bw3, seg.end.bw3, t);
            float a1 = lerp(seg.start.a1, seg.end.a1, t);
            float a2 = lerp(seg.start.a2, seg.end.a2, t);
            float a3 = lerp(seg.start.a3, seg.end.a3, t);
            float voicing = lerp(seg.start.voicing, seg.end.voicing, t);
            float frication = lerp(seg.start.frication, seg.end.frication, t);
            float f0_base = lerp(seg.start.f0_hz, seg.end.f0_hz, t);
            float aspiration = lerp(seg.start.aspiration, seg.end.aspiration, t);
            float nasal = lerp(seg.start.nasal, seg.end.nasal, t);
            float nasal_zhz = lerp(seg.start.nasal_zero_hz, seg.end.nasal_zero_hz, t);
            float zero_hz = nasal_pole_hz + nasal * (nasal_zhz - nasal_pole_hz);

            c1.set_target(f1, bw1, fs, static_cast<int>(n));
            c2.set_target(f2, bw2, fs, static_cast<int>(n));
            c3.set_target(f3, bw3, fs, static_cast<int>(n));
            nz.set_target(zero_hz, nasal_bw, fs, static_cast<int>(n));
            p1.set_bpf(f1, bw1, fs);
            p2.set_bpf(f2, bw2, fs);
            p3.set_bpf(f3, bw3, fs);

            const float voiced_amp = a1;

            for (std::size_t j = 0; j < n; ++j) {
                float pulse = voice.tick(f0_base, fs);
                rng();
                float frication_noise = noise() * kNoiseGain;
                float aspiration_noise = noise() * kNoiseGain;
                float voiced_src = voicing * pulse + aspiration * aspiration_noise;
                float voiced = c5.process(
                    c4.process(c3.process(c2.process(c1.process(nz.process(np.process(voiced_src)))))));
                voiced *= voiced_amp * kVoicedMakeup;

                if (voicing > 0.01f) {
                    frication_noise *= 0.5f + 0.5f * voice.openness();
                }
                float fric_src = frication * frication_noise;
                float fric;
                if (fshape == FricationShape::Formant) {
                    fric = a1 * p1.process(fric_src) + a2 * p2.process(fric_src) + a3 * p3.process(fric_src);
                } else {
                    float hp = fric_hp.process(fric_src);
                    if (fshape == FricationShape::Sibilant) {
                        hp = fric_hp2.process(hp);
                    }
                    float shaped = hp + kFricPeakMix * fric_peak.process(hp);
                    fric =
                        a3 * shaped * ((fshape == FricationShape::Sibilant) ? kSibilantGain : kPalatalGain);
                }

                float y = (voiced + fric) * 0.6f;
                *next++ = to_i16(y);
            }
            k += n;
        }
    }
}

} // namespace stackchan::jtts::internal
