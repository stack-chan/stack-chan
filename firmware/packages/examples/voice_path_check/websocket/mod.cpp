#include "../../chat_audioio/agent_management.hpp"
#include "../controller.hpp"
#include "stackchan/json_view.hpp"

namespace {
using namespace stackchan;
using namespace chat_audioio;
constexpr Text prompt{"Reply in one short sentence. This is an audio path test."};

class Route {
    enum class Phase : uint8_t { opening, connecting, recording, playing };
    inline static Phase phase{};
    inline static ConversationWorker worker;
    inline static websocket::WorkerEvent<SC_WS_MESSAGE_LIMIT> event;
    inline static AgentManagement management{event};
    inline static voice::MonoPcm<320> capture;
    static constexpr unsigned submitMilliseconds = 80;
    inline static voice::MonoPcm<48000 * submitMilliseconds / 1000> silence;
    inline static unsigned silenceFrames{};
    inline static bool audioOwned{}, socketOwned{}, draining{};
    inline static unsigned batchOffset{}, batchSize{}, audioOffset{}, audioBytes{};
    inline static uint32_t keepAlive{};
    inline static uint64_t connectDeadline{};
    inline static unsigned callIndex{}, callBytes{};

    static Status socket(Text id) {
#ifdef STACKCHAN_CHAT_AUDIOIO_FIXTURE
        auto opened = websocket::openWorker(STACKCHAN_CHAT_AUDIOIO_FIXTURE, {}, worker.flags());
#else
        auto opened = worker.open(Text{chat_settings::key}, Text{chat_settings::model}, id);
#endif
        socketOwned = opened.isOk();
        return opened;
    }
    static Status configure() {
        web::Buffer<640> options(web::ReserveBuffer{});
        auto service = worker.service;
        if (service == Service::hume)
            return worker.encoded(SC_HUME_CONFIG, prompt);
        if (service != Service::gemini && service != Service::deepgram)
            return worker.configure(prompt, Text{chat_settings::voice});
        options.append(Text{chat_settings::voice});
        options.byte(0);
        if (service == Service::deepgram) {
            options.append(Text{chat_settings::provider});
            options.byte(0);
        }
        options.append(Text{chat_settings::model});
        return options.good()
                   ? worker.encoded(service == Service::gemini ? SC_GEMINI_CONFIG : SC_DEEPGRAM_CONFIG,
                                    prompt, options.text())
                   : Status::err(SC_LIMIT);
    }
    static Status rejectCall(JsonView item) {
        web::Buffer<256> id(web::ReserveBuffer{}), name(web::ReserveBuffer{});
        auto rawId = item.field(worker.service == Service::openAI ? "call_id" : "id");
        auto rawName = item.field("name");
        if (!id.decode(Text{rawId.data(), uint32_t(rawId.size())}) ||
            !name.decode(Text{rawName.data(), uint32_t(rawName.size())}))
            return Status::err(SC_INVALID);
        const unsigned kind = worker.service == Service::openAI       ? SC_CHAT_TOOL
                              : worker.service == Service::gemini     ? SC_GEMINI_TOOL
                              : worker.service == Service::hume       ? SC_HUME_TOOL
                              : worker.service == Service::elevenLabs ? SC_ELEVEN_TOOL
                                                                      : SC_DEEPGRAM_EMOTION;
        return worker.encoded(kind | SC_CHAT_TOOL_FAILED, id.text(), name.text());
    }
    static Status action(StackchanContext& ctx, unsigned kind, unsigned offset, unsigned length) {
        auto& audio = ctx.audio.speaker.runtime;
        switch (kind) {
        case SC_CHAT_CONFIGURE:
            return configure();
        case SC_CHAT_READY:
            if (phase != Phase::connecting)
                return Status::ok({});
            phase = Phase::recording;
            ctx.ui.showBalloon("Audio test: ready: speak");
            return audio.setInputEnabled(true);
        case SC_CHAT_PCM:
            if (length % 2)
                return Status::err(SC_INVALID);
            audioOffset = offset;
            audioBytes = length;
            [[fallthrough]];
        case SC_CHAT_LISTEN:
            if (phase == Phase::playing)
                return Status::ok({});
            phase = Phase::playing;
            return audio.setInputEnabled(false);
        case SC_CHAT_SPEAK:
            draining = phase == Phase::playing;
            silenceFrames = draining ? worker.rateOut() / 4 : 0;
            return Status::ok({});
        case SC_CHAT_REPLY:
            return websocket::send({reinterpret_cast<const char*>(event.bytes + offset), length});
        case SC_CHAT_CALL:
            return rejectCall(JsonView::parse(reinterpret_cast<const char*>(event.bytes + offset), length));
        case SC_CHAT_CALL_LIST:
            callIndex = 0;
            callBytes = length;
            return Status::ok({});
        case SC_CHAT_FAILED:
            return Status::err(SC_IO);
        default:
            return Status::ok({});
        }
    }

  public:
    static uint32_t delay() { return 1; }
    static Status record(StackchanContext&) { return Status::ok({}); }
    static Status open(StackchanContext& ctx) {
        if (audioOwned || socketOwned) {
            auto retry = close(ctx);
            if (retry.isErr())
                return retry;
        }
        worker.service = STACKCHAN_CHAT_SERVICE;
        worker.advertiseRobotTools = false;
        const auto model = Text{chat_settings::model};
        worker.oldGemini = false;
        for (unsigned i = 0; i + 8 <= model.size; ++i)
            if (!__builtin_memcmp(model.data + i, "gemini-2", 8))
                worker.oldGemini = true;
        auto& audio = ctx.audio.speaker.runtime;
        auto stamp = audio.timing();
        if (stamp.isErr())
            return Status::err(stamp.error());
        connectDeadline = stamp.value().now_us + 30000000;
        auto status = audio.acquire(voice_path::mediaBudget);
        if (status.isErr())
            return status;
        audioOwned = true;
        status = audio.setVolume(voice_path::volume);
        if (status.isOk())
            status = audio.setInputEnabled(false);
        if (status.isErr())
            return status;
        phase = Phase::opening;
        return Status::ok({});
    }
    static Status close(StackchanContext& ctx) {
        management.close(ctx.connectivity.http);
        auto status = socketOwned ? websocket::close() : Status::ok({});
        socketOwned = status.isErr();
        if (audioOwned) {
            auto& audio = ctx.audio.speaker.runtime;
            auto aborted = audio.abortPlayback();
            if (status.isOk())
                status = aborted;
            audioOwned = false;
        }
        batchOffset = batchSize = audioOffset = audioBytes = keepAlive = callIndex = callBytes = 0;
        draining = false;
        silenceFrames = 0;
        return status;
    }
    static Status tick(StackchanContext& ctx) {
        if (phase == Phase::opening || phase == Phase::connecting) {
            auto stamp = ctx.audio.speaker.runtime.timing();
            if (stamp.isErr() || stamp.value().now_us >= connectDeadline)
                return Status::err(SC_IO);
        }
        if (phase == Phase::opening) {
            phase = Phase::connecting;
            if (worker.providerAgent() && !Text{chat_settings::id}.size)
                management.start(worker.service == Service::hume);
            else
                return socket(Text{chat_settings::id});
        }
        if (management.active()) {
            web::Buffer<640> options(web::ReserveBuffer{});
            options.append(Text{chat_settings::voice});
            options.byte(0);
            options.append(Text{chat_settings::provider});
            options.byte(0);
            options.append(Text{chat_settings::model});
            if (!options.good())
                return Status::err(SC_LIMIT);
            auto result = management.advance(worker, ctx.connectivity.http, Text{chat_settings::key}, prompt,
                                             options.text());
            return result.isErr() || management.active() ? result : socket(management.id());
        }
        if (audioBytes) {
            const unsigned max = worker.rateOut() * submitMilliseconds / 1000 * 2;
            const auto bytes = audioBytes > max ? max : audioBytes;
            auto* packet =
                reinterpret_cast<uint8_t*>(&event) + sizeof(event.header) + audioOffset - sizeof(sc_pcm);
            auto status = ctx.audio.speaker.writePacked(worker.rateOut(), packet, bytes + sizeof(sc_pcm));
            audioOffset += bytes;
            audioBytes -= bytes;
            return status;
        }
        if (draining) {
            if (silenceFrames) {
                const auto limit = worker.rateOut() * submitMilliseconds / 1000;
                const auto frames = silenceFrames > limit ? limit : silenceFrames;
                silenceFrames -= frames;
                silence.sampleRate = worker.rateOut();
                return ctx.audio.speaker.write(silence, frames);
            }
            auto& audio = ctx.audio.speaker.runtime;
            auto status = audio.drainPlayback();
            if (status.isErr())
                return status;
            draining = false;
            phase = Phase::recording;
            ctx.ui.showBalloon("Audio test: turn completed");
            return audio.setInputEnabled(true);
        }
        if (batchOffset < batchSize) {
            if (batchSize - batchOffset < 3)
                return Status::err(SC_INVALID);
            const auto* record = event.bytes + batchOffset;
            unsigned length = record[1] | unsigned(record[2]) << 8;
            unsigned offset = batchOffset + 3;
            if (length > batchSize - offset)
                return Status::err(SC_INVALID);
            batchOffset = offset + length;
            return action(ctx, record[0], offset, length);
        }
        if (callBytes) {
            auto item =
                JsonView::parse(reinterpret_cast<const char*>(event.bytes), callBytes).at(callIndex++);
            if (item.valid())
                return rejectCall(item);
            callBytes = 0;
        }
        auto status = event.next();
        if (status.isErr())
            return status;
        switch (event.header.kind) {
        case SC_WS_IDLE:
            break;
        case SC_WS_CONNECTED:
            return worker.service == Service::gemini ? configure() : Status::ok({});
        case SC_WS_PCM:
            return action(ctx, SC_CHAT_PCM, 0, event.header.length);
        case SC_WS_BINARY:
            return worker.service == Service::deepgram ? action(ctx, SC_CHAT_PCM, 0, event.header.length)
                                                       : Status::ok({});
        case SC_WS_AUDIO_METADATA:
        case SC_WS_TEXT:
            status = worker.parse(event);
            if (status.isErr())
                return status;
            if (event.header.kind != SC_CHAT_BATCH)
                return action(ctx, event.header.kind, 0, event.header.length);
            batchOffset = 0;
            batchSize = event.header.length;
            return Status::ok({});
        default:
            return Status::err(SC_IO);
        }
        if (phase == Phase::recording) {
            capture.sampleRate = worker.rateIn();
            auto read = ctx.audio.microphone.read(capture);
            return read.isErr() ? read : worker.mic(capture.samples, 320);
        }
        if (phase == Phase::playing && worker.service == Service::deepgram) {
            auto stamp = ctx.audio.speaker.runtime.timing();
            if (stamp.isErr())
                return Status::err(stamp.error());
            uint32_t ms = stamp.value().now_us / 1000;
            if (int32_t(ms - keepAlive) >= 0) {
                keepAlive = ms + 5000;
                return websocket::send(R"({"type":"KeepAlive"})");
            }
        }
        return Status::ok({});
    }
};
} // namespace
STACKCHAN_MOD(voice_path::Controller<Route>::definition)
