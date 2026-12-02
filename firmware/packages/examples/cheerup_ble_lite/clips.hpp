#pragma once
#include <stdint.h>
namespace cheerup {
inline constexpr uint8_t wave0[] = {
#embed "../../../ports/moddable/mods/examples/cheerup_ble_lite/assets/01-yay.wav"
};
inline constexpr uint8_t wave1[] = {
#embed "../../../ports/moddable/mods/examples/cheerup_ble_lite/assets/02-hooray.wav"
};
inline constexpr uint8_t wave2[] = {
#embed "../../../ports/moddable/mods/examples/cheerup_ble_lite/assets/03-wow.wav"
};
inline constexpr uint8_t wave3[] = {
#embed "../../../ports/moddable/mods/examples/cheerup_ble_lite/assets/04-wonderful.wav"
};
inline constexpr uint8_t wave4[] = {
#embed "../../../ports/moddable/mods/examples/cheerup_ble_lite/assets/05-congrats.wav"
};
struct Clip {
    const uint8_t* bytes;
    unsigned size;
};
inline constexpr Clip recordings[]{{wave0, sizeof(wave0)},
                                   {wave1, sizeof(wave1)},
                                   {wave2, sizeof(wave2)},
                                   {wave3, sizeof(wave3)},
                                   {wave4, sizeof(wave4)}};
inline Clip pcm(Clip riff) {
    unsigned i = 12;
    while (i + 8 <= riff.size) {
        const auto* p = riff.bytes + i;
        unsigned length = uint32_t(p[4]) | uint32_t(p[5]) << 8 | uint32_t(p[6]) << 16 | uint32_t(p[7]) << 24;
        if (length > riff.size - i - 8)
            return {};
        if (p[0] == 'd' && p[1] == 'a' && p[2] == 't' && p[3] == 'a' && !(length & 1))
            return {p + 8, length};
        i += 8 + length + (length & 1);
    }
    return {};
}
} // namespace cheerup
