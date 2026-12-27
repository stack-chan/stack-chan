#pragma once
#include <cstdint>

namespace stackchan::live {
struct SpeakerDrive {
    float pcm;
    uint8_t attenuation;
};

constexpr SpeakerDrive speakerDrive(unsigned percent) {
    // Match Moddable at 10% (three 6 dB PCM steps, AW88298 -3 dB).
    // Spend the remaining PCM and amplifier headroom gradually up to 100%.
    if (percent <= 10)
        return {percent * .07943282f, 6};
    const unsigned above = percent < 100 ? percent - 10 : 90;
    return {.7943282f + .2056718f * (above / 90.f), uint8_t(6 - above / 15)};
}
} // namespace stackchan::live
