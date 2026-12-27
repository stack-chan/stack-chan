#pragma once

#include "stackchan/audio_runtime.hpp"
#include <lhal/v2/hal/i2s/i2s.hpp>

namespace stackchan::voice {

class CoreS3Stream {
  public:
    enum class Mode : uint8_t { capture, playback, duplex };
    static constexpr size_t playbackDmaFrames = 18 * 120;

    CoreS3Stream() = default;
    CoreS3Stream(const CoreS3Stream&) = delete;
    CoreS3Stream& operator=(const CoreS3Stream&) = delete;
    ~CoreS3Stream() { close(); }

    bool open(Mode mode, uint32_t rate, uint8_t attenuation = 0);
    bool mute(bool muted);
    Outcome<size_t> readableFrames();
    Status read(int16_t* stereo, size_t frames);
    Status write(const int16_t* stereo, size_t frames, size_t& accepted);

    class DuplexSession {
      public:
        static constexpr size_t frames = 160;
        static constexpr size_t dmaFrames = 3 * frames;
        using Block = int16_t[2 * frames];
        explicit DuplexSession(const CoreS3Stream& stream);
        bool exchange(const Block& output, Block& input);

      private:
        lhal::v2::i2s::Accessor io_;
        const bool active_;
    };

    bool close();

  private:
    lhal::v2::i2s::BusHandle bus_{};
    lhal::v2::i2s::AccessConfig config_{};
    bool input_{}, output_{};
};

} // namespace stackchan::voice
