#pragma once

#include "cores3_stream.hpp"
#include "playback_buffer.hpp"
#include "playback_meter.hpp"
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <mutex>
#include <optional>

namespace stackchan::voice {
class CoreS3Playback {
  public:
    void resetStats() {
        discard_ = false;
        meter_.begin();
    }
    void setVolume(uint8_t volume) { volume_ = volume; }
    uint8_t volume() const { return volume_.load(); }
    PlaybackStats stats() const;
    ReplyTiming& reply() { return meter_.reply; }
    const ReplyTiming& reply() const { return meter_.reply; }
    enum class Placement { scheduler, core0 };
    Status prepare(PcmFormat format, MediaBudget budget, Placement placement=Placement::scheduler);
    Status write(PcmFormat format, MediaBudget budget, const int16_t* samples, size_t count);
    void cancel() { discard_ = true; }
    Status drain();

  private:
    static void loop(void* self);
    void feed();
    Status start(PcmFormat format, MediaBudget budget, Placement placement=Placement::scheduler);

    std::mutex mutex_;
    PlaybackMeter meter_;
    PlaybackBuffer queue_;
    CoreS3Stream output_;
    TaskHandle_t task_ = nullptr;
    std::atomic<uint8_t> volume_{};
    std::atomic<bool> discard_{};
    bool draining_ = false;
    std::optional<Failure> error_;
    uint32_t rate_ = 0;
    uint32_t timeoutMs_ = 0;
    Placement placement_=Placement::scheduler;
};
} // namespace stackchan::voice
