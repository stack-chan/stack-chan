// SPDX-FileCopyrightText: 2026 Kenta IDA <fuga@fugafuga.org>
// SPDX-License-Identifier: BSL-1.0
#pragma once

#include <cmath>
#include <cstdint>

namespace stackchan::jtts::internal::dsp {

constexpr float kPi = 3.14159265358979323846f;

class Biquad {
  public:
    void set_bpf(float f0, float bw, float fs) {
        if (f0 < 50.0f)
            f0 = 50.0f;
        if (f0 > fs * 0.45f)
            f0 = fs * 0.45f;
        if (bw < 30.0f)
            bw = 30.0f;
        if (bw > f0 * 2.0f)
            bw = f0 * 2.0f;
        float w0 = 2.0f * kPi * f0 / fs;
        float Q = f0 / bw;
        float alpha = std::sin(w0) / (2.0f * Q);
        float cos_w0 = std::cos(w0);
        float a0 = 1.0f + alpha;
        b0_ = alpha / a0;
        b1_ = 0.0f;
        b2_ = -alpha / a0;
        a1_ = -2.0f * cos_w0 / a0;
        a2_ = (1.0f - alpha) / a0;
    }
    float process(float x) {
        float y = b0_ * x + b1_ * x1_ + b2_ * x2_ - a1_ * y1_ - a2_ * y2_;
        x2_ = x1_;
        x1_ = x;
        y2_ = y1_;
        y1_ = y;
        return y;
    }

  private:
    float b0_ = 0, b1_ = 0, b2_ = 0, a1_ = 0, a2_ = 0;
    float x1_ = 0, x2_ = 0, y1_ = 0, y2_ = 0;
};

class Resonator {
  public:
    void set(float f, float bw, float fs) {
        compute(f, bw, fs, a_, b_, c_);
        ramp_left_ = 0;
    }
    void set_target(float f, float bw, float fs, int ramp_samples) {
        float ta, tb, tc;
        compute(f, bw, fs, ta, tb, tc);
        if (ramp_samples <= 1) {
            a_ = ta;
            b_ = tb;
            c_ = tc;
            ramp_left_ = 0;
            return;
        }
        const float inv = 1.0f / static_cast<float>(ramp_samples);
        da_ = (ta - a_) * inv;
        db_ = (tb - b_) * inv;
        dc_ = (tc - c_) * inv;
        ramp_left_ = ramp_samples;
    }
    float process(float x) {
        if (ramp_left_ > 0) {
            a_ += da_;
            b_ += db_;
            c_ += dc_;
            --ramp_left_;
        }
        float y = a_ * x + b_ * y1_ + c_ * y2_;
        y2_ = y1_;
        y1_ = y;
        return y;
    }

  private:
    static void compute(float f, float bw, float fs, float& a, float& b, float& c) {
        if (f < 50.0f)
            f = 50.0f;
        if (f > fs * 0.47f)
            f = fs * 0.47f;
        if (bw < 30.0f)
            bw = 30.0f;
        const float T = 1.0f / fs;
        c = -std::exp(-2.0f * kPi * bw * T);
        b = 2.0f * std::exp(-kPi * bw * T) * std::cos(2.0f * kPi * f * T);
        a = 1.0f - b - c;
    }
    float a_ = 0, b_ = 0, c_ = 0;
    float da_ = 0, db_ = 0, dc_ = 0;
    int ramp_left_ = 0;
    float y1_ = 0, y2_ = 0;
};

class AntiResonator {
  public:
    void set(float f, float bw, float fs) {
        compute(f, bw, fs, a_, b_, c_);
        ramp_left_ = 0;
    }
    void set_target(float f, float bw, float fs, int ramp_samples) {
        float ta, tb, tc;
        compute(f, bw, fs, ta, tb, tc);
        if (ramp_samples <= 1) {
            a_ = ta;
            b_ = tb;
            c_ = tc;
            ramp_left_ = 0;
            return;
        }
        const float inv = 1.0f / static_cast<float>(ramp_samples);
        da_ = (ta - a_) * inv;
        db_ = (tb - b_) * inv;
        dc_ = (tc - c_) * inv;
        ramp_left_ = ramp_samples;
    }
    float process(float x) {
        if (ramp_left_ > 0) {
            a_ += da_;
            b_ += db_;
            c_ += dc_;
            --ramp_left_;
        }
        float y = a_ * x + b_ * x1_ + c_ * x2_;
        x2_ = x1_;
        x1_ = x;
        return y;
    }

  private:
    static void compute(float f, float bw, float fs, float& a, float& b, float& c) {
        if (f < 50.0f)
            f = 50.0f;
        if (f > fs * 0.47f)
            f = fs * 0.47f;
        if (bw < 30.0f)
            bw = 30.0f;
        const float T = 1.0f / fs;
        const float rc = -std::exp(-2.0f * kPi * bw * T);
        const float rb = 2.0f * std::exp(-kPi * bw * T) * std::cos(2.0f * kPi * f * T);
        const float ra = 1.0f - rb - rc;
        a = 1.0f / ra;
        b = -rb / ra;
        c = -rc / ra;
    }
    float a_ = 1.0f, b_ = 0, c_ = 0;
    float da_ = 0, db_ = 0, dc_ = 0;
    int ramp_left_ = 0;
    float x1_ = 0, x2_ = 0;
};

class HighPass1 {
  public:
    void set(float fc, float fs) {
        if (fc < 10.0f)
            fc = 10.0f;
        if (fc > fs * 0.45f)
            fc = fs * 0.45f;
        a_ = std::exp(-2.0f * kPi * fc / fs);
    }
    float process(float x) {
        y1_ = a_ * (y1_ + x - x1_);
        x1_ = x;
        return y1_;
    }

  private:
    float a_ = 0.0f;
    float x1_ = 0, y1_ = 0;
};

class GlottalSource {
  public:
    void set_oq(float oq) {
        if (oq < 0.30f)
            oq = 0.30f;
        if (oq > 0.90f)
            oq = 0.90f;
        tp_ = oq * (2.5f / 3.5f);
        tn_ = oq * (1.0f / 3.5f);
    }
    float tick(float f0_hz, float fs) {
        if (f0_hz <= 1.0f)
            return 0.0f;
        phase_ += f0_hz / fs;
        if (phase_ >= 1.0f)
            phase_ -= 1.0f;
        if (phase_ < tp_) {
            return (kPi / (2.0f * tp_)) * std::sin(kPi * phase_ / tp_);
        }
        const float tc = tp_ + tn_;
        if (phase_ < tc) {
            return -(kPi / (2.0f * tn_)) * std::sin(kPi * (phase_ - tp_) / (2.0f * tn_));
        }
        return 0.0f;
    }
    float openness() const {
        if (phase_ < tp_) {
            return 0.5f * (1.0f - std::cos(kPi * phase_ / tp_));
        }
        const float tc = tp_ + tn_;
        if (phase_ < tc) {
            return std::cos(kPi * (phase_ - tp_) / (2.0f * tn_));
        }
        return 0.0f;
    }

  private:
    float phase_ = 0.0f;
    float tp_ = 0.40f;
    float tn_ = 0.16f;
};

inline float lerp(float a, float b, float t) {
    return a + (b - a) * t;
}

inline std::int16_t to_i16(float x) {
    if (x > 1.0f)
        x = 1.0f;
    if (x < -1.0f)
        x = -1.0f;
    return static_cast<std::int16_t>(x * 32760.0f);
}

} // namespace stackchan::jtts::internal::dsp
