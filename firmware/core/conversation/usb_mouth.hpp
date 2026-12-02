#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace stackchan::conversation {
class UsbPlaybackMouth {
    int pending_{}, visible_{-1};
    uint32_t tick_{};

  public:
    void start(uint32_t now) {
        tick_ = now;
        pending_ = visible_ = 0;
    }
    void samples(const int16_t* pcm, unsigned count) {
        if (visible_ < 0 || !count)
            return;
        uint64_t sum = 0;
        for (unsigned i = 0; i < count; ++i) {
            const int32_t sample = pcm[i];
            sum += uint32_t(sample * sample);
        }
        pending_ = std::min(10, int(std::sqrt(double(sum) / count) / 200.0 + 0.5));
        if (!pending_)
            visible_ = 0;
    }
    int step(uint32_t now) {
        const uint32_t elapsed = now - tick_;
        if (visible_ >= 0 && elapsed >= 125) {
            tick_ += elapsed / 125 * 125;
            visible_ = pending_;
        }
        return visible_;
    }
    void stop() { visible_ = -1; }
};
} // namespace stackchan::conversation
