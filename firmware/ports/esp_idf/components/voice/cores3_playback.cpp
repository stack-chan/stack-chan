#include "cores3_playback.hpp"
#include "playback_pcm.hpp"

#include <esp_timer.h>

namespace stackchan::voice {
PlaybackStats CoreS3Playback::stats() const {
    return meter_.get(esp_timer_get_time());
}

Status CoreS3Playback::start(PcmFormat format, MediaBudget budget, Placement placement) {
    const auto bytes = capacity(budget, format);
    if (auto* failure = std::get_if<Failure>(&bytes))
        return *failure;
    std::lock_guard lock(mutex_);
    if (!queue_.open(std::get<size_t>(bytes) / sizeof(int16_t)))
        return Failure::resource_exhausted;
    if (!output_.open(CoreS3Stream::Mode::playback, PlaybackPcm::rate)) {
        queue_.close();
        return Failure::provider_failed;
    }
    error_.reset();
    draining_ = false;
    rate_ = format.sampleRate;
    const uint32_t storageMs = uint64_t(std::get<size_t>(bytes)) * 1000 / (2 * rate_);
    timeoutMs_ = 1000 + storageMs;
    meter_.arm(CoreS3Stream::playbackDmaFrames);
    const auto created=placement==Placement::core0
        ? xTaskCreatePinnedToCore(loop, "speaker-feed", 6144, this, 3, &task_, 0)
        : xTaskCreate(loop, "speaker-feed", 6144, this, 3, &task_);
    if (created != pdPASS) {
        task_ = nullptr;
        rate_ = 0;
        meter_.end();
        output_.close();
        queue_.close();
        return Failure::resource_exhausted;
    }
    placement_=placement;
    return success();
}

Status CoreS3Playback::prepare(PcmFormat format, MediaBudget budget, Placement placement) {
    if (rate_) {
        std::lock_guard lock(mutex_);
        if (error_) return *error_;
        if (discard_) return Failure::cancelled;
        return rate_ == format.sampleRate && placement_==placement && !draining_ ? success() : Status(Failure::device_busy);
    }
    return start(format, budget, placement);
}

Status CoreS3Playback::write(PcmFormat format, MediaBudget budget, const int16_t* samples, size_t count) {
    if (rate_ && rate_ != format.sampleRate) {
        auto stopped = drain();
        if (std::holds_alternative<Failure>(stopped))
            return stopped;
    }
    if (!rate_) {
        auto started = start(format, budget);
        if (std::holds_alternative<Failure>(started))
            return started;
    }
    int64_t progress = esp_timer_get_time();
    while (count) {
        size_t accepted;
        {
            std::lock_guard lock(mutex_);
            if (error_)
                return *error_;
            if (discard_)
                return Failure::cancelled;
            accepted = queue_.append(samples, count);
            if (accepted) {
                meter_.submitted(accepted);
                xTaskNotifyGive(task_);
            } else if (esp_timer_get_time() - progress > int64_t(timeoutMs_) * 1000) {
                error_ = Failure::deadline_exceeded;
                discard_ = true;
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
    PlaybackPcm pcm(rate_);
    bool playing = false;
    auto submit = [&](int16_t* stereo, size_t frames) -> Status {
        if (discard_)
            return Failure::cancelled;
        PlaybackPcm::mix(stereo, frames, volume());
        size_t written{};
        auto result = output_.write(stereo, frames, written);
        meter_.feed(stereo, 2 * written, 2, PlaybackPcm::rate, esp_timer_get_time());
        return result;
    };
    while (!discard_) {
        PlaybackBuffer::Block block{};
        bool final;
        {
            std::lock_guard lock(mutex_);
            if (queue_.prefilled() || draining_)
                playing = true;
            final = draining_ && queue_.drained();
            if (playing && queue_.ready()) {
                block = queue_.next();
                queue_.submitted();
            }
        }
        if (!final && !block.count) {
            ulTaskNotifyTake(pdTRUE, 1);
            continue;
        }

        auto status = pcm.render(block.samples, block.count, final, submit);
        if (const auto* failure = std::get_if<Failure>(&status)) {
            std::lock_guard lock(mutex_);
            if (!discard_)
                error_ = *failure;
            break;
        }
        if (final) {
            // The HAL accepts data into the ring before the speaker plays it.
            const auto until =
                esp_timer_get_time() + int64_t(CoreS3Stream::playbackDmaFrames) * 1000000 / PlaybackPcm::rate;
            while (!discard_ && esp_timer_get_time() < until)
                vTaskDelay(1);
            break;
        }
        std::lock_guard lock(mutex_);
        queue_.retire(0);
    }
    const bool closed = output_.close();
    meter_.end();
    std::lock_guard lock(mutex_);
    if (!closed && !error_)
        error_ = Failure::provider_failed;
    task_ = nullptr;
}

Status CoreS3Playback::drain() {
    if (!rate_)
        return success();
    for (;;) {
        {
            std::lock_guard lock(mutex_);
            if (!task_) {
                queue_.close();
                rate_ = 0;
                return error_ ? Status(*error_) : success();
            }
            if (!draining_) {
                queue_.seal();
                draining_ = true;
                xTaskNotifyGive(task_);
            }
        }
        vTaskDelay(1);
    }
}
} // namespace stackchan::voice
