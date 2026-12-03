#include "../cores3_speaker_volume.hpp"

#include <cassert>
#include <cmath>
#include <initializer_list>

using stackchan::voice::coreS3SpeakerVolume;

int main() {
    for (const uint8_t requested : {0, 64, 128, 255}) {
        assert(coreS3SpeakerVolume(requested, 0) == 0);
        assert(coreS3SpeakerVolume(requested, 100) == requested);
        uint8_t previous = 0;
        for (int percent = 1; percent < 100; ++percent) {
            const auto setting = coreS3SpeakerVolume(requested, percent);
            assert(setting >= previous && setting <= requested);
            previous = setting;
            // M5Unified squares master volume when producing PCM.
            const int fullScale = requested * requested;
            const int pcmLevel = setting * setting;
            assert(std::abs(pcmLevel - fullScale * percent / 100.0) <= requested);
        }
    }
}
