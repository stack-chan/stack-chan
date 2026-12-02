#include "stackchan/audio_runtime.hpp"

#include <algorithm>

namespace stackchan::voice {

Outcome<size_t> capacity(MediaBudget budget, PcmFormat format) {
    if (format.sampleRate == 0 || (format.channels != 1 && format.channels != 2))
        return Failure::unsupported_capability;
    const size_t frame = 2u * format.channels;
    const uint64_t timeFrames = uint64_t(format.sampleRate) * budget.maxBufferedMs / 1000;
    const size_t frames = static_cast<size_t>(std::min<uint64_t>(timeFrames, budget.maxBufferedBytes / frame));
    if (frames == 0)
        return Failure::resource_exhausted;
    return frames * frame;
}

float pcmLevel(const uint8_t* bytes, size_t size) {
    const size_t samples = size / 2;
    if (samples == 0)
        return 0;
    uint64_t sum = 0;
    for (size_t i = 0; i < samples; ++i) {
        const int word = bytes[2 * i] | (int(bytes[2 * i + 1]) << 8);
        sum += word < 32768 ? word : 65536 - word;
    }
    return static_cast<float>(double(sum) / (32768.0 * samples));
}

} // namespace stackchan::voice
