#pragma once
#include "../../stackchan-idf/sdk/include/stackchan/chat_audioio_abi.h"
#include "../../stackchan-idf/sdk/include/stackchan/websocket_abi.h"
#include "responses_text.hpp"
#include <cstring>
#include <string_view>

namespace stackchan::chat_audioio {
inline int32_t pcmLevel(const uint8_t* bytes, uint32_t length) {
    if ((length & 1) || length > 24000 || (!bytes && length))
        return SC_INVALID;
    uint32_t sum = 0;
    for (unsigned i = 0; i < length; i += 2) {
        const int sample = int(bytes[i]) + int(static_cast<int8_t>(bytes[i + 1])) * 256;
        sum += sample < 0 ? -sample : sample;
    }
    const uint32_t frames = length / 2;
    return frames ? int32_t((sum + frames / 2) / frames) : 0;
}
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
class WorkerActions {
    std::string bytes_;

  public:
    bool push(uint8_t action, std::string_view content = {}) {
        if (content.size() > 65535 || bytes_.size() + content.size() + 3 > SC_WS_MESSAGE_LIMIT)
            return false;
        bytes_ += char(action);
        bytes_ += char(content.size() & 255);
        bytes_ += char(content.size() >> 8);
        bytes_.append(content);
        return true;
    }
    bool transcription(JsonView data) {
        if (!data.valid())
            return true;
        std::string text;
        return responses::decode(responses::raw(data.field("text")), text) && push(SC_CHAT_TEXT, text);
    }
    int32_t write(uint8_t* data, uint32_t capacity) const {
        if (bytes_.size() > capacity)
            return SC_LIMIT;
        sc_chat_event h{SC_CHAT_BATCH, uint32_t(bytes_.size())};
        std::memcpy(data, &h, sizeof(h));
        std::memcpy(data + sizeof(h), bytes_.data(), bytes_.size());
        return SC_OK;
    }
};
inline int32_t geminiEvent(JsonView root, uint8_t* packet, uint32_t capacity) {
    WorkerActions actions;
    if (root.field("setupComplete").valid())
        actions.push(SC_CHAT_READY);
    else if (root.field("error").valid())
        actions.push(SC_CHAT_FAILED);
    else if (auto content = root.field("serverContent"); content.valid()) {
        auto parts = content.field("modelTurn").field("parts");
        bool audio = false;
        for (unsigned i = 0;; ++i) {
            auto part = parts.at(i);
            if (!part.valid())
                break;
            auto in = part.field("inlineData");
            if (!in.field("mimeType").identifierEquals("audio/pcm;rate=24000"))
                continue;
            std::string encoded;
            if (!responses::decode(responses::raw(in.field("data")), encoded))
                return SC_INVALID;
            std::string samples(encoded.size(), 0);
            uint32_t n = 0;
            if (!pcm(encoded, reinterpret_cast<uint8_t*>(samples.data()), n))
                return SC_INVALID;
            if (!audio && !actions.push(SC_CHAT_LISTEN))
                return SC_LIMIT;
            if (!actions.push(SC_CHAT_PCM, std::string_view(samples.data(), n)))
                return SC_LIMIT;
            audio = true;
        }
        if (content.field("turnComplete").equals("true") && !actions.push(SC_CHAT_SPEAK))
            return SC_LIMIT;
        if (!actions.transcription(content.field("outputTranscription")))
            return SC_INVALID;
    } else if (auto list = root.field("toolCall").field("functionCalls"); list.valid()) {
        if (!actions.push(SC_CHAT_LISTEN))
            return SC_LIMIT;
        for (unsigned i = 0;; ++i) {
            auto item = list.at(i);
            if (!item.valid())
                break;
            if (!actions.push(SC_CHAT_CALL, responses::raw(item)))
                return SC_LIMIT;
        }
    }
    return actions.write(packet, capacity);
}
inline int32_t agentEvent(JsonView root, bool hume, bool stripped, uint8_t* packet, uint32_t capacity) {
    WorkerActions actions;
    const auto type = root.field("type");
    if (type.identifierEquals("error"))
        actions.push(SC_CHAT_FAILED);
    else if (hume && type.identifierEquals("chat_metadata")) {
        actions.push(SC_CHAT_CONFIGURE);
        actions.push(SC_CHAT_READY);
    } else if (!hume && type.identifierEquals("conversation_initiation_metadata"))
        actions.push(SC_CHAT_READY);
    else if ((hume && type.identifierEquals("audio_output")) || (!hume && type.identifierEquals("audio"))) {
        auto field = hume ? root.field("data") : root.field("audio_event").field("audio_base_64");
        std::string encoded;
        if (!responses::decode(responses::raw(field), encoded))
            return SC_INVALID;
        std::string samples(encoded.size(), 0);
        uint32_t n = 0;
        if (!pcm(encoded, reinterpret_cast<uint8_t*>(samples.data()), n))
            return SC_INVALID;
        unsigned prefix = hume && !(stripped && encoded.empty()) ? 44 : 0;
        if (n < prefix)
            return SC_INVALID;
        actions.push(SC_CHAT_LISTEN);
        if (!actions.push(SC_CHAT_PCM, std::string_view(samples.data() + prefix, n - prefix)))
            return SC_LIMIT;
    } else if (hume && type.identifierEquals("assistant_end"))
        actions.push(SC_CHAT_SPEAK);
    else if (!hume && type.identifierEquals("ping")) {
        auto id = root.field("ping_event").field("event_id");
        int number;
        if (!id.integer(number))
            return SC_INVALID;
        std::string pong = R"({"type":"pong","event_id":)";
        pong.append(id.data(), id.size());
        pong += '}';
        if (!actions.push(SC_CHAT_REPLY, pong) || !actions.push(SC_CHAT_SPEAK))
            return SC_LIMIT;
    } else if ((hume && type.identifierEquals("assistant_message") &&
                root.field("message").field("role").identifierEquals("assistant")) ||
               (!hume && type.identifierEquals("agent_response"))) {
        auto field = hume ? root.field("message").field("content")
                          : root.field("agent_response_event").field("agent_response");
        std::string value;
        if (!responses::decode(responses::raw(field), value))
            return SC_INVALID;
        if (!actions.push(SC_CHAT_TEXT_FINAL, value))
            return SC_LIMIT;
    } else if (hume && type.identifierEquals("tool_call")) {
        actions.push(SC_CHAT_LISTEN);
        auto id = root.field("tool_call_id"), name = root.field("name"), args = root.field("parameters");
        std::string decoded;
        if (!responses::string(id) || !responses::string(name) ||
            !responses::decode(responses::raw(args), decoded))
            return SC_INVALID;
        auto arguments = responses::parse(decoded);
        if (!arguments.valid())
            return SC_INVALID;
        std::string call = R"({"id":)";
        call += responses::raw(id);
        call += R"(,"name":)";
        call += responses::raw(name);
        call += R"(,"args":)";
        call += responses::raw(arguments);
        call += '}';
        if (!actions.push(SC_CHAT_CALL, call))
            return SC_LIMIT;
    } else if (!hume && type.identifierEquals("client_tool_call")) {
        auto tool = root.field("client_tool_call"), id = tool.field("tool_call_id"),
             name = tool.field("tool_name"), args = tool.field("parameters");
        if (!responses::string(id) || !responses::string(name) || !args.valid())
            return SC_INVALID;
        std::string call = R"({"id":)";
        call += responses::raw(id);
        call += R"(,"name":)";
        call += responses::raw(name);
        call += R"(,"args":)";
        call += responses::raw(args);
        call += '}';
        if (!actions.push(SC_CHAT_CALL, call))
            return SC_LIMIT;
    }
    return actions.write(packet, capacity);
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
    bool stripped = (request.kind & SC_CHAT_STRIPPED_AUDIO) != 0;
    request.kind &= ~SC_CHAT_STRIPPED_AUDIO;
    if (request.kind >= SC_CHAT_HUME_FIND && request.kind <= SC_CHAT_ELEVEN_ID) {
        bool hume = request.kind == SC_CHAT_HUME_FIND || request.kind == SC_CHAT_HUME_ID;
        const char* field = hume ? "id" : "agent_id";
        auto id = object.field(field);
        if (request.kind == SC_CHAT_HUME_FIND || request.kind == SC_CHAT_ELEVEN_FIND) {
            auto matches = object.field(hume ? "configs_page" : "agents");
            if (!responses::array(matches))
                return SC_INVALID;
            id = {};
            for (unsigned i = 0;; ++i) {
                auto item = matches.at(i);
                if (!item.valid())
                    break;
                if (item.field("name").identifierEquals("Moddable")) {
                    id = item.field(field);
                    if (!responses::string(id))
                        return SC_INVALID;
                    break;
                }
            }
        } else if (!responses::string(id))
            return SC_INVALID;
        std::string decoded;
        if (id.valid() && !responses::decode(responses::raw(id), decoded))
            return SC_INVALID;
        if (decoded.size() > 128)
            return SC_LIMIT;
        out.length = decoded.size();
        std::memcpy(buffer, decoded.data(), out.length);
        std::memcpy(data, &out, sizeof(out));
        return SC_OK;
    }
    if (request.kind == SC_CHAT_HUME_PARSE || request.kind == SC_CHAT_ELEVEN_PARSE)
        return agentEvent(object, request.kind == SC_CHAT_HUME_PARSE, stripped, data, size - sizeof(request));
    if (request.kind == SC_CHAT_GEMINI_PARSE)
        return geminiEvent(object, data, size - sizeof(request));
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
inline constexpr std::string_view declarations =
    R"TOOLS([{"type":"function","name":"set_emotion","description":"Set the robot's emotion","parameters":{"type":"object","properties":{"emotion":{"type":"string","description":"Emotion to set for the robot. One of: NEUTRAL, ANGRY, SAD, HAPPY, SLEEPY, DOUBTFUL, COLD, HOT"}},"required":["emotion"]}},{"type":"function","name":"playTone","description":"Play a sequence of tones. Each token can be note or frequency with optional duration: C4:220, F#4:180, 440:200, R:120.","parameters":{"type":"object","properties":{"tones":{"type":"array","description":"Ordered tone tokens to play","items":{"type":"string"}}},"required":["tones"]}}])TOOLS";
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
    const bool noTools = (h.kind & SC_CHAT_NO_TOOLS) != 0;
    const bool failedTool = (h.kind & SC_CHAT_TOOL_FAILED) != 0;
    h.kind &= ~(SC_CHAT_NO_TOOLS | SC_CHAT_TOOL_FAILED);
    if (failedTool && h.kind != SC_CHAT_TOOL && h.kind != SC_GEMINI_TOOL && h.kind != SC_HUME_TOOL &&
        h.kind != SC_ELEVEN_TOOL && h.kind != SC_DEEPGRAM_EMOTION)
        return SC_INVALID;
    constexpr std::string_view toolError = R"({"error":"tool_failed"})";
    if (noTools && h.kind != SC_CHAT_CONFIG && h.kind != SC_GEMINI_CONFIG && h.kind != SC_HUME_CONFIG &&
        h.kind != SC_DEEPGRAM_CONFIG && h.kind != SC_HUME_CREATE && h.kind != SC_ELEVEN_CREATE)
        return SC_INVALID;
    const auto toolsJson = noTools ? std::string_view("[]") : declarations;
    if (h.kind == SC_CHAT_CONFIG) {
        out =
            R"__S__({"type":"session.update","session":{"type":"realtime","audio":{"input":{"format":{"type":"audio/pcma"},"transcription":{"model":"whisper-1"},"turn_detection":{"type":"server_vad","threshold":0.5,"prefix_padding_ms":300,"silence_duration_ms":500,"create_response":true}},"output":{"format":{"type":"audio/pcm","rate":24000},"voice":)__S__";
        responses::quote(out, {payload + h.first, h.second});
        out += R"__S__(}},"instructions":)__S__";
        responses::quote(out, {payload, h.first});
        if (noTools)
            out += R"(,"tools":[],"tool_choice":"auto"},"event_id":")";
        else
            out +=
                R"__S__(,"tools":[{"type":"function","name":"set_emotion","description":"Set the robot's emotion","parameters":{"type":"object","properties":{"emotion":{"type":"string","description":"Emotion to set for the robot. One of: NEUTRAL, ANGRY, SAD, HAPPY, SLEEPY, DOUBTFUL, COLD, HOT"}},"required":["emotion"],"additionalProperties":false}},{"type":"function","name":"playTone","description":"Play a sequence of tones. Each token can be note or frequency with optional duration: C4:220, F#4:180, 440:200, R:120.","parameters":{"type":"object","properties":{"tones":{"type":"array","description":"Ordered tone tokens to play","items":{"type":"string"}}},"required":["tones"],"additionalProperties":false}}],"tool_choice":"auto"},"event_id":")__S__";
    } else if (h.kind == SC_GEMINI_CONFIG) {
        std::string_view options(payload + h.first, h.second);
        auto split = options.find(char(0));
        if (split == options.npos)
            return SC_INVALID;
        out = R"({"setup":{"model":)";
        responses::quote(out, std::string("models/") + std::string(options.substr(split + 1)));
        out +=
            R"(,"generationConfig":{"responseModalities":"audio","speechConfig":{"voiceConfig":{"prebuiltVoiceConfig":{"voiceName":)";
        responses::quote(out, options.substr(0, split));
        out += R"(}}}},"systemInstruction":{"parts":[{"text":)";
        responses::quote(out, {payload, h.first});
        out += R"(}]},"tools":{"functionDeclarations":)";
        out += toolsJson;
        out += R"(},"inputAudioTranscription":{},"outputAudioTranscription":{}}})";
    } else if (h.kind == SC_HUME_CREATE || h.kind == SC_ELEVEN_CREATE) {
        std::string_view options(payload + h.first, h.second);
        auto split = options.find(char(0));
        if (split == options.npos)
            return SC_INVALID;
        auto voice = options.substr(0, split);
        options.remove_prefix(split + 1);
        split = options.find(char(0));
        if (split == options.npos)
            return SC_INVALID;
        auto provider = options.substr(0, split), model = options.substr(split + 1);
        if (h.kind == SC_HUME_CREATE) {
            out = R"({"evi_version":"4-mini","name":"Moddable","language_model":{"model_provider":)";
            responses::quote(out, provider);
            out += R"(,"model_resource":)";
            responses::quote(out, model);
            out += '}';
            if (!voice.empty()) {
                out += R"(,"voice":{"provider":"HUME_AI","id":)";
                responses::quote(out, voice);
                out += '}';
            }
            out += '}';
        } else {
            out =
                R"({"conversation_config":{"asr":{"user_input_audio_format":"pcm_16000"},"tts":{"agent_output_audio_format":"pcm_16000")";
            if (!voice.empty()) {
                out += R"(,"voice_id":)";
                responses::quote(out, voice);
            }
            out +=
                R"(},"conversation":{"client_events":["audio","interruption","user_transcript","agent_response","client_tool_call"]},"agent":{"prompt":{"prompt":)";
            responses::quote(out, {payload, h.first});
            out += R"(,"llm":)";
            responses::quote(out, model);
            out += R"(,"tools":[)";
            auto descriptors = responses::parse(toolsJson);
            unsigned seed = h.sequence;
            for (unsigned i = 0;; ++i) {
                auto tool = descriptors.at(i);
                if (!tool.valid())
                    break;
                if (i)
                    out += ',';
                out += R"({"type":"client","name":)";
                out += responses::raw(tool.field("name"));
                out += R"(,"description":)";
                out += responses::raw(tool.field("description"));
                out += R"(,"parameters":)";
                out += responses::raw(tool.field("parameters"));
                out += R"(,"id":"tool)";
                constexpr char chars[] = "123456789ABCDEFGHJKLMNPQRSTUVWXYZabcdefghijkmnopqrstuvwxyz";
                for (unsigned j = 0; j < 17; ++j) {
                    seed = 1664525u * seed + 1013904223u;
                    out += chars[(seed >> 8) % 58];
                }
                out += R"("})";
            }
            out += R"(]}}},"name":"Moddable"})";
        }
    } else if (h.kind == SC_HUME_CONFIG) {
        out =
            R"({"type":"session_settings","audio":{"channels":1,"encoding":"linear16","sample_rate":8000},"system_prompt":)";
        responses::quote(out, {payload, h.first});
        out += R"(,"tools":[)";
        auto tools = responses::parse(toolsJson);
        for (unsigned i = 0;; ++i) {
            auto tool = tools.at(i);
            if (!tool.valid())
                break;
            if (i)
                out += ',';
            out += R"({"type":"function","name":)";
            out += responses::raw(tool.field("name"));
            out += R"(,"description":)";
            out += responses::raw(tool.field("description"));
            out += R"(,"parameters":)";
            responses::quote(out, responses::raw(tool.field("parameters")));
            out += '}';
        }
        out += "]}";
    } else if (h.kind == SC_HUME_TOOL || h.kind == SC_ELEVEN_TOOL) {
        bool hume = h.kind == SC_HUME_TOOL;
        out = hume ? R"({"type":"tool_response","tool_call_id":)"
                   : R"({"type":"client_tool_result","tool_call_id":)";
        responses::quote(out, {payload, h.first});
        out += hume ? R"(,"content":)" : R"(,"result":)";
        std::string json;
        if (failedTool)
            json = toolError;
        else
            responses::quote(json, {payload + h.first, h.second});
        responses::quote(out, json);
        if (!hume)
            out += R"(,"is_error":false)";
        out += '}';
    } else if (h.kind == SC_GEMINI_TOOL) {
        out = R"({"toolResponse":{"functionResponses":[{"id":)";
        responses::quote(out, {payload, h.first});
        out += R"(,"response":{"output":)";
        if (failedTool)
            out += toolError;
        else
            responses::quote(out, {payload + h.first, h.second});
        out += "}}]}}";
    } else if (h.kind == SC_GEMINI_MIC || h.kind == SC_GEMINI_MIC_OLD || h.kind == SC_HUME_MIC ||
               h.kind == SC_ELEVEN_MIC) {
        if (h.second || h.first % 2)
            return SC_INVALID;
        out = h.kind == SC_GEMINI_MIC
                  ? R"({"realtimeInput":{"audio":{"mimeType":"audio/pcm;rate=24000","data":")"
                  : R"({"realtimeInput":{"mediaChunks":[{"mimeType":"audio/pcm;rate=24000","data":")";
        if (h.kind == SC_HUME_MIC)
            out = R"({"type":"audio_input","data":")";
        if (h.kind == SC_ELEVEN_MIC)
            out = R"({"user_audio_chunk":")";
        constexpr char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        const auto* input = reinterpret_cast<const uint8_t*>(payload);
        for (uint32_t i = 0; i < h.first; i += 3) {
            unsigned bits = unsigned(input[i]) << 16;
            if (i + 1 < h.first)
                bits |= unsigned(input[i + 1]) << 8;
            if (i + 2 < h.first)
                bits |= input[i + 2];
            out += alphabet[bits >> 18];
            out += alphabet[(bits >> 12) & 63];
            out += i + 1 < h.first ? alphabet[(bits >> 6) & 63] : '=';
            out += i + 2 < h.first ? alphabet[bits & 63] : '=';
        }
        out += h.kind == SC_HUME_MIC || h.kind == SC_ELEVEN_MIC ? R"("})"
               : h.kind == SC_GEMINI_MIC                        ? R"("}}})"
                                                                : R"("}]}})";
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
        out += R"__S__(,"functions":)__S__";
        out += toolsJson;
        out += R"__S__(},"speak":{"provider":{"type":"deepgram","model":)__S__";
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
        responses::quote(out, failedTool                      ? std::string_view(payload + h.first, h.second)
                              : h.kind == SC_DEEPGRAM_EMOTION ? "set_emotion"
                                                              : "playTone");
        out += R"(,"content":)";
        if (failedTool)
            out += toolError;
        else
            responses::quote(out, {payload + h.first, h.second});
        out += "}";
    } else if (h.kind == SC_CHAT_TOOL) {
        out = R"({"type":"conversation.item.create","item":{"type":"function_call_output","call_id":)";
        responses::quote(out, {payload, h.first});
        out += R"(,"output":)";
        std::string nested;
        if (failedTool)
            nested = toolError;
        else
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
