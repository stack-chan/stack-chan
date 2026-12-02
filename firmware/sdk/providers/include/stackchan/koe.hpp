#pragma once
#include "stackchan/koe_abi.h"
#include "stackchan/mod.hpp"

namespace stackchan::voice {
class StackchanVoice {
    Status start(int op, Text text, uint16_t speed, bool cute) const {
        if (!text.data || !text.size || text.size > SC_KOE_MAX_TEXT) return Status::err(SC_INVALID);
        struct Packet { sc_koe_options options; char text[SC_KOE_MAX_TEXT]; };
        Packet packet;
        packet.options = {speed, uint8_t(cute), 0};
        detail::copy(packet.text, text.data, text.size);
        auto code = stackchan_call(op, &packet, sizeof(packet.options) + text.size);
        return code == SC_OK ? Status::ok({}) : Status::err(static_cast<sc_status>(code));
    }
public:
    Status setKoe(Text text, uint16_t speed = 100, bool cute = false) const {
        return start(SC_KOE_START, text, speed, cute);
    }
    Status say(Text text, uint16_t speed = 100, bool cute = false) const {
        return start(SC_KOE_TEXT, text, speed, cute);
    }
    Result<uint32_t> read(MonoPcm<SC_KOE_FRAME>& frame) const {
        frame.sampleRate = SC_KOE_RATE;
        auto n = stackchan_call(SC_KOE_READ, frame.samples, sizeof(frame.samples));
        return n < 0 ? Result<uint32_t>::err(static_cast<sc_status>(n)) : Result<uint32_t>::ok(n);
    }
    Result<uint32_t> read24(int16_t* samples, uint32_t capacity) const {
        if (!samples || !capacity) return Result<uint32_t>::err(SC_INVALID);
        if (capacity > SC_KOE_FRAME * 3) capacity = SC_KOE_FRAME * 3;
        auto n = stackchan_call(SC_KOE_READ24, samples, capacity * sizeof(int16_t));
        return n < 0 ? Result<uint32_t>::err(static_cast<sc_status>(n)) : Result<uint32_t>::ok(n);
    }
    void close() const { stackchan_call(SC_KOE_CLOSE, nullptr, 0); }
};
inline Status speakJapanese(Speaker speaker, Text text) {
    StackchanVoice voice;
    auto result = speaker.runtime.acquire({100, 2048});
    if (result.isErr())
        return result;
    result = voice.say(text);
    if (result.isOk()) {
        MonoPcm<3 * SC_KOE_FRAME> block;
        block.sampleRate = 24000;
        while (result.isOk()) {
            auto count = voice.read24(block.samples, 3 * SC_KOE_FRAME);
            if (count.isErr()) {
                result = Status::err(count.error());
                break;
            }
            if (!count.value())
                break;
            result = speaker.write(block, count.value());
        }
        voice.close();
    }
    auto released = speaker.runtime.release();
    return result.isErr() ? result : released;
}
}
