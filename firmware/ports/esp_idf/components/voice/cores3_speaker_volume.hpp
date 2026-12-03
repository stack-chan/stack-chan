#pragma once

#include <cmath>
#include <cstdint>

namespace stackchan::voice {

inline uint8_t coreS3SpeakerVolume(uint8_t requested, int percent) {
    // M5Unified squares the master setting when mixing PCM.
    return static_cast<uint8_t>(requested * std::sqrt(percent / 100.f) + 0.5f);
}

} // namespace stackchan::voice
