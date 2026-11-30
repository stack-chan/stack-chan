#pragma once
#include "../../stackchan-idf/sdk/include/stackchan/chat_audioio_abi.h"
#include "../../stackchan-idf/sdk/include/stackchan/websocket_abi.h"
#include "responses_text.hpp"
#include <cstring>
#include <string_view>

namespace stackchan::chat_audioio {
inline int digit(unsigned char c) {
    if (c >= 'A' && c <= 'Z')
        return c - 'A';
    if (c >= 'a' && c <= 'z')
        return c - 'a' + 26;
    if (c >= '0' && c <= '9')
        return c - '0' + 52;
    return c == '+' ? 62 : c == '/' ? 63 : -1;
}
inline bool pcm(std::string_view base64, uint8_t* output, uint32_t& size) {
    size = 0;
    if (base64.size() % 4)
        return false;
    for (size_t i = 0; i < base64.size(); i += 4) {
        const int a = digit(base64[i]), b = digit(base64[i + 1]), c = digit(base64[i + 2]),
                  d = digit(base64[i + 3]);
        const bool pad1 = base64[i + 2] == '=', pad2 = base64[i + 3] == '=';
        if (a < 0 || b < 0 || (!pad1 && c < 0) || (!pad2 && d < 0) || (pad1 && !pad2) ||
            ((pad1 || pad2) && i + 4 != base64.size()) || (pad1 && (b & 15)) || (pad2 && !pad1 && (c & 3)))
            return false;
        output[size++] = uint8_t((a << 2) | (b >> 4));
        if (!pad1)
            output[size++] = uint8_t((b << 4) | (c >> 2));
        if (!pad2)
            output[size++] = uint8_t((c << 6) | d);
    }
    return !(size & 1);
}
inline bool deepgramEvent(JsonView object, uint8_t* buffer, sc_chat_event& out) {
    auto type = object.field("type");
    if (type.identifierEquals("Welcome"))
        out.kind = SC_CHAT_CONFIGURE;
    else if (type.identifierEquals("SettingsApplied"))
        out.kind = SC_CHAT_READY;
    else if (type.identifierEquals("AgentStartedSpeaking"))
        out.kind = SC_CHAT_LISTEN;
    else if (type.identifierEquals("AgentAudioDone"))
        out.kind = SC_CHAT_SPEAK;
    else if (type.identifierEquals("Error"))
        out.kind = SC_CHAT_FAILED;
    else if (type.identifierEquals("ConversationText") &&
             object.field("role").identifierEquals("assistant")) {
        std::string text;
        if (!responses::decode(responses::raw(object.field("content")), text))
            return false;
        out.kind = SC_CHAT_TEXT_FINAL;
        out.length = text.size();
        std::memcpy(buffer, text.data(), out.length);
    } else if (type.identifierEquals("FunctionCallRequest")) {
        auto items = object.field("functions");
        if (!responses::array(items))
            return false;
        out.kind = SC_CHAT_CALL_LIST;
        out.length = items.size();
        std::memmove(buffer, items.data(), out.length);
    }
    return true;
}
inline int32_t openAIEvent(uint8_t* data, uint32_t size) {
    if (size < sizeof(sc_chat_event) || size > sizeof(sc_chat_event) + SC_WS_MESSAGE_LIMIT)
        return SC_INVALID;
    auto* buffer = data + sizeof(sc_chat_event);
    auto object = JsonView::parse(reinterpret_cast<const char*>(buffer), size - sizeof(sc_chat_event));
    if (!object.valid())
        return SC_INVALID;
    auto type = object.field("type");
    sc_chat_event request{}, out{};
    std::memcpy(&request, data, sizeof(request));
    if (request.kind == SC_CHAT_DEEPGRAM_PARSE) {
        if (!deepgramEvent(object, buffer, out))
            return SC_INVALID;
        std::memcpy(data, &out, sizeof(out));
        return SC_OK;
    }
    if (object.field("response").field("status").identifierEquals("failed") || type.identifierEquals("error"))
        out.kind = SC_CHAT_FAILED;
    else if (type.identifierEquals("session.created"))
        out.kind = SC_CHAT_CONFIGURE;
    else if (type.identifierEquals("session.updated"))
        out.kind = SC_CHAT_READY;
    else if (type.identifierEquals("response.created"))
        out.kind = SC_CHAT_LISTEN;
    else if (type.identifierEquals("response.done"))
        out.kind = SC_CHAT_SPEAK;
    else if (type.identifierEquals("response.output_audio_transcript.done"))
        out.kind = SC_CHAT_TEXT_FINAL;
    else if (type.identifierEquals("response.output_audio.delta") ||
             type.identifierEquals("response.output_audio_transcript.delta")) {
        bool audio = type.identifierEquals("response.output_audio.delta");
        auto delta = object.field("delta");
        if (!delta.valid())
            return SC_INVALID;
        std::string value;
        if (!stackchan::responses::decode({delta.data(), delta.size()}, value))
            return SC_INVALID;
        if (audio) {
            if (!pcm(value, buffer, out.length))
                return SC_INVALID;
            out.kind = SC_CHAT_PCM;
        } else {
            out.kind = SC_CHAT_TEXT;
            out.length = value.size();
            std::memcpy(buffer, value.data(), out.length);
        }
    } else if (type.identifierEquals("response.output_item.done")) {
        auto item = object.field("item");
        if (item.field("type").identifierEquals("function_call")) {
            out.kind = SC_CHAT_CALL;
            out.length = item.size();
            std::memmove(buffer, item.data(), out.length);
        }
    }
    std::memcpy(data, &out, sizeof(out));
    return SC_OK;
}
inline uint8_t alaw(int16_t sample) {
    unsigned magnitude = sample < 0 ? unsigned(-int(sample) - 1) : unsigned(sample);
    unsigned segment = 0;
    for (unsigned bits = magnitude >> 8; bits; bits >>= 1)
        ++segment;
    unsigned mantissa = (magnitude >> (segment ? segment + 3 : 4)) & 15;
    return uint8_t((sample < 0 ? 0x55 : 0xd5) ^ (segment << 4) ^ mantissa);
}

inline int32_t openAIEncode(uint8_t* packet, uint32_t n) {
    sc_chat_encode h{};
    if (n < sizeof(h) || n > sizeof(h) + 8192)
        return SC_INVALID;
    std::memcpy(&h, packet, sizeof(h));
    size_t capacity = n - sizeof(h);
    if (h.first > capacity || h.second > capacity - h.first)
        return SC_INVALID;
    char* payload = reinterpret_cast<char*>(packet + sizeof(h));
    std::string out;
    if (h.kind == SC_CHAT_CONFIG) {
        out =
            R"__S__({"type":"session.update","session":{"type":"realtime","audio":{"input":{"format":{"type":"audio/pcma"},"transcription":{"model":"whisper-1"},"turn_detection":{"type":"server_vad","threshold":0.5,"prefix_padding_ms":300,"silence_duration_ms":500,"create_response":true}},"output":{"format":{"type":"audio/pcm","rate":24000},"voice":)__S__";
        responses::quote(out, {payload + h.first, h.second});
        out += R"__S__(}},"instructions":)__S__";
        responses::quote(out, {payload, h.first});
        out +=
            R"__S__(,"tools":[{"type":"function","name":"set_emotion","description":"Set the robot's emotion","parameters":{"type":"object","properties":{"emotion":{"type":"string","description":"Emotion to set for the robot. One of: NEUTRAL, ANGRY, SAD, HAPPY, SLEEPY, DOUBTFUL, COLD, HOT"}},"required":["emotion"],"additionalProperties":false}},{"type":"function","name":"playTone","description":"Play a sequence of tones. Each token can be note or frequency with optional duration: C4:220, F#4:180, 440:200, R:120.","parameters":{"type":"object","properties":{"tones":{"type":"array","description":"Ordered tone tokens to play","items":{"type":"string"}}},"required":["tones"],"additionalProperties":false}}],"tool_choice":"auto"},"event_id":")__S__";
    } else if (h.kind == SC_DEEPGRAM_CONFIG) {
        std::string_view options(payload + h.first, h.second);
        auto field = [&] {
            auto p = options.find('\0');
            if (p == options.npos)
                return std::string_view{};
            auto value = options.substr(0, p);
            options.remove_prefix(p + 1);
            return value;
        };
        auto voice = field(), provider = field(), model = options;
        if (voice.empty() || provider.empty() || model.empty())
            return SC_INVALID;
        out =
            R"({"type":"Settings","experimental":true,"audio":{"input":{"encoding":"alaw","sample_rate":8000},"output":{"encoding":"linear16","sample_rate":16000}},"agent":{"listen":{"provider":{"type":"deepgram","model":"flux-general-en"}},"think":{"provider":{"type":)";
        responses::quote(out, provider);
        out += R"(,"model":)";
        responses::quote(out, model);
        out += R"(},"prompt":)";
        responses::quote(out, {payload, h.first});
        out +=
            R"__S__(,"functions":[{"type":"function","name":"set_emotion","description":"Set the robot's emotion","parameters":{"type":"object","properties":{"emotion":{"type":"string","description":"Emotion to set for the robot. One of: NEUTRAL, ANGRY, SAD, HAPPY, SLEEPY, DOUBTFUL, COLD, HOT"}},"required":["emotion"]}},{"type":"function","name":"playTone","description":"Play a sequence of tones. Each token can be note or frequency with optional duration: C4:220, F#4:180, 440:200, R:120.","parameters":{"type":"object","properties":{"tones":{"type":"array","description":"Ordered tone tokens to play","items":{"type":"string"}}},"required":["tones"]}}]},"speak":{"provider":{"type":"deepgram","model":)__S__";
        responses::quote(out, voice);
        out += "}}}}";
    } else if (h.kind == SC_DEEPGRAM_MIC) {
        if (h.second || h.first % 2)
            return SC_INVALID;
        out.resize(h.first / 2);
        for (unsigned i = 0; i < out.size(); ++i) {
            int16_t sample;
            std::memcpy(&sample, payload + 2 * i, 2);
            out[i] = char(alaw(sample));
        }
    } else if (h.kind == SC_DEEPGRAM_EMOTION || h.kind == SC_DEEPGRAM_TONE) {
        out = R"({"type":"FunctionCallResponse","id":)";
        responses::quote(out, {payload, h.first});
        out += R"(,"name":)";
        responses::quote(out, h.kind == SC_DEEPGRAM_EMOTION ? "set_emotion" : "playTone");
        out += R"(,"content":)";
        responses::quote(out, {payload + h.first, h.second});
        out += "}";
    } else if (h.kind == SC_CHAT_TOOL) {
        out = R"({"type":"conversation.item.create","item":{"type":"function_call_output","call_id":)";
        responses::quote(out, {payload, h.first});
        out += R"(,"output":)";
        std::string nested;
        responses::quote(nested, {payload + h.first, h.second});
        responses::quote(out, nested);
        out += R"(},"event_id":")";
    } else if (h.kind == SC_CHAT_MIC) {
        if (h.second || (h.first & 1))
            return SC_INVALID;
        constexpr char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        out = R"__S__({"type":"input_audio_buffer.append","audio":")__S__";
        auto sample = [&](size_t i) {
            int16_t x;
            std::memcpy(&x, payload + 2 * i, 2);
            return alaw(x);
        };
        for (size_t i = 0, len = h.first / 2; i < len; i += 3) {
            unsigned bits = unsigned(sample(i)) << 16;
            if (i + 1 < len)
                bits |= unsigned(sample(i + 1)) << 8;
            if (i + 2 < len)
                bits |= sample(i + 2);
            out += alphabet[bits >> 18];
            out += alphabet[(bits >> 12) & 63];
            out += i + 1 < len ? alphabet[(bits >> 6) & 63] : '=';
            out += i + 2 < len ? alphabet[bits & 63] : '=';
        }
        out += "\"}";
    } else
        return SC_INVALID;
    if (h.kind == SC_CHAT_CONFIG || h.kind == SC_CHAT_TOOL) {
        out += "event_";
        unsigned seed = h.sequence;
        constexpr char digits[] = "123456789ABCDEFGHJKLMNPQRSTUVWXYZabcdefghijkmnopqrstuvwxyz";
        for (int i = 0; i < 15; ++i) {
            seed = seed * 1664525u + 1013904223u;
            out += digits[(seed >> 8) % 58];
        }
        out += "\"}";
    }
    if (out.size() > capacity)
        return SC_LIMIT;
    h.written = out.size();
    std::memcpy(packet, &h, sizeof(h));
    std::memcpy(payload, out.data(), h.written);
    return SC_OK;
}
} // namespace stackchan::chat_audioio
