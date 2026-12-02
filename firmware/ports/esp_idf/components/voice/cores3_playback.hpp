#pragma once

#include "playback_buffer.hpp"
#include "playback_meter.hpp"
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <mutex>
#include <optional>

namespace stackchan::voice {
class CoreS3Playback {
public:
    void resetStats() { meter().begin(); }
    PlaybackStats stats() const;
    ReplyTiming& reply() const { return meter().reply; }
    Status write(PcmFormat format, MediaBudget budget, const int16_t* samples, size_t count);
    Status drain(bool discard = false);
private:
    static PlaybackMeter& meter();
    static void loop(void* self);
    void feed();
    Status start(PcmFormat format, MediaBudget budget);

    std::mutex mutex_;
    PlaybackBuffer queue_;
    TaskHandle_t task_ = nullptr;
    bool draining_ = false, playing_ = false, discard_ = false;
    std::optional<Failure> error_;
    uint32_t rate_ = 0;
    uint32_t timeoutMs_ = 0;
};
}
