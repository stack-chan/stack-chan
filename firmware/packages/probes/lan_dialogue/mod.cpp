#include "../../examples/stackchan_jump/jump.hpp"
#include "providers.hpp"
#include "stackchan/windows_tts.hpp"
#ifdef __wasm__
inline void *operator new(size_t, void *address) noexcept { return address; }
#else
#include <new>
#endif

namespace {
using namespace dialogue;
static_assert(__builtin_strncmp(STACKCHAN_PCM_ORIGIN, "https://", 8) == 0);
Transport transport;
int16_t recording[16000 * 8];
LanStt stt(transport, recording);
LanAgent agent(transport);
WindowsTts tts(STACKCHAN_PCM_ORIGIN "/synthesize");
CascadedConversation backend(stt, agent, tts);
using Pipeline = ConversationPipeline<CascadedConversation>;
alignas(Pipeline) uint8_t pipelineStorage[sizeof(Pipeline)];
Pipeline *pipeline;
ConversationSubmission pending;

struct History {
    struct Pair {
        Buffer<1536> user, reply;
    };
    Pair pairs[3]{};
    uint32_t used{}, next{};
    InputContent input[3]{};
    OutputContent output[3]{};
    InputItem items[6]{InputMessage{}, InputMessage{}, InputMessage{},
                       InputMessage{}, InputMessage{}, InputMessage{}};
    void add(Text user, Text reply) {
        auto &pair = pairs[next];
        pair.user.assign(user);
        pair.reply.assign(reply);
        next = (next + 1) % 3;
        if (used < 3)
            ++used;
    }
    View<InputItem> view() {
        for (uint32_t i = 0; i < used; ++i) {
            auto &pair = pairs[(next + 3 - used + i) % 3];
            input[i] = {InputContent::Type::text, pair.user.view()};
            output[i] = {OutputContent::Type::outputText, pair.reply.view()};
            items[2 * i] = InputItem(InputMessage{Role::user, {&input[i], 1}});
            items[2 * i + 1] =
                InputItem(OutputMessage{{}, stackchan::voice::Phase::finalAnswer, {&output[i], 1}});
        }
        return {items, used * 2};
    }
} history;

enum class Step {
    idle,
    start,
    capture,
    openSpeech,
    preRoll,
    firstSpeechBlock,
    upload,
    recognizeRequest,
    recognizeRead,
    recognize,
    think,
    modelEncode,
    modelOpen,
    modelRead,
    modelResult,
    ttsOpen,
    ttsWrite,
    synthesize,
    play,
    drain,
    report
};
Step step = Step::idle;
constexpr uint32_t rate = 16000, frames = 1280;
MonoPcm<frames> mic[2];
MonoPcm<1600> pcm{rate, {}};
Buffer<1536> userText;
uint32_t currentMic, quiet, heard, idleSamples, noise, turns, played, voicePeak, blocks;
uint64_t lastVoiced, vadEnded, sttEnded, agentEnded, ttsOpened;
uint64_t firstMicEnd, lastMicEnd, maxMicGap;
uint32_t timedBlocks;
bool speaking, hasPrevious, frameWindow, calibrated;
uint32_t consecutiveFailures;
Step afterReport = Step::idle;
Status flushThen(StackchanContext &, Step);
sc_frame_window window{};
sc_audio_stats stats{};
sc_voice_timing timing{};
sc_status outcome;

Buffer<128> receipt;

Status next(StackchanContext &ctx, Step stage, uint32_t delay = 1) {
    step = stage;
    return ctx.lifecycle.schedule(delay);
}
Status teardown(CloseOptions::Mode mode) {
    agent.closeResponse();
    if (!pipeline)
        return Status::ok({});
    auto closed = pipeline->close({mode});
    pipeline->~Pipeline();
    pipeline = nullptr;
    return closed.isOk() ? Status::ok({}) : Status::err(closed.error());
}
uint64_t now(StackchanContext &ctx) {
    auto t = ctx.audio.speaker.runtime.timing();
    return t.isOk() ? t.value().now_us : 0;
}
Status start(StackchanContext &ctx) {
    userText.clear();
    lastVoiced = vadEnded = sttEnded = agentEnded = ttsOpened = 0;
    played = heard = quiet = idleSamples = currentMic = blocks = voicePeak = 0;
    firstMicEnd = lastMicEnd = maxMicGap = timedBlocks = 0;
    if (!calibrated)
        noise = 45;
    speaking = hasPrevious = frameWindow = false;
    window = {};
    stats = {};
    timing = {};
    outcome = SC_OK;
    pipeline = new (pipelineStorage) Pipeline(Pipeline::create(
        {ctx.audio.microphone, ctx.audio.speaker, backend, {750, 24000}, false, history.view(), {}}));
    auto volume = pipeline->setVolume(.75f);
    if (volume.isErr())
        return volume;
    auto begun = pipeline->start();
    if (begun.isErr())
        return begun;
    return next(ctx, Step::capture);
}
struct Activity {
    uint32_t last{}, level{}, voiced{};
};
Activity detect(const int16_t *block) {
    Activity result;
    for (uint32_t start = 0; start < frames; start += 160) {
        int32_t sum = 0;
        for (uint32_t i = 0; i < 160; i += 8)
            sum += block[start + i];
        int32_t mean = sum / 20;
        uint32_t absSum = 0;
        for (uint32_t i = 0; i < 160; i += 8) {
            auto delta = block[start + i] - mean;
            absSum += delta < 0 ? -delta : delta;
        }
        uint32_t level = absSum / 20;
        if (level > result.level)
            result.level = level;
        if (level > noise * 2 + 45 && level > 95) {
            result.last = start + 160;
            result.voiced += 160;
        }
    }
    if (!result.last && !speaking)
        noise = (noise * 15 + result.level) / 16;
    return result;
}
Status capture(StackchanContext &ctx) {
    auto &block = mic[currentMic];
    block.sampleRate = rate;
    auto read = ctx.audio.microphone.read(block);
    if (read.isErr())
        return read;
    auto t = ctx.audio.microphone.runtime.timing();
    if (t.isErr())
        return Status::err(t.error());
    auto activity = detect(block.samples);
    ++blocks;
    const uint64_t micEnd = t.value().last_input_us;
    if (micEnd && micEnd > lastMicEnd) {
        if (!firstMicEnd)
            firstMicEnd = micEnd;
        if (lastMicEnd && micEnd - lastMicEnd > maxMicGap)
            maxMicGap = micEnd - lastMicEnd;
        lastMicEnd = micEnd;
        ++timedBlocks;
    }
    if (!calibrated && blocks <= 3) {
        const uint32_t ambient = activity.level > 180 ? 180 : activity.level;
        noise = (noise * 3 + ambient) / 4;
        currentMic = 1 - currentMic;
        hasPrevious = calibrated = blocks == 3;
        return next(ctx, Step::capture);
    }
    if (activity.level > voicePeak)
        voicePeak = activity.level;
    if (activity.last) {
        uint64_t tailUs = (frames - activity.last) * 1000000ull / rate;
        lastVoiced = micEnd > tailUs ? micEnd - tailUs : 0;
        quiet = frames - activity.last;
    } else
        quiet += frames;
    if (!speaking && activity.last) {
        heard = activity.voiced;
        return next(ctx, Step::openSpeech);
    }
    if (speaking) {
        auto appended = backend.appendSpeech({block.samples, frames});
        if (appended.isErr())
            return appended;
        heard += activity.voiced;
        if (quiet >= rate * 4 / 10 || stt.captured() + frames > rate * 8) {
            if (heard < rate / 10) {
                backend.discardSpeech();
                heard = quiet = 0;
                lastVoiced = 0;
                speaking = false;
                currentMic = 1 - currentMic;
                hasPrevious = true;
                return next(ctx, Step::capture);
            }
            vadEnded = t.value().now_us;
            auto muted = pipeline->setMicrophoneMuted(true);
            if (muted.isErr())
                return muted;
            auto finished = backend.finishInput();
            return finished.isErr() ? finished : flushThen(ctx, Step::upload);
        }
    } else if ((idleSamples += frames) >= rate * 30) {
        teardown(CloseOptions::Mode::abort);
        ctx.face.setEmotion(Emotion::neutral);
        return flushThen(ctx, Step::idle);
    }
    currentMic = 1 - currentMic;
    hasPrevious = true;
    return next(ctx, Step::capture);
}
struct TurnReport {
    uint64_t lastVoice, vadEnd, sttEnd, modelEnd, ttsOpen, outputStart;
    uint64_t firstFrame, lastFrame, maxFrameGap, windowTime;
    uint32_t turn, ok, captured, voicedBlocks, peak, submitted, output, outputRate;
    uint32_t underruns, maxAudioGap, outputPeak, replyFrames, windowFrames, pcmBytes;
    uint64_t captureSpan, captureMaxGap;
    uint32_t captureBlocks, blockFrames;
};
static_assert(sizeof(TurnReport) == 160);
TurnReport pendingReports[2]{};
uint32_t firstReport{}, reportCount{};
void saveReport() {
    const TurnReport row{lastVoiced,
                         vadEnded,
                         sttEnded,
                         agentEnded,
                         ttsOpened,
                         timing.first_output_us,
                         timing.reply_first_frame_us,
                         timing.reply_last_frame_us,
                         timing.reply_max_frame_gap_us,
                         window.elapsed_us,
                         turns + 1,
                         outcome == SC_OK,
                         stt.captured(),
                         heard / frames,
                         voicePeak,
                         stats.submitted_frames,
                         stats.output_frames,
                         stats.output_sample_rate,
                         stats.underruns,
                         stats.longest_gap_us,
                         stats.peak_level_q15,
                         timing.reply_frames,
                         window.frames,
                         played * 2,
                         lastMicEnd - firstMicEnd,
                         maxMicGap,
                         timedBlocks,
                         frames};
    if (reportCount < 2) {
        pendingReports[(firstReport + reportCount) % 2] = row;
        ++reportCount;
    }
}
Status flushThen(StackchanContext &ctx, Step following) {
    afterReport = following;
    if (reportCount)
        return next(ctx, Step::report);
    if (following == Step::idle) {
        step = Step::idle;
        return Status::ok({});
    }
    return next(ctx, following);
}
Status report(StackchanContext &ctx) {
    auto &row = pendingReports[firstReport];
    transport.post(STACKCHAN_PCM_ORIGIN "/dialogue-report", "application/octet-stream",
                   {reinterpret_cast<const uint8_t *>(&row), sizeof(row)}, receipt);
    firstReport = (firstReport + 1) % 2;
    --reportCount;
    return flushThen(ctx, afterReport);
}
Status run(StackchanContext &ctx) {
    switch (step) {
    case Step::idle:
        return Status::ok({});
    case Step::start:
        return start(ctx);
    case Step::capture:
        return capture(ctx);
    case Step::openSpeech: {
        auto status = backend.beginSpeech("mic", {rate, 1});
        if (status.isErr()) return status;
        speaking = true;
        return next(ctx, hasPrevious ? Step::preRoll : Step::firstSpeechBlock);
    }
    case Step::preRoll: {
        auto status = backend.appendSpeech({mic[1-currentMic].samples, frames});
        return status.isErr() ? status : next(ctx, Step::firstSpeechBlock);
    }
    case Step::firstSpeechBlock: {
        auto status = backend.appendSpeech({mic[currentMic].samples, frames});
        if (status.isErr()) return status;
        currentMic = 1-currentMic;
        hasPrevious = true;
        return next(ctx, Step::capture);
    }
    case Step::upload: {
        auto ready = stt.prepareFinal();
        if (ready.isErr())
            return Status::err(ready.error());
        return next(ctx, ready.value() ? Step::recognizeRequest : Step::upload);
    }
    case Step::recognizeRequest: {
        auto opened = stt.startRequest();
        return opened.isOk() ? next(ctx, Step::recognizeRead) : opened;
    }
    case Step::recognizeRead: {
        auto complete = stt.pollResponse();
        if (complete.isErr())
            return Status::err(complete.error());
        return next(ctx, complete.value() ? Step::recognize : Step::recognizeRead);
    }
    case Step::recognize: {
        auto text = backend.endSpeech();
        sttEnded = now(ctx);
        if (text.isErr() || !userText.assign(text.value()))
            return Status::err(SC_IO);
        return next(ctx, Step::think);
    }
    case Step::think: {
        InputContent content{InputContent::Type::text, userText.view()};
        auto turn = pipeline->submit({Role::user, {&content, 1}});
        if (turn.isErr())
            return Status::err(turn.error());
        pending = turn.value();
        return next(ctx, Step::modelEncode);
    }
    case Step::modelEncode: {
        auto status = agent.encode(backend.prepareAgent());
        return status.isErr() ? status : next(ctx, Step::modelOpen);
    }
    case Step::modelOpen: {
        auto status = agent.startRequest();
        return status.isErr() ? status : next(ctx, Step::modelRead);
    }
    case Step::modelRead: {
        auto done = agent.pollResponse();
        if (done.isErr())
            return Status::err(done.error());
        return next(ctx, done.value() ? Step::modelResult : Step::modelRead);
    }
    case Step::modelResult: {
        auto status = backend.collectAgent(pending.id);
        agentEnded = now(ctx);
        return status.isErr() ? status : next(ctx, Step::ttsOpen);
    }
    case Step::ttsOpen: {
        auto status = backend.openReply("default", {rate, 1});
        return status.isErr() ? status : next(ctx, Step::ttsWrite);
    }
    case Step::ttsWrite: {
        auto status = backend.writeReply();
        return status.isErr() ? status : next(ctx, Step::synthesize);
    }
    case Step::synthesize: {
        auto started = backend.sealReply();
        ttsOpened = now(ctx);
        if (started.isErr())
            return started;
        auto measure = ctx.ui.beginFrameWindow();
        if (measure.isErr())
            return measure;
        frameWindow = true;
        return next(ctx, Step::play);
    }
    case Step::play: {
        for (unsigned i = 0; i < 2; ++i) {
            auto n = backend.readReply(pcm.samples, sizeof(pcm.samples) / 2);
            if (n.isErr())
                return Status::err(n.error());
            if (!n.value())
                return next(ctx, Step::drain);
            if (played > 120 * rate - n.value())
                return Status::err(SC_LIMIT);
            auto write = ctx.audio.speaker.write(pcm, n.value());
            if (write.isErr())
                return write;
            played += n.value();
        }
        return next(ctx, Step::play);
    }
    case Step::drain: {
        auto drained = teardown(CloseOptions::Mode::drain);
        if (drained.isErr())
            return drained;
        backend.confirmPlayback(pending.id);
        if (pending.done().isErr())
            return Status::err(SC_IO);
        auto frame = ctx.ui.endFrameWindow();
        frameWindow = false;
        auto out = ctx.audio.speaker.runtime.playbackStats();
        auto clock = ctx.audio.speaker.runtime.timing();
        if (frame.isErr() || out.isErr() || clock.isErr())
            return Status::err(SC_IO);
        window = frame.value();
        stats = out.value();
        timing = clock.value();
        history.add(userText.view(), backend.reply());
        saveReport();
        ++turns;
        consecutiveFailures = 0;
        return next(ctx, Step::start);
    }
    case Step::report:
        return report(ctx);
    }
    return Status::err(SC_INVALID);
}
Status tick(StackchanContext &ctx) {
    auto status = run(ctx);
    if (status.isOk())
        return status;
    outcome = status.error();
    teardown(CloseOptions::Mode::abort);
    if (frameWindow) {
        ctx.ui.endFrameWindow();
        frameWindow = false;
    }
    const bool providerFailure = step == Step::upload || step == Step::recognizeRequest ||
                                 step == Step::recognizeRead || step == Step::recognize ||
                                 step == Step::modelOpen || step == Step::modelRead ||
                                 step == Step::modelResult || step == Step::synthesize || step == Step::play;
    saveReport();
    if (providerFailure && ++consecutiveFailures < 3)
        return next(ctx, Step::start);
    ctx.face.setEmotion(Emotion::sad);
    return flushThen(ctx, Step::idle);
}
Status wake(StackchanContext &ctx) {
    if (step != Step::idle)
        return Status::ok({});
    consecutiveFailures = 0;
    calibrated = false;
    auto net = ctx.connectivity.wait(20000);
    if (net.isErr() || net.value() != NetworkState::connected)
        return ctx.face.setEmotion(Emotion::sad);
    auto hand = ctx.ui.setHandAnimation("clap");
    return hand.isErr() ? hand : next(ctx, Step::start, 100);
}
constexpr uint16_t infoApp = 1, startConversation = 1;

Status showConversationInfo(StackchanContext &ctx, uint16_t handle) {
    if (handle != infoApp)
        return Status::err(SC_INVALID);
    MiniAppView view{infoApp, "会話回数: ", {}};
    char digits[10];
    unsigned count = 0;
    uint32_t value = turns;
    do {
        digits[count++] = static_cast<char>('0' + value % 10);
        value /= 10;
    } while (value);
    auto offset = sizeof("会話回数: ") - 1;
    while (count)
        view.text[offset++] = digits[--count];
    return ctx.ui.miniApps.setView(view);
}

Status contextCreated(StackchanContext &ctx) {
    auto registered = ctx.ui.miniApps.registerApp({infoApp, "conversation-info", "会話情報", 1, 0});
    if (registered.isErr())
        return registered.error() == SC_UNAVAILABLE ? wake(ctx) : registered;
    auto game = jump::setup(ctx);
    if (game.isErr())
        return game;
    auto button = ctx.ui.addDrawerButton({startConversation, "start-conversation", "会話を開始", ""});
    return button.isErr() ? button : wake(ctx);
}

Status drawerAction(StackchanContext &ctx, uint16_t action) {
    return action == startConversation ? wake(ctx) : Status::err(SC_INVALID);
}

Status close(StackchanContext &ctx) {
    if (frameWindow) {
        ctx.ui.endFrameWindow();
        frameWindow = false;
    }
    step = Step::idle;
    teardown(CloseOptions::Mode::abort);
    return ctx.lifecycle.cancelTimer();
}
bool resumeConversation = false;

Status openApp(StackchanContext &ctx, uint16_t handle) {
    if (handle != jump::handle)
        return showConversationInfo(ctx, handle);
    resumeConversation = step != Step::idle;
    if (resumeConversation) {
        auto stopped = close(ctx);
        if (stopped.isErr())
            return stopped;
    }
    return jump::create(ctx, handle);
}

Status leaveApp(StackchanContext &ctx, uint16_t handle) {
    if (handle != jump::handle)
        return Status::ok({});
    auto stopped = jump::dispose(ctx, handle);
    if (stopped.isErr() || !resumeConversation)
        return stopped;
    resumeConversation = false;
    calibrated = false;
    return next(ctx, Step::start);
}

constexpr Mod mod{nullptr, contextCreated, wake, close, drawerAction, tick, openApp, leaveApp,
                  nullptr, jump::frame, jump::touch};
} // namespace
STACKCHAN_MOD(mod)
