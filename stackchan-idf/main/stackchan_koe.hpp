#pragma once
#include "aq_synth.h"
#include "../sdk/include/stackchan/koe_abi.h"
#include "../sdk/include/stackchan/mod_abi.h"
#include <cstring>

int32_t stackchan_text_to_koe(const uint8_t* text, size_t size, uint8_t* koe, size_t capacity);

class KoeSynth {
    aq_synth_t synth_{};
    uint8_t text_[SC_KOE_MAX_TEXT + 8]{};
    bool active_{};
    int16_t source_[SC_KOE_FRAME]{}, previous_{}, triplet_[3]{};
    uint16_t index_{}, count_{};
    uint8_t phase_ = 3;
public:
    void close() { active_ = false; }
    int32_t start(const uint8_t* data, uint32_t size, bool dictionary = false) {
        if (active_) return SC_BUSY;
        if (size <= sizeof(sc_koe_options) || size > sizeof(sc_koe_options) + SC_KOE_MAX_TEXT)
            return SC_INVALID;
        sc_koe_options options;
        std::memcpy(&options, data, sizeof(options));
        if (!options.speed || options.voice > 1 || options.reserved)
            return SC_INVALID;
        const auto length = size - sizeof(options);
        if (dictionary) {
            auto status = stackchan_text_to_koe(data + sizeof(options), length, text_, SC_KOE_MAX_TEXT + 1);
            if (status != SC_OK) return status;
        } else {
            for (unsigned i = 0; i < length; ++i) {
                auto c = data[sizeof(options) + i];
                if (c < 32 || c > 126) return SC_INVALID;
            }
            std::memcpy(text_, data + sizeof(options), length);
            std::memset(text_ + length, 0, 8);
        }
        aq_synth_reset(&synth_, SC_KOE_FRAME);
        aq_synth_set_voice(&synth_, options.voice);
        if (aq_synth_set_koe(&synth_, text_, options.speed, 256) != 0) return SC_IO;
        index_ = count_ = 0;
        previous_ = 0;
        phase_ = 3;
        active_ = true;
        return SC_OK;
    }
    int32_t read24(uint8_t* output, uint32_t size) {
        if (!active_) return SC_UNAVAILABLE;
        if (!size || (size & 1) || size > 2 * 3 * SC_KOE_FRAME) return SC_INVALID;
        uint32_t n = 0;
        while (n < size / 2) {
            if (phase_ == 3) {
                if (index_ == count_) {
                    if (aq_synth_read_frame(&synth_, source_, &count_) < 0) return SC_IO;
                    index_ = 0;
                    if (!count_) break;
                }
                auto sample = source_[index_++];
                triplet_[0] = previous_;
                triplet_[1] = (2 * int32_t(previous_) + sample) / 3;
                triplet_[2] = (int32_t(previous_) + 2 * int32_t(sample)) / 3;
                previous_ = sample;
                phase_ = 0;
            }
            std::memcpy(output + n * 2, &triplet_[phase_++], sizeof(int16_t));
            ++n;
        }
        return n;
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
