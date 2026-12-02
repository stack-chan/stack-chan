#include "cores3_playback.hpp"

#include <M5Unified.h>
#include <esp_timer.h>

namespace {
stackchan::voice::PlaybackMeter outputMeter;
std::atomic<TaskHandle_t> speakerFeeder{nullptr};
constexpr uint8_t channel = 0;
}

extern "C" void stackchan_speaker_feed(const int16_t* samples, size_t count, uint32_t rate, unsigned channels) {
    outputMeter.feed(samples, count, channels, rate, esp_timer_get_time());
}
extern "C" void stackchan_speaker_silence() { outputMeter.silence(esp_timer_get_time()); }
extern "C" void stackchan_speaker_slot_released() {
    if (auto worker = speakerFeeder.load()) xTaskNotifyGive(worker);
}

namespace stackchan::voice {
PlaybackMeter& CoreS3Playback::meter() { return outputMeter; }
PlaybackStats CoreS3Playback::stats() const { return meter().get(esp_timer_get_time()); }

Status CoreS3Playback::start(PcmFormat format, MediaBudget budget) {
    const auto bytes = capacity(budget, format);
    if (auto* failure = std::get_if<Failure>(&bytes)) return *failure;
    std::lock_guard<std::mutex> lock(mutex_);
    if (!queue_.open(std::get<size_t>(bytes) / sizeof(int16_t))) return Failure::resource_exhausted;
    error_.reset();
    discard_ = draining_ = playing_ = false;
    rate_ = format.sampleRate;
    const uint32_t storageMs = uint64_t(std::get<size_t>(bytes)) * 1000 / (2 * rate_);
    timeoutMs_ = 1000 + storageMs;
    if (xTaskCreate(loop, "speaker-feed", 4096, this, 3, &task_) != pdPASS) {
        task_ = nullptr;
        rate_ = 0;
        queue_.close();
        return Failure::resource_exhausted;
    }
    const auto config = M5.Speaker.config();
    meter().arm(config.dma_buf_len * (config.dma_buf_count + 1));
    speakerFeeder.store(task_);
    return success();
}

Status CoreS3Playback::write(PcmFormat format, MediaBudget budget, const int16_t* samples, size_t count) {
    if (rate_ && rate_ != format.sampleRate) {
        auto stopped = drain();
        if (std::holds_alternative<Failure>(stopped)) return stopped;
    }
    if (!rate_) {
        auto started = start(format, budget);
        if (std::holds_alternative<Failure>(started)) return started;
    }
    int64_t progress = esp_timer_get_time();
    while (count) {
        size_t accepted;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (error_) return *error_;
            accepted = queue_.append(samples, count);
            if (accepted) {
                meter().submitted(accepted);
                xTaskNotifyGive(task_);
            }
            if (!accepted && esp_timer_get_time() - progress > int64_t(timeoutMs_) * 1000) {
                error_ = Failure::deadline_exceeded;
                xTaskNotifyGive(task_);
                return *error_;
            }
        }
        if (accepted) {
            samples += accepted;
            count -= accepted;
            progress = esp_timer_get_time();
        } else {
            vTaskDelay(1);
        }
    }
    return success();
}

void CoreS3Playback::loop(void* self) {
    static_cast<CoreS3Playback*>(self)->feed();
    vTaskDelete(nullptr);
}

void CoreS3Playback::feed() {
    int64_t progress = esp_timer_get_time();
    bool complete = false, stopImmediately = false;
    while (!complete) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            auto hardwareSlots = M5.Speaker.isPlaying(channel);
            if (hardwareSlots < queue_.borrowed()) progress = esp_timer_get_time();
            queue_.retire(hardwareSlots);
            if (queue_.prefilled() || draining_) playing_ = true;
            while (!discard_ && playing_ && queue_.ready() && hardwareSlots < 2 && !error_) {
                const auto block = queue_.next();
                if (!M5.Speaker.playRaw(block.samples, block.count, rate_, false, 1, channel)) {
                    error_ = Failure::provider_failed;
                    break;
                }
                queue_.submitted();
                ++hardwareSlots;
                progress = esp_timer_get_time();
            }
            if (queue_.borrowed() && esp_timer_get_time() - progress > int64_t(timeoutMs_) * 1000)
                error_ = Failure::deadline_exceeded;
            stopImmediately = discard_ || error_.has_value();
            complete = stopImmediately || (draining_ && queue_.drained());
        }
        if (!complete) ulTaskNotifyTake(pdTRUE, 1);
    }
    if (M5.Speaker.isRunning()) {
        if (!stopImmediately) {
            // M5 releases the source pointer before the final I2S descriptors finish.
            const auto config = M5.Speaker.config();
            const auto frames = int64_t(config.dma_buf_len) * (config.dma_buf_count + 1);
            const auto until = esp_timer_get_time() + (frames * 1000000 + config.sample_rate - 1) / config.sample_rate;
            while (esp_timer_get_time() < until) vTaskDelay(1);
        }
        M5.Speaker.end();
    }
    // end joins the mixer, including its callback that can wake this worker.
    speakerFeeder.store(nullptr);
    meter().end();
    std::lock_guard<std::mutex> lock(mutex_);
    task_ = nullptr;
}

Status CoreS3Playback::drain(bool discard) {
    if (!rate_) return success();
    for (;;) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (!task_) {
                queue_.close();
                rate_ = 0;
                return error_ ? Status(*error_) : success();
            }
            if (!draining_) {
                queue_.seal();
                discard_ = discard;
                draining_ = true;
                xTaskNotifyGive(task_);
            }
        }
        vTaskDelay(1);
    }
}
}
