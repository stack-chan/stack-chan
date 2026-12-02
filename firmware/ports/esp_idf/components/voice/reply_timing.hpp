#pragma once
#include "stackchan/audio_runtime.hpp"
#include <algorithm>
#include <atomic>
#include <mutex>

namespace stackchan::voice {
class ReplyTiming {
public:
    void reset() {
        std::lock_guard lock(mutex_);
        times_ = {};
        firstPending_ = true;
    }
    void input(uint64_t endUs) {
        std::lock_guard lock(mutex_);
        times_.lastInputUs = endUs;
    }
    void mixed(uint64_t now, bool nonzero) {
        if (!nonzero || !firstPending_.load()) return;
        std::lock_guard lock(mutex_);
        if (firstPending_.exchange(false)) times_.firstOutputUs = now;
    }
    void presented(uint64_t now, bool playing) {
        if (!playing || firstPending_.load()) return;
        std::lock_guard lock(mutex_);
        if (!times_.firstOutputUs || now < times_.firstOutputUs) return;
        if (!times_.replyFrames) times_.replyFirstFrameUs = now;
        else times_.replyMaxFrameGapUs = std::max(times_.replyMaxFrameGapUs, now - times_.replyLastFrameUs);
        times_.replyLastFrameUs = now;
        ++times_.replyFrames;
    }
    VoiceTiming get(uint64_t now) const {
        std::lock_guard lock(mutex_);
        auto result = times_;
        result.nowUs = now;
        return result;
    }
private:
    mutable std::mutex mutex_;
    std::atomic<bool> firstPending_{true};
    VoiceTiming times_{};
};
}
