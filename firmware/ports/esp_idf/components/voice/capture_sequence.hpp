#pragma once

#include "stackchan/audio_runtime.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace stackchan::voice {
class CaptureSequence {
  public:
    static constexpr size_t blockFrames = 120;

    static constexpr size_t dmaFrames(uint32_t wireRate) {
        // IDF queues N-1 completed descriptors. Reserve 60 ms plus the one in flight.
        return wireRate * 60 / 1000 + blockFrames;
    }

    void configure(uint32_t rate) {
        rate_ = rate;
        wireRate_ = rate == 16000 ? 16000 : 48000;
        index_ = blockFrames;
        unused_ = 0;
        dc_ = 0;
        completedUs_ = previousEndUs_ = 0;
    }
    uint32_t wireRate() const { return wireRate_; }

    template <class Read, class Available, class Now>
    Status read(int16_t* samples, size_t count, Read receive, Available readable, Now now) {
        previousEndUs_ = endUs();
        while (count--) {
            int32_t sum = 0;
            int remaining = wireRate_;
            while (remaining) {
                if (!unused_) {
                    if (index_ == blockFrames) {
                        auto status = refill(receive, readable, now);
                        if (std::holds_alternative<Failure>(status))
                            return status;
                    }
                    mono_ = (int(stereo_[2 * index_]) + stereo_[2 * index_ + 1] + 1) >> 1;
                    ++index_;
                    unused_ = rate_;
                }
                const int take = std::min(remaining, unused_);
                sum += mono_ * take;
                remaining -= take;
                unused_ -= take;
            }
            const int sample = sum / wireRate_;
            dc_ += (sample * 16 - dc_ + 16) >> 5;
            *samples++ = std::clamp(sample - ((dc_ + 8) >> 4), INT16_MIN + 16, INT16_MAX - 16);
        }
        return success();
    }

    uint64_t endUs() const {
        if (!completedUs_)
            return 0;
        const uint64_t trailing = (blockFrames - index_) * rate_ + unused_;
        const uint64_t us = trailing * 1000000 / (uint64_t(wireRate_) * rate_);
        return completedUs_ > us ? std::max(previousEndUs_, completedUs_ - us) : previousEndUs_;
    }

  private:
    template <class Read, class Available, class Now>
    Status refill(Read receive, Available readable, Now now) {
        const auto available = readable();
        if (const auto* failure = std::get_if<Failure>(&available))
            return *failure;
        const size_t frames = std::get<size_t>(available);
        if (frames >= dmaFrames(wireRate_))
            return Failure::input_overrun;

        // A nearly full IDF queue abandons a partially read descriptor.
        // Consume it whole and retain any unused frames here.
        const uint64_t readyUs = frames >= blockFrames ? now() : 0;
        auto status = receive(stereo_, blockFrames);
        if (std::holds_alternative<Failure>(status))
            return status;
        if (frames >= blockFrames) {
            // The in-flight descriptor has no timestamp. While draining a queue,
            // advance by one block without passing the newest possible capture time.
            const uint64_t lagUs = (frames - blockFrames) * 1000000ULL / wireRate_;
            const uint64_t latestUs = readyUs > lagUs ? readyUs - lagUs : 0;
            const uint64_t nextUs = completedUs_ + blockFrames * 1000000ULL / wireRate_;
            completedUs_ = completedUs_ ? std::min(nextUs, latestUs) : latestUs;
        } else {
            completedUs_ = now();
        }
        index_ = 0;
        return success();
    }

    int16_t stereo_[2 * blockFrames]{};
    size_t index_{};
    int rate_{}, wireRate_{}, mono_{}, unused_{}, dc_{};
    uint64_t completedUs_{}, previousEndUs_{};
};
} // namespace stackchan::voice
