#pragma once

#include "reply_timing.hpp"
#include "stackchan/audio_runtime.hpp"
#include <algorithm>

namespace stackchan::voice {
// feed/silence run on the M5Unified speaker task. Stop it before begin/end.
// Mixer blocks are timestamped after I2S accepts them. The hardware may still
// hold every DMA descriptor plus the current mixer block.
class PlaybackMeter {
public:
    ReplyTiming reply;
    void begin() {
        reply.reset();
        submitted_ = frames_ = rate_ = gaps_ = longest_ = level_ = peak_ = 0;
        tracking_ = active_ = false;
        drySinceUs_ = latestEndUs_ = -1;
    }
    void arm(uint32_t dmaBacklogFrames) {
        backlogFrames_ = dmaBacklogFrames;
        tracking_ = true;
    }
    void submitted(uint32_t count) { submitted_.fetch_add(count); }

    void feed(const int16_t* pcm, size_t samples, unsigned channels, uint32_t sampleRate, int64_t now) {
        if (!tracking_ || !samples || !sampleRate || !channels) return;
        const size_t frames = samples / channels;
        const int64_t duration = (int64_t(frames) * 1000000 + sampleRate - 1) / sampleRate;
        const int64_t backlog = (int64_t(backlogFrames_) * 1000000 + sampleRate - 1) / sampleRate;
        // If all previously accepted samples must have played, DMA auto-clear
        // can have made a gap even if M5 never wrote its own silence block.
        if (latestEndUs_ >= 0 && now > latestEndUs_ && (drySinceUs_ < 0 || latestEndUs_ < drySinceUs_))
            drySinceUs_ = latestEndUs_;
        if (drySinceUs_ >= 0) {
            const uint32_t gap = static_cast<uint32_t>(std::min<int64_t>(UINT32_MAX, now - drySinceUs_));
            gaps_.fetch_add(1);
            longest_ = std::max(longest_.load(), gap);
        }
        if (latestEndUs_ < 0 || drySinceUs_ >= 0) latestEndUs_ = now + backlog;
        latestEndUs_ = std::min(now + backlog + duration, latestEndUs_ + duration);
        drySinceUs_ = -1;

        uint64_t sum = 0;
        for (size_t i = 0; i < samples; ++i) {
            const int sample = pcm[i];
            sum += sample < 0 ? -sample : sample;
        }
        const uint32_t magnitude = static_cast<uint32_t>(sum / samples);
        reply.mixed(now, sum != 0);
        level_ = magnitude;
        peak_ = std::max(peak_.load(), magnitude);
        frames_.fetch_add(frames);
        rate_ = sampleRate;
        deadlineMs_ = static_cast<uint32_t>((latestEndUs_ + 999) / 1000);
        active_ = true;
    }
    void silence(int64_t now) {
        if (!tracking_ || latestEndUs_ < 0) return;
        if (drySinceUs_ < 0) drySinceUs_ = now;
        level_ = 0;
        active_ = false;
    }
    void end() {
        tracking_ = active_ = false;
        level_ = 0;
        drySinceUs_ = latestEndUs_ = -1;
    }
    PlaybackStats get(int64_t now) const {
        const bool active = active_.load() &&
            int32_t(uint32_t(now / 1000) - deadlineMs_.load()) < 0;
        return {submitted_, frames_, rate_, gaps_, longest_, active ? level_.load() : 0u, peak_, active};
    }
private:
    std::atomic<uint32_t> submitted_{}, frames_{}, rate_{}, gaps_{}, longest_{}, level_{}, peak_{}, deadlineMs_{};
    std::atomic<bool> tracking_{false}, active_{false};
    uint32_t backlogFrames_ = 0;
    int64_t drySinceUs_ = -1, latestEndUs_ = -1;
};
}
