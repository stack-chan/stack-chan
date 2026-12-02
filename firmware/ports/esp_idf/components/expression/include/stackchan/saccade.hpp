#pragma once
#include "stackchan/expression.hpp"
#include <cmath>

namespace stackchan::expression {
class Saccade {
    uint32_t random_, nextMs_{};
    EyeGaze gaze_{};
    float uniform() {
        random_ ^= random_ << 13;
        random_ ^= random_ >> 17;
        random_ ^= random_ << 5;
        return float((random_ >> 9) + 1) / 8388609.f;
    }
    uint32_t duration() { return 300u + uint32_t(1700 * uniform()); }

  public:
    explicit Saccade(uint32_t seed, uint32_t now = 0) : random_(seed ? seed : 1) {
        nextMs_ = now + duration();
    }
    EyeGaze sample(uint32_t ms) {
        if (int32_t(ms - nextMs_) >= 0) {
            const float radius = .2f * std::sqrt(-2 * std::log(uniform()));
            const float angle = 6.2831853f * uniform();
            gaze_ = {radius * std::cos(angle), radius * std::sin(angle)};
            nextMs_ = ms + duration();
        }
        return gaze_;
    }
};
} // namespace stackchan::expression
