#include "../../../host/runtime/chat_audioio_fragments.hpp"
#include "../../../host/runtime/chat_audioio_wire.hpp"
#include "../../../host/runtime/websocket_fifo.hpp"
#include "../../sdk/include/stackchan/balloon_abi.h"
#include "../../sdk/include/stackchan/drawer_abi.h"
#include "../../sdk/include/stackchan/preference_abi.h"
#include "stackchan/mod_loader.hpp"
#include <array>
#include <cassert>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <optional>
#include <vector>
using namespace stackchan;
struct Host {
    sc_chat_ui chatState{SC_CHAT_UI_DISCONNECTED, 0};
    std::array<uint8_t, 128 * 1024> ring;
    std::array<uint8_t, 32768> message;
    std::optional<websocket::WorkerInbox> inbox;
    std::optional<chat_audioio::AudioFragments> fragments;
    std::vector<std::string> sent;
    unsigned drawers{}, reads{}, closes{}, output{}, lastEmotion{}, captureChanges{};
    unsigned network{1}, drains{}, acquisitions{};
    std::vector<uint8_t> played;
    uint64_t ms{};
    float mouth{};
    bool audio{}, mic{}, ready = true, failOpen{}, busy{};
    bool deepgram{}, gemini{}, hume{}, eleven{}, provideId{};
    std::string binary, balloon, restBody, created;
    std::vector<unsigned> methods;
    std::vector<std::string> urls;
    bool restOpen{}, manage{}, withoutMatch{};
    int failRequest{};
    void frame(std::string data) {
        assert(inbox);
        inbox->fragment(1, true, 0, data.size(), data.data(), data.size());
    }
    static int32_t call(void* self, uint32_t op, uint8_t* p, uint32_t n) {
        auto& h = *static_cast<Host*>(self);
        auto u32 = [&] {
            uint32_t x;
            std::memcpy(&x, p, 4);
            return x;
        };
        switch (op) {
        case SC_NETWORK:
            std::memcpy(p, &h.network, sizeof(h.network));
            break;
        case SC_DRAWER_SET:
            assert(n == 3 * sizeof(sc_drawer_button));
            h.drawers = 3;
            break;
        case SC_PREF_GET: {
            sc_preference pref;
            std::memcpy(&pref, p, sizeof(pref));
            std::string key(pref.key);
            if (key == "replaceModdable" && h.manage) {
                pref.kind = SC_PREF_BOOL;
                pref.number = 1;
                std::memcpy(p, &pref, sizeof(pref));
                break;
            }
            std::string value = key == "type" && h.ready                                 ? "openAIRealtime"
                                : key == "specifier" && h.hume                           ? "humeAIEVI"
                                : key == "specifier" && h.eleven                         ? "elevenLabsAgent"
                                : (key == "agentID" || key == "configID") && h.provideId ? "local-id"
                                : key == "specifier" && h.gemini                         ? "googleGeminiLive"
                                : key == "specifier" && h.deepgram                       ? "deepgramAgent"
                                : key == "apiKey"                                        ? "test-local-only"
                                                                                         : "";
            if (value.empty())
                return SC_UNAVAILABLE;
            pref.kind = SC_PREF_TEXT;
            pref.length = value.size();
            std::memcpy(p, &pref, sizeof(pref));
            std::memcpy(p + sizeof(pref), value.data(), value.size());
            break;
        }
        case SC_DRAWER_ITEM_ADD:
            ++h.drawers;
            break;
        case SC_DRAWER_REMOVE:
            --h.drawers;
            break;
        case SC_DRAWER_STATE:
        case SC_SCHEDULE:
        case SC_MOTION_LOOK_AWAY:
        case SC_MOTION_LOOK_AT:
            break;
        case SC_MOUTH:
            assert(n == sizeof(h.mouth));
            std::memcpy(&h.mouth, p, n);
            break;
        case SC_CHAT_PCM_LEVEL:
            return chat_audioio::pcmLevel(p, n);
        case SC_VOICE_TIMING: {
            sc_voice_timing t{};
            t.now_us = h.ms * 1000;
            std::memcpy(p, &t, sizeof(t));
            break;
        }
        case SC_HTTP_OPEN: {
            assert(!h.restOpen && h.manage && !h.provideId);
            sc_http_open q;
            std::memcpy(&q, p, sizeof(q));
            const char* url = reinterpret_cast<const char*>(p + sizeof(q));
            std::string target(url, q.url_size);
            assert(std::string_view(url + q.url_size + q.content_type_size, q.authorization_size) ==
                   "test-local-only");
            unsigned credential = h.hume ? SC_HTTP_AUTH_HUME : SC_HTTP_AUTH_ELEVENLABS;
            assert((q.method & credential) != 0);
            unsigned method = q.method & ~credential;
            h.methods.push_back(method);
            h.urls.push_back(target);
            h.restOpen = true;
            q.status = 200;
            std::string origin =
                h.hume ? "https://api.hume.ai/v0/evi/configs" : "https://api.elevenlabs.io/v1/convai/agents";
            if (method == 0) {
                assert(target == origin + (h.hume ? "?name=Moddable" : ""));
                h.restBody = h.hume ? R"({"configs_page":[{"name":"Unrelated","id":"keep"}]})"
                                    : R"({"agents":[{"name":"Unrelated","agent_id":"keep"}]})";
                if (!h.withoutMatch) {
                    h.restBody.resize(h.restBody.size() - 2);
                    h.restBody += h.hume ? R"(,{"name":"Moddable","id":"old-id"}]})"
                                         : R"(,{"name":"Moddable","agent_id":"old-id"}]})";
                }
            } else if (method == 2) {
                assert(target == origin + "/old-id" && !q.body_size);
                q.status = 204;
                h.restBody.clear();
            } else {
                assert(method == 1 && target == origin + (h.hume ? "" : "/create"));
                h.created.assign(url + q.url_size + q.content_type_size + q.authorization_size, q.body_size);
                assert(JsonView::parse(h.created.data(), h.created.size())
                           .field("name")
                           .identifierEquals("Moddable"));
                h.restBody = h.hume ? R"({"id":"local-id"})" : R"({"agent_id":"local-id"})";
            }
            if (h.failRequest && unsigned(h.failRequest) == h.methods.size())
                q.status = 403;
            std::memcpy(p, &q, sizeof(q));
            break;
        }
        case SC_HTTP_READ: {
            assert(h.restOpen);
            sc_http_read q{uint32_t(std::min<size_t>(13, h.restBody.size()))};
            std::memcpy(p, &q, sizeof(q));
            std::memcpy(p + sizeof(q), h.restBody.data(), q.count);
            h.restBody.erase(0, q.count);
            break;
        }
        case SC_HTTP_CLOSE:
            assert(h.restOpen);
            h.restOpen = false;
            break;
        case SC_WS_WORKER_OPEN: {
            if (h.failOpen)
                return SC_IO;
            sc_ws_worker_open req;
            std::memcpy(&req, p, sizeof(req));
            auto flags = req.url_size & SC_WS_CODEC_MASK;
            assert(flags == (h.hume       ? SC_WS_HUME_PCM
                             : h.eleven   ? SC_WS_ELEVEN_PCM
                             : h.gemini   ? SC_WS_GEMINI_PCM
                             : h.deepgram ? SC_WS_DEEPGRAM_PCM
                                          : SC_WS_OPENAI_PCM));
            req.url_size &= ~flags;
            const char* payload = reinterpret_cast<const char*>(p + sizeof(req));
            assert(std::string_view(payload, req.url_size) ==
                   (h.hume       ? "wss://api.hume.ai/v0/evi/chat?api_key=test-local-only&config_id=local-id"
                    : h.eleven   ? "wss://api.elevenlabs.io/v1/convai/conversation?agent_id=local-id"
                    : h.gemini   ? "wss://generativelanguage.googleapis.com/ws/"
                                   "google.ai.generativelanguage.v1beta.GenerativeService.BidiGenerateContent?"
                                   "key=test-local-only"
                    : h.deepgram ? "wss://agent.deepgram.com/v1/agent/converse"
                                 : "wss://api.openai.com/v1/realtime?model=gpt-realtime-mini"));
            assert(std::string_view(payload + req.url_size, req.headers_size) ==
                   (h.hume       ? "X-Hume-Api-Key: test-local-only\r\n"
                    : h.eleven   ? "xi-api-key: test-local-only\r\n"
                    : h.gemini   ? ""
                    : h.deepgram ? "Authorization: Token test-local-only\r\n"
                                 : "Authorization: Bearer test-local-only\r\n"));
            assert(!h.inbox);
            h.inbox.emplace(h.ring.data(), h.ring.size(), h.message.data(), h.message.size());
            h.fragments.emplace(flags);
            h.inbox->stream(chat_audioio::AudioFragments::ingest, &*h.fragments);
            h.inbox->connected();
            break;
        }
        case SC_WS_WORKER_NEXT:
            assert(h.inbox);
            return h.inbox->next(p, n) ? SC_OK : SC_LIMIT;
        case SC_CHAT_UI:
            assert(n == sizeof(h.chatState));
            std::memcpy(&h.chatState, p, n);
            break;
        case SC_CHAT_OPENAI_ENCODE:
            return chat_audioio::openAIEncode(p, n);
        case SC_CHAT_OPENAI_EVENT:
            return chat_audioio::openAIEvent(p, n);
        case SC_WS_CLOSE:
            assert(h.inbox);
            h.inbox.reset();
            ++h.closes;
            break;
        case SC_WS_SEND_BINARY:
            h.binary.assign(reinterpret_cast<char*>(p), n);
            break;
        case SC_WS_SEND_TEXT:
            h.sent.emplace_back(reinterpret_cast<char*>(p), n);
            break;
        case SC_AUDIO_ACQUIRE: {
            if (h.busy)
                return SC_BUSY;
            sc_budget budget{};
            assert(n == sizeof(budget));
            std::memcpy(&budget, p, n);
            const unsigned rate = h.hume ? 48000u : h.deepgram || h.eleven ? 16000u : 24000u;
            assert(budget.bytes >= rate && budget.milliseconds >= 500);
            assert(!h.audio);
            h.audio = true;
            ++h.acquisitions;
            break;
        }
        case SC_AUDIO_INPUT:
            assert(h.audio);
            h.mic = u32();
            ++h.captureChanges;
            break;
        case SC_AUDIO_STATS: {
            sc_audio_stats stats{};
            stats.output_level_q15 = 2000;
            std::memcpy(p, &stats, sizeof(stats));
            break;
        }
        case SC_AUDIO_VOLUME:
            assert(h.audio);
            break;
        case SC_AUDIO_DRAIN:
            assert(h.audio && !h.mic);
            ++h.drains;
            break;
        case SC_AUDIO_ABORT:
        case SC_AUDIO_RELEASE:
            h.mic = h.audio = false;
            break;
        case SC_AUDIO_READ: {
            assert(h.audio && h.mic && u32() == (h.eleven ? 16000u : h.gemini ? 24000u : 8000u));
            for (unsigned i = 4; i < n; i += 2) {
                const int16_t sample = i % 4 ? -32768 : 32767;
                std::memcpy(p + i, &sample, 2);
            }
            ++h.reads;
            break;
        }
        case SC_AUDIO_WRITE:
            assert(h.audio && !h.mic && u32() == (h.hume ? 48000 : h.eleven || h.deepgram ? 16000 : 24000));
            h.output += (n - 4) / 2;
            h.played.insert(h.played.end(), p + 4, p + n);
            break;
        case SC_BALLOON_SHOW:
            h.balloon.assign(reinterpret_cast<char*>(p + sizeof(sc_balloon_header)),
                             n - sizeof(sc_balloon_header));
            break;
        case SC_BALLOON_HIDE:
            h.balloon.clear();
            break;
        case SC_EMOTION:
            h.lastEmotion = u32();
            break;
        default:
            std::fprintf(stderr, "unexpected %u\n", op);
            return SC_INVALID;
        }
        return SC_OK;
    }
};
#include "../voice_path_check/websocket/fixture.hpp"
int main(int argc, char** argv) {
    if (argc == 4 && std::string_view(argv[1]) == "--voice-path")
        return verifyVoicePath(argv[2], argv[3]);
    assert(argc == 2 || argc == 3);
    Host h;
    std::ifstream f(argv[1], std::ios::binary);
    std::vector<uint8_t> bytes{std::istreambuf_iterator<char>(f), {}};
    mod_loader::Module guest;
    assert(guest.open(bytes.data() + 20, bytes.size() - 20, Host::call, &h));
    auto event = [&](unsigned op) {
        if (!guest.event(op)) {
            std::fprintf(stderr, "op=%u ms=%lu reads=%u sent=%zu %s\n", op, (unsigned long)h.ms, h.reads,
                         h.sent.size(), guest.error());
            std::abort();
        }
    };
    auto tick = [&](unsigned n = 1) {
        while (n--) {
            h.ms += 20;
            event(SC_TIMER);
        }
    };
    auto chat = [&] { event(SC_DRAWER_ACTION_BASE + 1); };
    h.ready = false;
    event(SC_CONTEXT_CREATED);
    assert(h.drawers == 0);
    h.ready = true;
    event(SC_CONTEXT_CREATED);
    assert(h.drawers == 2);
    h.failOpen = true;
    chat();
    assert(!h.audio && !h.inbox);
    h.failOpen = false;
    chat();
    assert(h.audio && !h.mic);
    assert(h.chatState.state == SC_CHAT_UI_CONNECTING);
    h.frame(R"({"type":"session.created"})");
    h.frame(R"({"type":"session.updated"})");
    tick(4);
    assert(h.reads == 1 && h.sent.size() == 2);
    assert(h.chatState.state == SC_CHAT_UI_SPEAKING && h.chatState.input_level == 32768);
    if (argc == 3)
        std::ofstream(argv[2]) << h.sent[0];
    auto session = JsonView::parse(h.sent[0].data(), h.sent[0].size());
    assert(session.field("session").field("audio").field("output").field("voice").identifierEquals("marin"));
    auto input = JsonView::parse(h.sent[1].data(), h.sent[1].size()).field("audio");
    assert(input.size() == 430 && !std::memcmp(input.data() + 1, "qiqqKqoq", 8));
    h.frame(R"({"type":"response.created"})");
    h.frame(R"({"type":"response.output_audio_transcript.delta","delta":"今日は晴れ"})");
    h.frame(R"({"type":"response.output_audio_transcript.done"})");
    h.frame(R"({"type":"response.output_audio.delta","delta":"AQACAAMA"})");
    tick(5);
    assert(!h.mic && h.output == 3 && h.balloon == "今日は晴れ");
    std::string pcm;
    for (unsigned i = 0; i < 4000; ++i)
        pcm += "GPwAANAH";
    h.frame(std::string(R"({"type":"response.output_audio.delta","delta":")") + pcm + R"("})");
    tick(14);
    assert(h.output == 12003 && h.mouth == .5f);
    h.frame(R"({"type":"response.done"})");
    tick(9);
    assert(h.mic && h.output == 18003 && h.mouth == 0);
    h.frame(
        R"({"type":"response.output_item.done","item":{"type":"function_call","name":"set_emotion","call_id":"a","arguments":"{\"emotion\":\"happy\"}"}})");
    tick();
    assert(h.lastEmotion == 3 && h.sent.back().find("Emotion set to HAPPY") != std::string::npos);
    h.frame(
        R"({"type":"response.output_item.done","item":{"type":"function_call","name":"playTone","call_id":"b","arguments":"{}"}})");
    tick();
    auto before = h.sent.size();
    h.ms += 2990;
    tick();
    assert(h.sent[before].find("playTone finished") != std::string::npos);
    for (const char* id : {"one", "two"}) {
        h.frame(
            std::string(
                R"({"type":"response.output_item.done","item":{"type":"function_call","name":"playTone","call_id":")") +
            id + R"(","arguments":"{}"}})");
        tick();
    }
    auto startResults = h.sent.size();
    h.ms += 3000;
    tick(2);
    assert(std::find_if(h.sent.begin() + startResults, h.sent.end(), [](const auto& text) {
               return text.find(R"("call_id":"one")") != text.npos;
           }) != h.sent.end());
    assert(std::find_if(h.sent.begin() + startResults, h.sent.end(), [](const auto& text) {
               return text.find(R"("call_id":"two")") != text.npos;
           }) != h.sent.end());
    h.inbox->finish(false);
    tick();
    assert(!h.inbox && !h.audio && h.closes == 1);
    assert(h.chatState.state == SC_CHAT_UI_DISCONNECTED && !h.chatState.input_level);
    chat();
    h.ms += 30001;
    tick();
    assert(!h.inbox && !h.audio && h.closes == 2);
    chat();
    event(SC_CLOSE);
    assert(!h.inbox && !h.audio && h.drawers == 0);
    h.deepgram = true;
    event(SC_CONTEXT_CREATED);
    chat();
    tick();
    h.frame(R"({"type":"Welcome"})");
    tick();
    auto setup = h.sent.back();
    auto dg = JsonView::parse(setup.data(), setup.size());
    assert(dg.field("type").identifierEquals("Settings"));
    assert(dg.field("agent")
               .field("think")
               .field("provider")
               .field("model")
               .identifierEquals("claude-3-5-haiku-latest"));
    if (argc == 3)
        std::ofstream(std::string(argv[2]) + ".deepgram") << setup;
    h.frame(R"({"type":"SettingsApplied"})");
    tick(2);
    assert(h.mic && h.binary.size() == 320 && uint8_t(h.binary[0]) == 0xaa && uint8_t(h.binary[1]) == 0x2a);
    h.frame(R"({"type":"AgentStartedSpeaking"})");
    tick();
    assert(!h.mic);
    assert(h.chatState.state == SC_CHAT_UI_LISTENING && !h.chatState.input_level);
    h.inbox->fragment(2, true, 0, 6, "abcabc", 6);
    auto count = h.output;
    tick(2);
    assert(h.output == count);
    h.frame(R"({"type":"ConversationText","role":"assistant","content":"晴れです"})");
    tick();
    assert(h.balloon == "晴れです");
    h.ms += 5000;
    tick();
    assert(h.sent.back() == R"({"type":"KeepAlive"})");
    h.frame(
        R"({"type":"FunctionCallRequest","functions":[{"id":"s","name":"set_emotion","arguments":"{\"emotion\":\"sad\"}"},{"id":"t","name":"playTone","arguments":"{}"}]})");
    tick(4);
    assert(h.lastEmotion == 2);
    assert(h.sent.back() ==
           R"({"type":"FunctionCallResponse","id":"s","name":"set_emotion","content":"Emotion set to SAD"})");
    h.ms += 3000;
    tick();
    assert(h.sent.back() ==
           R"({"type":"FunctionCallResponse","id":"t","name":"playTone","content":"playTone finished"})");
    h.frame(R"({"type":"AgentAudioDone"})");
    tick(9);
    assert(h.mic && h.output == count + 3 + 4000);
    h.frame(R"({"type":"Error","description":"fixture"})");
    tick();
    assert(!h.audio && !h.inbox);
    event(SC_CLOSE);
    h.deepgram = false;
    h.gemini = true;
    event(SC_CONTEXT_CREATED);
    chat();
    tick();
    auto gemini = h.sent.back();
    if (argc == 3)
        std::ofstream(std::string(argv[2]) + ".gemini") << gemini;
    auto setupMessage = JsonView::parse(gemini.data(), gemini.size()).field("setup");
    assert(
        setupMessage.field("model").identifierEquals("models/gemini-2.5-flash-native-audio-preview-12-2025"));
    h.frame(R"({"setupComplete":{}})");
    tick(3);
    assert(h.mic && h.sent.back().find("mediaChunks") != std::string::npos);
    auto beforeGemini = h.output;
    h.frame(
        R"({"serverContent":{"modelTurn":{"parts":[{"inlineData":{"mimeType":"audio/pcm;rate=24000","data":"AQACAAMA"}}]},"inputTranscription":{"text":"IGNORE"},"outputTranscription":{"text":"こんばんは"}}})");
    tick(9);
    assert(!h.mic && h.output == beforeGemini + 3);
    h.ms += 300;
    tick();
    assert(h.balloon == "こんばんは");
    h.frame(R"({"toolCall":{"functionCalls":[{"id":"g","name":"set_emotion","args":{"emotion":"happy"}}]}})");
    tick(4);
    assert(
        h.sent.back() ==
        R"({"toolResponse":{"functionResponses":[{"id":"g","response":{"output":"Emotion set to HAPPY"}}]}})");
    h.frame(R"({"serverContent":{"turnComplete":true}})");
    tick(12);
    assert(h.mic && h.output == beforeGemini + 6003);
    h.frame(R"({"error":{"message":"local failure"}})");
    tick(2);
    assert(!h.audio && !h.inbox);
    event(SC_CLOSE);
    h.gemini = false;
    for (bool hume : {true, false}) {
        h.hume = hume;
        h.eleven = !hume;
        h.provideId = false;
        event(SC_CONTEXT_CREATED);
        chat();
        assert(!h.audio && !h.inbox);
        h.provideId = true;
        chat();
        tick();
        h.frame(hume ? R"({"type":"chat_metadata"})" : R"({"type":"conversation_initiation_metadata"})");
        tick(3);
        assert(h.mic);
        if (hume && argc == 3)
            std::ofstream(std::string(argv[2]) + ".hume") << h.sent.back();
        tick();
        assert(h.sent.back().find(hume ? "audio_input" : "user_audio_chunk") != std::string::npos);
        auto beforeAudio = h.output;
        std::string wav(64, 'A');
        h.frame(hume ? std::string(R"({"type":"audio_output","data":")") + wav + R"("})"
                     : R"({"type":"audio","audio_event":{"audio_base_64":"AQACAAMA"}})");
        tick(6);
        assert(!h.mic && h.output == beforeAudio + (hume ? 2 : 3));
        h.frame(hume ? R"({"type":"assistant_message","message":{"role":"assistant","content":"晴れ"}})"
                     : R"({"type":"agent_response","agent_response_event":{"agent_response":"晴れ"}})");
        tick(2);
        assert(h.balloon == "晴れ");
        h.frame(
            hume
                ? R"({"type":"tool_call","tool_call_id":"f","name":"set_emotion","parameters":"{\"emotion\":\"sad\"}"})"
                : R"({"type":"client_tool_call","client_tool_call":{"tool_call_id":"f","tool_name":"set_emotion","parameters":{"emotion":"sad"}}})");
        tick(4);
        assert(h.lastEmotion == 2 &&
               h.sent.back().find(hume ? "tool_response" : "client_tool_result") != std::string::npos);
        h.frame(hume ? R"({"type":"assistant_end"})" : R"({"type":"ping","ping_event":{"event_id":37}})");
        if (!hume) {
            tick(2);
            assert(h.sent.back() == R"({"type":"pong","event_id":37})");
        }
        tick(22);
        assert(h.mic && h.output == beforeAudio + (hume ? 12002 : 4003));
        h.inbox->finish(true);
        tick();
        assert(!h.audio && !h.inbox);
        event(SC_CLOSE);

        h.provideId = false;
        h.manage = true;
        for (bool absent : {true, false}) {
            h.withoutMatch = absent;
            h.methods.clear();
            event(SC_CONTEXT_CREATED);
            chat();
            tick(40);
            assert(h.inbox && !h.restOpen);
            assert(h.methods == (absent ? std::vector<unsigned>{0, 1} : std::vector<unsigned>{0, 2, 1}));
            if (argc == 3)
                std::ofstream(std::string(argv[2]) + (hume ? ".hume-create" : ".eleven-create")) << h.created;
            event(SC_CLOSE);
            assert(!h.audio && !h.inbox && !h.restOpen);
        }
        h.methods.clear();
        h.failRequest = 1;
        event(SC_CONTEXT_CREATED);
        chat();
        tick(2);
        assert(!h.restOpen && !h.inbox && !h.audio && h.methods == std::vector<unsigned>{0});
        event(SC_CLOSE);
        h.failRequest = 0;
        h.methods.clear();
        event(SC_CONTEXT_CREATED);
        chat();
        tick();
        assert(h.restOpen);
        event(SC_CLOSE);
        assert(!h.restOpen && !h.audio && h.methods == std::vector<unsigned>{0});
        h.manage = false;
    }
}
