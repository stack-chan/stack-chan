#pragma once

#include "cores3_speaker_volume.hpp"
#include "stackchan/audio_runtime.hpp"
#include <cstdint>

namespace stackchan::voice {

class PlaybackPcm {
  public:
    static constexpr int rate = 48000;
    static constexpr size_t blockFrames = 240;
    explicit PlaybackPcm(uint32_t sourceRate) : step_(sourceRate) {}

    template <class Submit> Status render(const int16_t* samples, size_t count, bool final, Submit submit) {
        size_t frames = 0;
        Status result = success();
        auto emit = [&](int16_t sample) {
            stereo_[frames++] = sample;
            if (frames == blockFrames) {
                result = submit(stereo_, frames);
                frames = 0;
            }
            return !std::holds_alternative<Failure>(result);
        };
        for (size_t i = 0; i < count; ++i) {
            const auto sample = samples[i];
            if (!started_) {
                if (!emit(sample))
                    return result;
                started_ = true;
                phase_ = step_;
            } else if (step_ == rate / 2) {
                // The 24 kHz local-TTS wire path is exactly factor two.
                // Its midpoint is bit-identical to the general interpolator;
                // preserve the codec's existing 48 kHz clock and output frames.
                if (!emit((int32_t(previous_) + sample) / 2) || !emit(sample))
                    return result;
            } else {
                while (phase_ <= rate) {
                    if (!emit((previous_ * (rate - phase_) + sample * phase_) / rate))
                        return result;
                    phase_ += step_;
                }
                phase_ -= rate;
            }
            previous_ = sample;
        }
        if (final && started_) {
            while (phase_ < rate) {
                if (!emit(previous_))
                    return result;
                phase_ += step_;
            }
            started_ = false;
        }
        return frames ? submit(stereo_, frames) : success();
    }

    static void mix(int16_t* samples, size_t frames, uint8_t volume) {
        const float scale = coreS3PcmScale(volume);
        for (size_t i = frames; i-- > 0;) {
            const int16_t sample = static_cast<int16_t>(samples[i] * scale);
            samples[2 * i] = samples[2 * i + 1] = sample;
        }
    }

  private:
    int16_t stereo_[2 * blockFrames];
    const int step_;
    int phase_{};
    int16_t previous_{};
    bool started_{};
};
} // namespace stackchan::voice
