// SPDX-FileCopyrightText: 2026 Kenta IDA <fuga@fugafuga.org>
// SPDX-License-Identifier: BSL-1.0
#include <algorithm>

#include "internal.hpp"

namespace stackchan::jtts::internal {

namespace {

FormantFrame silent_frame(float f0) {
    FormantFrame s;
    s.voicing = 0.0f;
    s.frication = 0.0f;
    s.a1 = s.a2 = s.a3 = 0.0f;
    s.f0_hz = f0;
    return s;
}

void add_cv_segments(Consonant c, Vowel v, bool palatalized, bool devoiced, float mora_ms, float f0,
                     float prenasal_zero_hz, std::vector<Segment>& out) {
    FormantFrame vowel = vowel_frame(v, palatalized);
    vowel.f0_hz = f0;

    if (devoiced) {
        vowel.voicing = 0.0f;
        vowel.frication = 0.35f;
        vowel.a1 *= 0.55f;
        vowel.a2 *= 0.55f;
        vowel.a3 *= 0.55f;
    }

    auto push_vowel_tail = [&](float consumed) {
        float v_ms = std::max(20.0f, mora_ms - consumed);
        if (prenasal_zero_hz > 0.0f) {
            FormantFrame nasalized = vowel;
            nasalized.nasal = 0.5f;
            nasalized.nasal_zero_hz = prenasal_zero_hz;
            const float ramp_ms = std::min(30.0f, v_ms);
            if (v_ms > ramp_ms) {
                out.push_back({vowel, vowel, v_ms - ramp_ms});
            }
            FormantFrame head = vowel;
            out.push_back({head, nasalized, ramp_ms});
            return;
        }
        out.push_back({vowel, vowel, v_ms});
    };

    if (c == Consonant::None) {
        push_vowel_tail(0.0f);
        return;
    }

    FormantFrame burst = consonant_burst(c, v);
    burst.f0_hz = f0;
    if (palatalized && !is_nasal(c)) {
        burst.f2 += 200.0f;
    }

    const FormantFrame silence = silent_frame(f0);

    if (is_voiceless_stop(c)) {
        const float vot_ms = (c == Consonant::P) ? 15.0f : (c == Consonant::T) ? 25.0f : 45.0f;
        out.push_back({silence, silence, 30.0f});
        out.push_back({burst, burst, 5.0f});
        FormantFrame asp = vowel;
        asp.voicing = 0.0f;
        asp.frication = 0.0f;
        asp.aspiration = 0.6f;
        FormantFrame asp_end = asp;
        asp_end.aspiration = 0.4f;
        out.push_back({asp, asp_end, vot_ms});
        FormantFrame onset = vowel;
        onset.voicing = 0.0f;
        onset.aspiration = 0.4f;
        out.push_back({onset, vowel, 20.0f});
        push_vowel_tail(55.0f + vot_ms);
    } else if (is_voiced_stop(c)) {
        FormantFrame voice_bar = silent_frame(f0);
        voice_bar.f1 = 200.0f;
        voice_bar.bw1 = 100.0f;
        voice_bar.f2 = vowel.f2;
        voice_bar.f3 = vowel.f3;
        voice_bar.bw2 = 300.0f;
        voice_bar.bw3 = 400.0f;
        voice_bar.voicing = 0.6f;
        voice_bar.a1 = 0.25f;
        out.push_back({voice_bar, voice_bar, 35.0f});
        out.push_back({burst, burst, 5.0f});
        out.push_back({burst, vowel, 25.0f});
        push_vowel_tail(65.0f);
    } else if (is_voiceless_fric(c)) {
        FormantFrame burst_soft = burst;
        burst_soft.frication = 0.25f;
        burst_soft.a3 *= 0.40f;
        out.push_back({burst_soft, burst, 25.0f});
        out.push_back({burst, burst, 45.0f});
        out.push_back({burst, vowel, 20.0f});
        push_vowel_tail(90.0f);
    } else if (is_voiced_fric_affric(c)) {
        out.push_back({burst, burst, 50.0f});
        out.push_back({burst, vowel, 25.0f});
        push_vowel_tail(75.0f);
    } else if (is_affricate(c)) {
        out.push_back({silence, silence, 25.0f});
        out.push_back({burst, burst, 40.0f});
        out.push_back({burst, vowel, 20.0f});
        push_vowel_tail(85.0f);
    } else if (is_nasal(c)) {
        FormantFrame nf = nasal_frame(c);
        nf.f0_hz = f0;
        out.push_back({nf, nf, 50.0f});
        out.push_back({nf, vowel, 20.0f});
        push_vowel_tail(70.0f);
    } else if (is_glide(c)) {
        out.push_back({burst, vowel, 50.0f});
        push_vowel_tail(50.0f);
    } else if (c == Consonant::R) {
        out.push_back({burst, vowel, 25.0f});
        push_vowel_tail(25.0f);
    } else {
        out.push_back({vowel, vowel, mora_ms});
    }
}

} // namespace

void build_segments(std::span<const Mora> moras, std::vector<Segment>& out, float f0) {
    out.clear();
    constexpr float mora_ms = 110.0f;

    auto moraic_n_frame = [&](std::size_t i) {
        Consonant nasal_c = Consonant::N;
        bool assimilated = false;
        if (i + 1 < moras.size() && moras[i + 1].kind == MoraKind::CV) {
            Consonant nc = moras[i + 1].c;
            if (nc == Consonant::M || nc == Consonant::B || nc == Consonant::P) {
                nasal_c = Consonant::M;
                assimilated = true;
            }
        }
        FormantFrame nf = nasal_frame(nasal_c);
        if (!assimilated) {
            nf.nasal_zero_hz = 1800.0f;
        }
        nf.f0_hz = f0;
        return nf;
    };

    for (std::size_t i = 0; i < moras.size(); ++i) {
        const Mora& m = moras[i];
        switch (m.kind) {
        case MoraKind::CV: {
            float prenasal_zero_hz = 0.0f;
            if (i + 1 < moras.size() && moras[i + 1].kind == MoraKind::MoraicN) {
                prenasal_zero_hz = moraic_n_frame(i + 1).nasal_zero_hz;
            }
            add_cv_segments(m.c, m.v, m.palatalized, m.devoiced, mora_ms, f0, prenasal_zero_hz, out);
            break;
        }
        case MoraKind::MoraicN: {
            FormantFrame nf = moraic_n_frame(i);
            out.push_back({nf, nf, mora_ms});
            break;
        }
        case MoraKind::Sokuon: {
            FormantFrame s = silent_frame(f0);
            out.push_back({s, s, 70.0f});
            break;
        }
        case MoraKind::Chouon: {
            if (!out.empty()) {
                FormantFrame ref = out.back().end;
                out.push_back({ref, ref, mora_ms});
            }
            break;
        }
        }
    }
}

void apply_devoicing(std::vector<Mora>& moras) {
    for (std::size_t i = 0; i < moras.size(); ++i) {
        Mora& m = moras[i];
        if (m.kind != MoraKind::CV)
            continue;
        if (m.v != Vowel::I && m.v != Vowel::U)
            continue;
        if (!is_voiceless_consonant(m.c))
            continue;

        bool next_voiceless = false;
        if (i + 1 == moras.size()) {
            next_voiceless = true;
        } else {
            const Mora& nx = moras[i + 1];
            switch (nx.kind) {
            case MoraKind::CV:
                next_voiceless = is_voiceless_consonant(nx.c);
                break;
            case MoraKind::Sokuon:
                next_voiceless = true;
                break;
            case MoraKind::Chouon:
            case MoraKind::MoraicN:
                next_voiceless = false;
                break;
            }
        }

        if (next_voiceless) {
            m.devoiced = true;
        }
    }
}

} // namespace stackchan::jtts::internal
