#pragma once
#include "aq_synth.h"
#include "../sdk/include/stackchan/koe_abi.h"
#include "../sdk/include/stackchan/mod_abi.h"
#include <cstring>

class KoeSynth {
    aq_synth_t synth_{};
    uint8_t text_[SC_KOE_MAX_TEXT + 8]{};
    bool active_{};
public:
    void close() { active_ = false; }
    int32_t start(const uint8_t* data, uint32_t size) {
        if (active_) return SC_BUSY;
        if (size <= sizeof(sc_koe_options) || size > sizeof(sc_koe_options) + SC_KOE_MAX_TEXT)
            return SC_INVALID;
        sc_koe_options options;
        std::memcpy(&options, data, sizeof(options));
        if (!options.speed || options.speed > 300 || options.voice > 1 || options.reserved)
            return SC_INVALID;
        const auto length = size - sizeof(options);
        for (unsigned i = 0; i < length; ++i) {
            auto c = data[sizeof(options) + i];
            if (c < 32 || c > 126) return SC_INVALID;
        }
        std::memcpy(text_, data + sizeof(options), length);
        std::memset(text_ + length, 0, 8);
        aq_synth_reset(&synth_, SC_KOE_FRAME);
        aq_synth_set_voice(&synth_, options.voice);
        if (aq_synth_set_koe(&synth_, text_, options.speed, 256) != 0) return SC_IO;
        active_ = true;
        return SC_OK;
    }
    int32_t read(uint8_t* data, uint32_t size) {
        if (!active_) return SC_UNAVAILABLE;
        if (size != SC_KOE_FRAME * sizeof(int16_t)) return SC_INVALID;
        int16_t frame[SC_KOE_FRAME];
        uint16_t count = 0;
        if (aq_synth_read_frame(&synth_, frame, &count) < 0) return SC_IO;
        std::memcpy(data, frame, count * sizeof(int16_t));
        return count;
    }
};
