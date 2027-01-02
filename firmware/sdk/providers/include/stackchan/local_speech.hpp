#pragma once
#include "stackchan/local_speech_abi.h"
#include "stackchan/mod.hpp"

namespace stackchan::voice {
class LocalSpeech {
    bool owned_{};
public:
    constexpr LocalSpeech() = default;
    LocalSpeech(const LocalSpeech&) = delete;
    LocalSpeech& operator=(const LocalSpeech&) = delete;
    ~LocalSpeech() { close(); }
    enum class Preset : uint8_t { komeMin = SC_LOCAL_SPEECH_KOME_MIN, kome = SC_LOCAL_SPEECH_KOME_STANDARD,
                                  mame = SC_LOCAL_SPEECH_MAME };
    enum class Poll { pending, samples, finished };
    struct Chunk { Poll kind; uint32_t count; };
    Status start(Preset preset, Text text, uint8_t voice = 0, uint16_t speedPercent = 100,
                 uint16_t volumePermille = 1000) {
        if (owned_) return Status::err(SC_BUSY);
        if (!text.data || !text.size || text.size > SC_LOCAL_SPEECH_MAX_TEXT)
            return Status::err(SC_INVALID);
        struct Packet { sc_local_speech_options options; char text[SC_LOCAL_SPEECH_MAX_TEXT]; } packet{};
        packet.options = {static_cast<uint8_t>(preset), voice, speedPercent, volumePermille, 0};
        detail::copy(packet.text, text.data, text.size);
        const auto status = stackchan_call(SC_LOCAL_SPEECH_START, &packet, sizeof(packet.options) + text.size);
        if (status == SC_OK) owned_ = true;
        return status == SC_OK ? Status::ok({}) : Status::err(static_cast<sc_status>(status));
    }
    Result<Chunk> poll(int16_t *pcm, uint32_t capacity) {
        if (!owned_) return Result<Chunk>::err(SC_UNAVAILABLE);
        if (!pcm || !capacity || capacity > SC_LOCAL_SPEECH_CHUNK)
            return Result<Chunk>::err(SC_INVALID);
        auto count = stackchan_call(SC_LOCAL_SPEECH_READ, pcm, capacity * sizeof(int16_t));
        if (count == SC_BUSY) return Result<Chunk>::ok({Poll::pending, 0});
        if (count < 0) return Result<Chunk>::err(static_cast<sc_status>(count));
        if (uint32_t(count) > capacity) return Result<Chunk>::err(SC_IO);
        return Result<Chunk>::ok({count ? Poll::samples : Poll::finished, static_cast<uint32_t>(count)});
    }
    void close() {
        if (!owned_) return;
        owned_ = false;
        stackchan_call(SC_LOCAL_SPEECH_CLOSE, nullptr, 0);
    }
};
}
