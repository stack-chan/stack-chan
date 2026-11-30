#pragma once
#include "defaults.hpp"
#include "stackchan/chat_audioio_abi.h"
#include "stackchan/web_json.hpp"
#include "stackchan/websocket.hpp"
namespace chat_audioio {
using namespace stackchan;
class OpenAiWorker {
    uint32_t eventId_{};

  public:
    bool deepgram{}, gemini{}, oldGemini{};
    Status encoded(uint32_t kind, Text first, Text second = {}) {
        static struct {
            sc_chat_encode h;
            uint8_t bytes[8192];
        } packet;
        if (first.size + second.size > sizeof(packet.bytes))
            return Status::err(SC_LIMIT);
        packet.h = {kind, first.size, second.size, ++eventId_, 0};
        detail::copy(packet.bytes, first.data, first.size);
        detail::copy(packet.bytes + first.size, second.data, second.size);
        auto r = detail::call(SC_CHAT_OPENAI_ENCODE, &packet, sizeof(packet));
        if (r.isErr())
            return r;
        if (kind == SC_DEEPGRAM_MIC)
            return websocket::sendBinary({packet.bytes, packet.h.written});
        return websocket::send({reinterpret_cast<const char*>(packet.bytes), packet.h.written});
    }
    Status configure(Text instructions, Text voice) { return encoded(SC_CHAT_CONFIG, instructions, voice); }
    Status mic(const int16_t* samples, size_t n) {
        return encoded(gemini     ? (oldGemini ? SC_GEMINI_MIC_OLD : SC_GEMINI_MIC)
                       : deepgram ? SC_DEEPGRAM_MIC
                                  : SC_CHAT_MIC,
                       {reinterpret_cast<const char*>(samples), uint32_t(n * 2)});
    }
    Status function(Text call, Text output, bool tone = false) {
        return encoded(gemini     ? SC_GEMINI_TOOL
                       : deepgram ? (tone ? SC_DEEPGRAM_TONE : SC_DEEPGRAM_EMOTION)
                                  : SC_CHAT_TOOL,
                       call, output);
    }
};
} // namespace chat_audioio
