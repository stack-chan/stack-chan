#pragma once

#include <cmath>
#include <cstdint>

namespace stackchan::voice {

constexpr uint8_t coreS3DefaultVolume = 64;

inline uint8_t coreS3SpeakerVolume(uint8_t requested, int percent) {
    return static_cast<uint8_t>(requested * std::sqrt(percent / 100.f) + 0.5f);
}

inline float coreS3PcmScale(uint8_t master) {
    return float(master * master) * (8.f * 255 * 255 / (uint64_t(1) << 36));
}

} // namespace stackchan::voice
