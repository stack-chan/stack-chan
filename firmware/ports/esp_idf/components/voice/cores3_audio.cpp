#include "stackchan/cores3_audio.hpp"

#include "stackchan/volume.hpp"
#include <M5Unified.h>
#include <esp_log.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <nvs.h>

#include "capture_sequence.hpp"
#include "cores3_playback.hpp"
#include "cores3_speaker_volume.hpp"
#include <mutex>

namespace stackchan::voice {
namespace {
CaptureSequence capture;
}
extern "C" void stackchan_mic_block_complete(void* end) {
    capture.completed(end, esp_timer_get_time());
}
namespace {
int savedVolumePercent() {
    constexpr int defaultPercent = 10;
    nvs_handle_t space{};
    if (nvs_open("tts", NVS_READONLY, &space) != ESP_OK)
        return defaultPercent;
    char value[64]{};
    size_t bytes = sizeof(value);
    int percent = defaultPercent;
    if (nvs_get_str(space, "volume", value, &bytes) == ESP_OK && bytes)
        percent = volume::percent(value, bytes - 1);
    else {
        int32_t numeric{};
        if (nvs_get_i32(space, "volume", &numeric) == ESP_OK)
            percent = numeric > 0 ? 100 : 0;
    }
    nvs_close(space);
    return percent;
}
uint8_t requestedVolume(float gain) {
    return static_cast<uint8_t>(255 * gain + 0.5f);
}
class CoreS3Audio final : public AudioRuntime {
public:
    Status acquire(MediaBudget budget, LevelListener onLevel) override {
        std::lock_guard<std::mutex> lock(mutex_);
        if (leased_ || quarantined_) return Failure::device_busy;
        if (budget.maxBufferedBytes < 2 || budget.maxBufferedMs == 0)
            return Failure::resource_exhausted;
        playback_.resetStats();
        budget_ = budget;
        onLevel_ = std::move(onLevel);
        leased_ = true;
        inputEnabled_ = false;
        savedVolume_ = M5.Speaker.getVolume();
        percent_ = savedVolumePercent();
        M5.Speaker.setVolume(coreS3SpeakerVolume(savedVolume_, percent_));
        return success();
    }

    Status setInputEnabled(bool enabled) override {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!leased_ || quarantined_) return Failure::cancelled;
        if (enabled && !inputEnabled_) {
            announceCapture_ = true;
            capturedUs_ = 0;
        }
        inputEnabled_ = enabled;
        if (!enabled) stopInput();
        return success();
    }

    Status setVolume(float gain) override {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!leased_ || quarantined_) return Failure::cancelled;
        if (!(gain >= 0 && gain <= 1)) return Failure::unsupported_capability;
        percent_ = savedVolumePercent();
        M5.Speaker.setVolume(coreS3SpeakerVolume(requestedVolume(gain), percent_));
        return success();
    }

    Status read(PcmFormat format, int16_t* samples, size_t count) override {
        std::unique_lock<std::mutex> lock(mutex_);
        auto status = validate(format, samples, count);
        if (std::holds_alternative<Failure>(status)) return status;
        if (!inputEnabled_) return Failure::cancelled;
        if (!count) return success();
        status = playback_.drain();
        if (std::holds_alternative<Failure>(status)) return status;
        if (M5.Speaker.isRunning()) M5.Speaker.end();
        if (tailRate_ != format.sampleRate) {
            stopInput();
            tailRate_ = format.sampleRate;
            const auto storage = std::get<size_t>(capacity(budget_, format));
            capture.configure(std::max<size_t>(2, std::min<size_t>(storage / 6, format.sampleRate / 50) & ~size_t(1)));
        }
        const bool filled = capture.read(samples, count, [&](int16_t* buffer, size_t length) {
            return M5.Mic.record(buffer, length, format.sampleRate, false);
        });
        if (!filled) return captureFailure();
        playback_.reply().input(capture.endUs(format.sampleRate));
        if (announceCapture_) {
            ESP_LOGI("dialogue", "listening");
            announceCapture_ = false;
        }
#if CONFIG_STACKCHAN_TRACE_PLAYBACK_RENDER
        if (capturedUs_ < 240000) {
            capturedUs_ += count * uint64_t(1000000) / format.sampleRate;
            if (capturedUs_ >= 240000) ESP_LOGI("dialogue", "capture_primed");
        }
#endif
        auto notify = onLevel_;
        lock.unlock();
        if (notify) notify({AudioLevel::Direction::input, pcmLevel(reinterpret_cast<const uint8_t*>(samples), count * 2)});
        return success();
    }

    Status write(PcmFormat format, const int16_t* samples, size_t count) override {
        std::unique_lock<std::mutex> lock(mutex_);
        auto status = validate(format, samples, count);
        if (std::holds_alternative<Failure>(status) || !count) return status;
        stopInput();
        status = playback_.write(format, budget_, samples, count);
        auto notify = onLevel_;
        const float level = playback_.stats().outputLevelQ15 / 32768.f;
        lock.unlock();
        if (notify) notify({AudioLevel::Direction::output, level});
        return status;
    }

    PlaybackStats playbackStats() const override { return playback_.stats(); }
    VoiceTiming timing() const override { return playback_.reply().get(esp_timer_get_time()); }
    void framePresented() override {
        const auto now = esp_timer_get_time();
        playback_.reply().presented(now, playback_.stats().active);
    }

    Status drainPlayback() override {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!leased_) return Failure::cancelled;
        return playback_.drain();
    }

    Status release() override { return finish(false); }
    Status abortPlayback() override { return finish(true); }

private:
    Status finish(bool discard) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!leased_) return success();
        stopInput();
        auto result = playback_.drain(discard);
#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
        const auto measured = playback_.stats();
        if (measured.submittedFrames)
            ESP_LOGI("ui-audio",
                     "gain=%u volume=%d submitted=%lu output=%lu underruns=%lu discarded=%d baseline=%u",
                     unsigned(M5.Speaker.getVolume()), percent_, (unsigned long)measured.submittedFrames,
                     (unsigned long)measured.outputFrames, (unsigned long)measured.underruns, int(discard),
                     unsigned(savedVolume_));
#endif
        M5.Speaker.setVolume(savedVolume_);
        onLevel_ = {};
        leased_ = false;
        inputEnabled_ = false;
        return result;
    }

    Status validate(PcmFormat format, const int16_t* samples, size_t count) const {
        if (!leased_ || quarantined_) return Failure::cancelled;
        if (format.channels != 1 || format.sampleRate < 8000 || format.sampleRate > 48000)
            return Failure::unsupported_capability;
        if (count && !samples) return Failure::input_overrun;
        const auto limit = capacity(budget_, format);
        if (const auto* failure = std::get_if<Failure>(&limit)) return *failure;
        if (count > std::get<size_t>(limit) / sizeof(int16_t)) return Failure::resource_exhausted;
        return success();
    }

    void stopInput() {
        if (M5.Mic.isRunning()) M5.Mic.end();
        capture.reset();
        tailRate_ = 0;
    }

    Status captureFailure() {
        stopInput();
        // This M5Unified revision retains pending slots across end(). Do not reopen a stale slot.
        quarantined_ = true;
        return Failure::provider_failed;
    }

    std::mutex mutex_;
    bool leased_ = false;
    bool inputEnabled_ = false;
    bool quarantined_ = false;
    MediaBudget budget_;
    LevelListener onLevel_;
    CoreS3Playback playback_;
    int percent_{100};
    uint8_t savedVolume_ = 0;
    bool announceCapture_ = false;
    uint32_t capturedUs_ = 0;
    uint32_t tailRate_ = 0;
};
}

AudioRuntime& coreS3Audio() {
    static CoreS3Audio audio;
    return audio;
}

uint8_t coreS3DirectPcmGain(float gain) {
    return volume::gain(requestedVolume(gain), savedVolumePercent());
}
}
