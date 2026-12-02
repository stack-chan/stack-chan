#pragma once
#include "defaults.hpp"
#include "stackchan/chat_audioio_abi.h"
#include "stackchan/web_json.hpp"
#include "stackchan/websocket.hpp"
namespace chat_audioio {
using namespace stackchan;
enum class Service : uint8_t { openAI, deepgram, gemini, hume, elevenLabs };
class ConversationWorker {
    uint32_t eventId_{};

  public:
    Service service{Service::openAI};
    bool oldGemini{};
    bool advertiseRobotTools{true};
    bool providerAgent() const { return service == Service::hume || service == Service::elevenLabs; }
    uint32_t rateOut() const {
        switch (service) {
        case Service::hume:
            return 48000;
        case Service::deepgram:
        case Service::elevenLabs:
            return 16000;
        default:
            return 24000;
        }
    }
    uint32_t rateIn() const {
        return service == Service::gemini ? 24000 : service == Service::elevenLabs ? 16000 : 8000;
    }
    uint32_t flags() const {
        switch (service) {
        case Service::openAI:
            return SC_WS_OPENAI_PCM;
        case Service::deepgram:
            return SC_WS_DEEPGRAM_PCM;
        case Service::gemini:
            return SC_WS_GEMINI_PCM;
        case Service::hume:
            return SC_WS_HUME_PCM;
        case Service::elevenLabs:
            return SC_WS_ELEVEN_PCM;
        }
        return 0;
    }
    bool objectArgs() const { return providerAgent() || service == Service::gemini; }
    template <size_t N> Status parse(websocket::WorkerEvent<N>& event) const {
        const bool stripped = event.header.kind == SC_WS_AUDIO_METADATA;
        switch (service) {
        case Service::deepgram:
            event.header.kind = SC_CHAT_DEEPGRAM_PARSE;
            break;
        case Service::gemini:
            event.header.kind = SC_CHAT_GEMINI_PARSE;
            break;
        case Service::hume:
            event.header.kind = SC_CHAT_HUME_PARSE;
            break;
        case Service::elevenLabs:
            event.header.kind = SC_CHAT_ELEVEN_PARSE;
            break;
        case Service::openAI:
            break;
        }
        if (stripped)
            event.header.kind |= SC_CHAT_STRIPPED_AUDIO;
        static_assert(sizeof(sc_ws_worker_event) == sizeof(sc_chat_event));
        return detail::call(SC_CHAT_OPENAI_EVENT, &event, sizeof(event.header) + event.header.length);
    }
    static bool urlValue(Text text) {
        if (!text.size)
            return false;
        for (uint32_t i = 0; i < text.size; ++i) {
            char c = text.data[i];
            if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' ||
                  c == '_' || c == '.' || c == '~'))
                return false;
        }
        return true;
    }
    Status open(Text secret, Text modelName, Text id = {}) const {
        web::Buffer<256> url;
        if (service == Service::gemini) {
            url.append("wss://generativelanguage.googleapis.com/ws/"
                       "google.ai.generativelanguage.v1beta.GenerativeService.BidiGenerateContent?key=");
            if (!urlValue(secret)) {
                return Status::err(SC_INVALID);
            }
            url.append(secret);
        } else if (providerAgent()) {
            bool hume = service == Service::hume;
            if (!urlValue(id) || (hume && !urlValue(secret))) {
                return Status::err(SC_INVALID);
            }
            if (hume) {
                url.append("wss://api.hume.ai/v0/evi/chat?api_key=");
                url.append(secret);
                url.append("&config_id=");
            } else
                url.append("wss://api.elevenlabs.io/v1/convai/conversation?agent_id=");
            url.append(id);
        } else if (service == Service::deepgram)
            url.append("wss://agent.deepgram.com/v1/agent/converse");
        else {
            url.append("wss://api.openai.com/v1/realtime?model=");
            url.append(modelName);
        }
        static web::Buffer<SC_WS_WORKER_HEADER_LIMIT> headers;
        headers.clear();
        headers.append(service == Service::elevenLabs   ? Text{"xi-api-key: "}
                       : service == Service::hume       ? Text{"X-Hume-Api-Key: "}
                       : (service == Service::deepgram) ? Text{"Authorization: Token "}
                                                        : Text{"Authorization: Bearer "});
        headers.append(secret);
        headers.append("\r\n");
        return secret.size && headers.good() && url.good()
                   ? websocket::openWorker(url.text(), (service == Service::gemini) ? Text{} : headers.text(),
                                           flags())
                   : Status::err(SC_INVALID);
    }
    Result<Bytes> encode(uint32_t kind, Text first, Text second = {}) {
        static struct {
            sc_chat_encode h;
            uint8_t bytes[8192];
        } packet;
        if (first.size + second.size > sizeof(packet.bytes))
            return Result<Bytes>::err(SC_LIMIT);
        if (!advertiseRobotTools &&
            (kind == SC_CHAT_CONFIG || kind == SC_GEMINI_CONFIG || kind == SC_HUME_CONFIG ||
             kind == SC_DEEPGRAM_CONFIG || kind == SC_HUME_CREATE || kind == SC_ELEVEN_CREATE))
            kind |= SC_CHAT_NO_TOOLS;
        packet.h = {kind, first.size, second.size, ++eventId_, 0};
        detail::copy(packet.bytes, first.data, first.size);
        detail::copy(packet.bytes + first.size, second.data, second.size);
        auto r = detail::call(SC_CHAT_OPENAI_ENCODE, &packet, sizeof(packet));
        if (r.isErr())
            return Result<Bytes>::err(r.error());
        return Result<Bytes>::ok({packet.bytes, packet.h.written});
    }
    Status encoded(uint32_t kind, Text first, Text second = {}) {
        auto payload = encode(kind, first, second);
        if (payload.isErr())
            return Status::err(payload.error());
        auto bytes = payload.value();
        if (kind == SC_DEEPGRAM_MIC)
            return websocket::sendBinary(bytes);
        return websocket::send({reinterpret_cast<const char*>(bytes.data), bytes.size});
    }
    Status configure(Text instructions, Text voice) { return encoded(SC_CHAT_CONFIG, instructions, voice); }
    Status mic(const int16_t* samples, size_t n) {
        return encoded(service == Service::elevenLabs ? SC_ELEVEN_MIC
                       : service == Service::hume     ? SC_HUME_MIC
                       : service == Service::gemini   ? (oldGemini ? SC_GEMINI_MIC_OLD : SC_GEMINI_MIC)
                       : service == Service::deepgram ? SC_DEEPGRAM_MIC
                                                      : SC_CHAT_MIC,
                       {reinterpret_cast<const char*>(samples), uint32_t(n * 2)});
    }
    Status function(Text call, Text output, bool tone = false) {
        return encoded(service == Service::elevenLabs ? SC_ELEVEN_TOOL
                       : service == Service::hume     ? SC_HUME_TOOL
                       : service == Service::gemini   ? SC_GEMINI_TOOL
                       : service == Service::deepgram ? (tone ? SC_DEEPGRAM_TONE : SC_DEEPGRAM_EMOTION)
                                                      : SC_CHAT_TOOL,
                       call, output);
    }
};
} // namespace chat_audioio
