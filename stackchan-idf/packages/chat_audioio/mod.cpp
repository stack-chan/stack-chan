#include "agent_management.hpp"
#include "openai.hpp"
#include "presentation.hpp"
#include "stackchan/drawer.hpp"
#include "stackchan/json_view.hpp"
#include "stackchan/preferences.hpp"
namespace {
using namespace chat_audioio;
enum class Phase : uint8_t { offline, connecting, microphone, speaker };
Phase phase = Phase::offline;
ConversationWorker worker;
Presentation screen;
websocket::WorkerEvent<SC_WS_MESSAGE_LIMIT> event;
AgentManagement management{event};
PreferenceBuffer<4096> instructions;
PreferenceBuffer<96> voice, model;
PreferenceBuffer<256> type;
struct DeferredTone {
    web::Buffer<128> call;
    uint32_t due;
};
constexpr unsigned maxDeferredTones = 16;
DeferredTone deferredTones[maxDeferredTones]{};
unsigned toneHead{}, toneCount{};
web::Buffer<512> argJson, callName, callId, result;
voice::MonoPcm<320> capture{8000, {}};
constexpr unsigned submitMilliseconds = 80;
unsigned batchOffset{}, batchSize{};
unsigned pcmStart{}, pcmBytes{}, registered{}, callIndex{}, callBytes{}, silenceFrames{};
voice::MonoPcm<48000 * submitMilliseconds / 1000> silence{24000, {}};
bool waiting{};
uint32_t deadline{}, nextLook{}, keepAliveAt{}, randomState = 7;
bool following{}, socketOwned{}, audioOwned{};
template <size_t N>
Text pref(const char* key, unsigned length, PreferenceBuffer<N>& out, Text fallback = {}) {
    auto status = Preference::get("chat", {key, length}, out);
    return status.isOk() && out.header.kind == SC_PREF_TEXT ? out.text() : fallback;
}
template <size_t N, size_t M> Text pref(const char (&key)[M], PreferenceBuffer<N>& out, Text fallback = {}) {
    return pref(key, M - 1, out, fallback);
}
bool eq(Text a, Text b) {
    if (a.size != b.size)
        return false;
    for (unsigned i = 0; i < a.size; ++i)
        if (a.data[i] != b.data[i])
            return false;
    return true;
}
uint32_t now(StackchanContext& ctx) {
    auto reading = ctx.audio.speaker.runtime.timing();
    return reading.isOk() ? uint32_t(reading.value().now_us / 1000) : 0;
}
bool due(uint32_t t, uint32_t goal) {
    return int32_t(t - goal) >= 0;
}
sc_chat_ui postedChatState{SC_CHAT_UI_DISCONNECTED, 0};
void onChatState(sc_chat_ui_state state, uint32_t inputLevel = 0) {
    if (postedChatState.state == uint32_t(state) && postedChatState.input_level == inputLevel)
        return;
    postedChatState = {uint32_t(state), inputLevel};
    detail::write(SC_CHAT_UI, postedChatState);
}
Status shutdownChat(StackchanContext& ctx) {
    auto& audio = ctx.audio.speaker.runtime;
    phase = Phase::offline;
    onChatState(SC_CHAT_UI_DISCONNECTED);
    batchOffset = batchSize = 0;
    pcmStart = pcmBytes = callBytes = callIndex = silenceFrames = 0;
    waiting = false;
    toneHead = toneCount = 0;
    management.close(ctx.connectivity.http);
    if (socketOwned) {
        websocket::close();
        socketOwned = false;
    }
    if (audioOwned) {
        audio.abortPlayback();
        audio.release();
        audioOwned = false;
    }
    screen.stop(ctx);
    return registered ? ctx.ui.setDrawerButtonState("toggleChat", false) : Status::ok({});
}
bool urlValue(Text text) {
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
Status openSocket(Text id) {
#ifdef STACKCHAN_CHAT_AUDIOIO_FIXTURE
    return websocket::openWorker(STACKCHAN_CHAT_AUDIOIO_FIXTURE, {}, worker.flags());
#else
    static PreferenceBuffer<1536> token;
    auto secret = pref("apiKey", token);
    auto modelName = pref("modelID", model, "gpt-realtime-mini");
    web::Buffer<256> url;
    if (worker.service == Service::gemini) {
        url.append("wss://generativelanguage.googleapis.com/ws/"
                   "google.ai.generativelanguage.v1beta.GenerativeService.BidiGenerateContent?key=");
        if (!urlValue(secret)) {
            return Status::err(SC_INVALID);
        }
        url.append(secret);
    } else if (worker.providerAgent()) {
        bool hume = worker.service == Service::hume;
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
    } else if (worker.service == Service::deepgram)
        url.append("wss://agent.deepgram.com/v1/agent/converse");
    else {
        url.append("wss://api.openai.com/v1/realtime?model=");
        url.append(modelName);
    }
    static web::Buffer<SC_WS_WORKER_HEADER_LIMIT> headers;
    headers.clear();
    headers.append(worker.service == Service::elevenLabs   ? Text{"xi-api-key: "}
                   : worker.service == Service::hume       ? Text{"X-Hume-Api-Key: "}
                   : (worker.service == Service::deepgram) ? Text{"Authorization: Token "}
                                                           : Text{"Authorization: Bearer "});
    headers.append(secret);
    headers.append("\r\n");
    return secret.size && headers.good() && url.good()
               ? websocket::openWorker(url.text(),
                                       (worker.service == Service::gemini) ? Text{} : headers.text(),
                                       worker.flags())
               : Status::err(SC_INVALID);
#endif
}
Status begin(StackchanContext& ctx) {
    static PreferenceBuffer<256> specifier;
    auto name = pref("specifier", specifier, type.text());
    if (eq(name, "openAIRealtime"))
        worker.service = Service::openAI;
    else if (eq(name, "deepgramAgent"))
        worker.service = Service::deepgram;
    else if (eq(name, "googleGeminiLive"))
        worker.service = Service::gemini;
    else if (eq(name, "humeAIEVI"))
        worker.service = Service::hume;
    else if (eq(name, "elevenLabsAgent"))
        worker.service = Service::elevenLabs;
    else
        return Status::err(SC_UNAVAILABLE);
    auto& audio = ctx.audio.speaker.runtime;
    const uint32_t bufferBytes = worker.rateOut() > 24000u ? worker.rateOut() : 24000u;
    auto status = audio.acquire({2000, bufferBytes});
    if (status.isErr()) {
        ctx.ui.showBalloon("マイクを利用できません");
        return status;
    }
    audioOwned = true;
    status = audio.setVolume(.5f);
    if (status.isOk())
        status = audio.setInputEnabled(false);
    if (status.isOk()) {
        static PreferenceBuffer<128> selected;
        Text id{};
        if (worker.providerAgent()) {
            id = worker.service == Service::hume ? pref("configID", selected) : pref("agentID", selected);
            if (!id.size) {
                PreferenceBuffer<1> permission;
                auto fetched = Preference::get("chat", "replaceModdable", permission);
                if (fetched.isOk() && permission.header.kind == SC_PREF_BOOL && permission.header.number == 1)
                    management.start(worker.service == Service::hume);
                else
                    status = Status::err(SC_INVALID);
            }
        }
        if (status.isOk() && !management.active()) {
            status = openSocket(id);
            socketOwned = status.isOk();
        }
    }
    if (status.isOk()) {
        uint32_t t = now(ctx);
        deadline = t + 30000;
        phase = Phase::connecting;
        onChatState(SC_CHAT_UI_CONNECTING);
        status = screen.start(ctx, t);
        if (status.isOk())
            status = ctx.ui.setDrawerButtonState("toggleChat", true);
    }
    if (status.isErr())
        shutdownChat(ctx);
    return status;
}
Status tool(StackchanContext& ctx, Text message) {
    const auto item = JsonView::parse(message.data, message.size);
    auto decoded = [&](const char* key, auto& dst) {
        auto field = item.field(key);
        return dst.decode(Text{field.data(), uint32_t(field.size())});
    };
    if (!decoded((worker.service != Service::openAI) ? "id" : "call_id", callId) ||
        !decoded("name", callName) || (!worker.objectArgs() && !decoded("arguments", argJson)))
        return Status::err(SC_INVALID);
    if (eq(callName.text(), "playTone")) {
        if (toneCount == maxDeferredTones)
            return Status::err(SC_LIMIT);
        auto& tone = deferredTones[(toneHead + toneCount) % maxDeferredTones];
        tone.call.clear();
        tone.call.append(callId.text());
        if (!tone.call.good())
            return Status::err(SC_LIMIT);
        tone.due = now(ctx) + 3000;
        ++toneCount;
        return Status::ok({});
    }
    if (!eq(callName.text(), "set_emotion"))
        return Status::err(SC_UNAVAILABLE);
    auto args = argJson.text();
    auto emotion =
        (worker.objectArgs() ? item.field("args") : JsonView::parse(args.data, args.size)).field("emotion");
    constexpr const char* names[]{"neutral", "angry", "sad", "happy", "sleepy", "doubtful", "cold", "hot"};
    constexpr const char* upper[]{"NEUTRAL", "ANGRY", "SAD", "HAPPY", "SLEEPY", "DOUBTFUL", "COLD", "HOT"};
    result.clear();
    for (unsigned i = 0; i < 8; i++)
        if (emotion.identifierEqualsIgnoreCase(names[i])) {
            ctx.face.setEmotion(Emotion(i));
            result.append("Emotion set to ");
            unsigned n = 0;
            while (upper[i][n])
                ++n;
            result.append({upper[i], n});
            return worker.function(callId.text(), result.text());
        }
    result.append("Invalid emotion: ");
    web::Buffer<100> bad;
    if (bad.decode(Text{emotion.data(), uint32_t(emotion.size())}))
        result.append(bad.text());
    else
        result.append("undefined");
    return worker.function(callId.text(), result.text());
}
Status actionData(StackchanContext&, uint32_t, unsigned, unsigned);
Status handle(StackchanContext& ctx) {
    if (event.header.kind == SC_WS_CLOSED || event.header.kind == SC_WS_FAILED)
        return Status::err(SC_IO);
    if (event.header.kind == SC_WS_PCM ||
        ((worker.service == Service::deepgram) && event.header.kind == SC_WS_BINARY)) {
        if (event.header.length % 2)
            return Status::err(SC_INVALID);
        if (worker.objectArgs() && phase != Phase::speaker) {
            auto status = actionData(ctx, SC_CHAT_LISTEN, 0, 0);
            if (status.isErr())
                return status;
        }
        pcmStart = 0;
        pcmBytes = event.header.length;
        return Status::ok({});
    }
    if (event.header.kind == SC_WS_CONNECTED && (worker.service == Service::gemini)) {
        static web::Buffer<512> options;
        options.clear();
        options.append(pref("voiceID", voice, "marin"));
        options.byte(0);
        auto selection = pref("modelID", model, "gemini-2.5-flash-native-audio-preview-12-2025");
        worker.oldGemini = false;
        for (unsigned i = 0; i + 8 <= selection.size; ++i)
            if (eq({selection.data + i, 8}, "gemini-2")) {
                worker.oldGemini = true;
                break;
            }
        options.append(selection);
        if (!options.good())
            return Status::err(SC_LIMIT);
        return worker.encoded(SC_GEMINI_CONFIG, pref("instructions", instructions, defaultInstructions),
                              options.text());
    }
    bool stripped = event.header.kind == SC_WS_AUDIO_METADATA;
    if (!stripped && event.header.kind != SC_WS_TEXT)
        return Status::ok({});
    static_assert(sizeof(sc_ws_worker_event) == sizeof(sc_chat_event));
    if (worker.service == Service::hume)
        event.header.kind = SC_CHAT_HUME_PARSE;
    else if (worker.service == Service::elevenLabs)
        event.header.kind = SC_CHAT_ELEVEN_PARSE;
    else if (worker.service == Service::gemini)
        event.header.kind = SC_CHAT_GEMINI_PARSE;
    else if (worker.service == Service::deepgram)
        event.header.kind = SC_CHAT_DEEPGRAM_PARSE;
    if (stripped)
        event.header.kind |= SC_CHAT_STRIPPED_AUDIO;
    auto code = detail::call(SC_CHAT_OPENAI_EVENT, &event, sizeof(event.header) + event.header.length);
    if (code.isErr())
        return code;
    if (event.header.kind == SC_CHAT_BATCH) {
        batchOffset = 0;
        batchSize = event.header.length;
        return Status::ok({});
    }
    return actionData(ctx, event.header.kind, 0, event.header.length);
}
Status actionData(StackchanContext& ctx, uint32_t kind, unsigned offset, unsigned length) {
    auto& audio = ctx.audio.speaker.runtime;
    Text payload{reinterpret_cast<const char*>(event.bytes) + offset, length};
    switch (kind) {
    case SC_CHAT_REPLY:
        return websocket::send(payload);
    case SC_CHAT_CONFIGURE:
        if (worker.service == Service::hume)
            return worker.encoded(SC_HUME_CONFIG, pref("instructions", instructions, defaultInstructions));
        if (worker.service == Service::deepgram) {
            static PreferenceBuffer<256> provider, endpoint;
            auto providerName = pref("endpoint", endpoint, pref("providerID", provider, "anthropic"));
            static web::Buffer<512> choices;
            choices.clear();
            choices.append(pref("voiceID", voice, "marin"));
            choices.byte(0);
            choices.append(providerName);
            choices.byte(0);
            choices.append(pref("modelID", model, "claude-3-5-haiku-latest"));
            if (!choices.good())
                return Status::err(SC_LIMIT);
            return worker.encoded(SC_DEEPGRAM_CONFIG, pref("instructions", instructions, defaultInstructions),
                                  choices.text());
        }
        return worker.configure(pref("instructions", instructions, defaultInstructions),
                                pref("voiceID", voice, "marin"));
    case SC_CHAT_READY:
        phase = Phase::microphone;
        onChatState(SC_CHAT_UI_SPEAKING);
        screen.closeMouth(ctx);
        screen.transcript(ctx, {}, true);
        return audio.setInputEnabled(true);
    case SC_CHAT_LISTEN:
        if (phase == Phase::speaker)
            return Status::ok({});
        phase = Phase::speaker;
        onChatState(SC_CHAT_UI_LISTENING);
        keepAliveAt = now(ctx) + 5000;
        screen.transcript(ctx, {}, true);
        return audio.setInputEnabled(false);
    case SC_CHAT_TEXT:
        return screen.transcript(ctx, payload, true);
    case SC_CHAT_TEXT_FINAL:
        return screen.transcript(ctx, payload, false);
    case SC_CHAT_PCM:
        pcmStart = offset;
        pcmBytes = payload.size;
        return Status::ok({});
    case SC_CHAT_SPEAK:
        if (phase == Phase::speaker) {
            waiting = true;
            silence.sampleRate = worker.rateOut();
            silenceFrames = silence.sampleRate / 4;
        }
        return Status::ok({});
    case SC_CHAT_CALL_LIST:
        callIndex = 0;
        callBytes = payload.size;
        return Status::ok({});
    case SC_CHAT_CALL:
        return tool(ctx, payload);
    case SC_CHAT_FAILED:
        return Status::err(SC_IO);
    default:
        return Status::ok({});
    }
}
Status advance(StackchanContext& ctx, uint32_t t) {
    if ((worker.service == Service::deepgram) && phase == Phase::speaker && due(t, keepAliveAt)) {
        keepAliveAt = t + 5000;
        auto status = websocket::send(R"({"type":"KeepAlive"})");
        if (status.isErr())
            return status;
    }
    if (phase == Phase::connecting && due(t, deadline))
        return Status::err(SC_IO);
    if (management.active()) {
        static PreferenceBuffer<1536> token;
        static PreferenceBuffer<256> provider, endpoint;
        bool hume = worker.service == Service::hume;
        static web::Buffer<768> options;
        options.clear();
        options.append(pref("voiceID", voice, "marin"));
        options.byte(0);
        options.append(pref("endpoint", endpoint, pref("providerID", provider, "ANTHROPIC")));
        options.byte(0);
        options.append(hume ? pref("modelID", model, "claude-haiku-4-5-20251001")
                            : pref("modelID", model, "claude-haiku-4-5"));
        if (!options.good())
            return Status::err(SC_LIMIT);
        auto status =
            management.advance(worker, ctx.connectivity.http, pref("apiKey", token),
                               pref("instructions", instructions, defaultInstructions), options.text());
        if (status.isErr() || management.active())
            return status;
        status = openSocket(management.id());
        socketOwned = status.isOk();
        return status;
    }
    if (toneCount && due(t, deferredTones[toneHead].due)) {
        auto status = worker.function(deferredTones[toneHead].call.text(), "playTone finished", true);
        toneHead = (toneHead + 1) % maxDeferredTones;
        --toneCount;
        if (status.isErr())
            return status;
    }
    if (waiting) {
        if (silenceFrames) {
            auto limit = silence.sampleRate * submitMilliseconds / 1000;
            auto n = silenceFrames > limit ? limit : silenceFrames;
            silenceFrames -= n;
            screen.outputLevel(0);
            return ctx.audio.speaker.write(silence, n);
        }
        auto& audio = ctx.audio.speaker.runtime;
        auto status = audio.drainPlayback();
        if (status.isErr())
            return status;
        waiting = false;
        screen.transcript(ctx, {}, true);
        phase = Phase::microphone;
        onChatState(SC_CHAT_UI_SPEAKING);
        screen.closeMouth(ctx);
        return audio.setInputEnabled(true);
    }
    if (callBytes) {
        auto array = JsonView::parse(reinterpret_cast<const char*>(event.bytes), callBytes);
        auto item = array.at(callIndex++);
        if (!item.valid()) {
            callBytes = 0;
            return Status::ok({});
        }
        return tool(ctx, {item.data(), uint32_t(item.size())});
    }
    if (!pcmBytes && batchOffset < batchSize) {
        if (batchSize - batchOffset < 3)
            return Status::err(SC_INVALID);
        const auto* record = event.bytes + batchOffset;
        unsigned length = record[1] | (unsigned(record[2]) << 8);
        unsigned offset = batchOffset + 3;
        if (length > batchSize - offset)
            return Status::err(SC_INVALID);
        batchOffset = offset + length;
        return actionData(ctx, record[0], offset, length);
    }
    if (!pcmBytes) {
        auto status = event.next();
        if (status.isErr())
            return status;
        if (event.header.kind != SC_WS_IDLE)
            return handle(ctx);
    }
    if (pcmBytes) {
        const unsigned limit = worker.rateOut() * submitMilliseconds / 1000 * 2;
        unsigned n = pcmBytes > limit ? limit : pcmBytes;
        auto* packed = reinterpret_cast<uint8_t*>(&event) + sizeof(event.header) + pcmStart - sizeof(sc_pcm);
        auto status = ctx.audio.speaker.writePacked(worker.rateOut(), packed, n + sizeof(sc_pcm));
        if (status.isOk()) {
            pcmStart += n;
            pcmBytes -= n;
            const auto level = stackchan_call(SC_CHAT_PCM_LEVEL, packed + sizeof(sc_pcm), n);
            if (level >= 0)
                screen.outputLevel(static_cast<unsigned>(level));
            else {
                auto stats = ctx.audio.speaker.runtime.playbackStats();
                if (stats.isOk())
                    screen.outputLevel(stats.value().output_level_q15);
            }
        }
        return status;
    }
    if (phase == Phase::microphone) {
        capture.sampleRate = worker.rateIn();
        auto status = ctx.audio.microphone.read(capture);
        if (status.isErr())
            return status;
        unsigned sum = 0;
        for (int sample : capture.samples)
            sum += unsigned(sample < 0 ? -sample : sample);
        onChatState(SC_CHAT_UI_SPEAKING, (sum + 160) / 320);
        return worker.mic(capture.samples, 320);
    }
    return Status::ok({});
}
float between(float lo, float hi) {
    randomState = randomState * 1664525 + 1013904223;
    return lo + (hi - lo) * float(randomState >> 8) / 16777216.f;
}
Status tick(StackchanContext& ctx) {
    uint32_t t = now(ctx);
    if (due(t, nextLook)) {
        nextLook = t + 5000;
        if (following)
            ctx.motion.lookAt({between(.4f, 1), between(-.4f, .4f), between(-.02f, .2f)});
        else
            ctx.motion.lookAway();
    }
    if (phase != Phase::offline) {
        auto status = advance(ctx, t);
        if (status.isErr())
            shutdownChat(ctx);
        else
            screen.tick(ctx, t);
    }
    return ctx.lifecycle.schedule(phase == Phase::offline ? 100 : 1);
}
Status action(StackchanContext& ctx, uint16_t id) {
    if (id == 1) {
        if (phase != Phase::offline)
            return shutdownChat(ctx);
        begin(ctx);
        return Status::ok({});
    }
    if (id == 2) {
        following = !following;
        ctx.ui.setDrawerButtonState("toggleLookAround", following);
        if (!following)
            ctx.motion.lookAway();
    }
    return Status::ok({});
}
Status close(StackchanContext& ctx) {
    ctx.lifecycle.cancelTimer();
    shutdownChat(ctx);
    if (registered >= 2)
        ctx.ui.removeDrawerButton("toggleLookAround");
    if (registered >= 1)
        ctx.ui.removeDrawerButton("toggleChat");
    registered = 0;
    following = false;
    return Status::ok({});
}
Status start(StackchanContext& ctx) {
    auto config = pref("type", type);
    if (!config.size)
        return Status::ok({});
    DrawerItem items[]{{{1, "toggleChat", "Chat", {}}, SC_DRAWER_TOGGLE, false, 0, {}},
                       {{2, "toggleLookAround", "Look", {}}, SC_DRAWER_TOGGLE, false, 0, {}}};
    for (auto& it : items) {
        auto r = ctx.ui.addDrawerItem(it);
        if (r.isErr()) {
            close(ctx);
            return r;
        }
        ++registered;
    }
    nextLook = now(ctx) + 5000;
    auto status = ctx.lifecycle.schedule(100);
    if (status.isErr())
        close(ctx);
    return status;
}
constexpr Mod mod{.onContextCreated = start, .onClose = close, .onDrawerAction = action, .onTimer = tick};
} // namespace
STACKCHAN_MOD(mod)
