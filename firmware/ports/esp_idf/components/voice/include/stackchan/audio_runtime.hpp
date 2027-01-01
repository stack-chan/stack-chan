#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <variant>

namespace stackchan::voice {

enum class Failure : uint8_t {
    unsupported_capability,
    device_busy,
    cancelled,
    cancelled_unconfirmed,
    deadline_exceeded,
    input_overrun,
    provider_failed,
    resource_exhausted,
    tool_failed
};
template <class T> using Outcome = std::variant<T, Failure>;
using Status = Outcome<std::monostate>;
inline Status success() {
    return std::monostate{};
}

struct PcmFormat {
    uint32_t sampleRate;
    uint8_t channels;
};
struct MediaBudget {
    uint32_t maxBufferedMs = 250;
    size_t maxBufferedBytes = 24000;
};
Outcome<size_t> capacity(MediaBudget budget, PcmFormat format);
float pcmLevel(const uint8_t* bytes, size_t size);

struct AudioLevel {
    enum class Direction : uint8_t { input, output } direction;
    float value;
};
using LevelListener = std::function<void(AudioLevel)>;

struct PlaybackStats {
    uint32_t submittedFrames{}, outputFrames{}, outputSampleRate{};
    uint32_t underruns{}, longestGapUs{}, outputLevelQ15{}, peakLevelQ15{};
    bool active{};
};

struct VoiceTiming {
    uint64_t nowUs{}, lastInputUs{}, firstOutputUs{};
    uint64_t replyFirstFrameUs{}, replyLastFrameUs{}, replyMaxFrameGapUs{};
    uint32_t replyFrames{};
};

class AudioRuntime {
  public:
    virtual Status acquire(MediaBudget, LevelListener onLevel = {}) = 0;
    virtual Status setInputEnabled(bool) = 0;
    virtual Status setVolume(float gain) = 0;
    virtual Status read(PcmFormat, int16_t*, size_t) = 0;
    virtual Status write(PcmFormat, const int16_t*, size_t) = 0;
    virtual PlaybackStats playbackStats() const { return {}; }
    virtual VoiceTiming timing() const { return {}; }
    virtual void framePresented() {}
    virtual Status release() = 0;
    virtual Status preparePlayback(PcmFormat) { return Failure::unsupported_capability; }
    virtual Status drainPlayback() { return Failure::unsupported_capability; }
    virtual Status abortPlayback() { return release(); }
    virtual ~AudioRuntime() = default;
};
struct Microphone {
    AudioRuntime& runtime;
    Status read(PcmFormat format, int16_t* samples, size_t count) const {
        return runtime.read(format, samples, count);
    }
};
struct Speaker {
    AudioRuntime& runtime;
    Status write(PcmFormat format, const int16_t* samples, size_t count) const {
        return runtime.write(format, samples, count);
    }
};

} // namespace stackchan::voice
