#include "../../probes/lan_dialogue/providers.hpp"
#include "settings.hpp"
#include "stackchan/balloon.hpp"
#include "stackchan/drawer.hpp"
#include "stackchan/windows_tts.hpp"

#ifdef __wasm__
inline void* operator new(size_t, void* address) noexcept {
    return address;
}
#else
#include <new>
#endif

namespace {
using namespace dialogue;
constexpr DrawerButton controls[]{{1, "voice-path:Start test", "Start test", {}},
                                  {2, "voice-path:Stop test", "Stop test", {}},
                                  {3, "voice-path:Record / Send", "Record / Send", {}}};
Transport transport;
int16_t recording[16000 * 8];
LanStt stt(transport, recording);
LanAgent agent(transport);
WindowsTts tts(STACKCHAN_PCM_ORIGIN "/synthesize");
CascadedConversation conversation(stt, agent, tts);
using Pipeline = ConversationPipeline<CascadedConversation>;
alignas(Pipeline) uint8_t storage[sizeof(Pipeline)];
Pipeline* pipeline{};
enum class Stage : uint8_t {
    idle,
    connect,
    ready,
    record,
    upload,
    recognize,
    readText,
    model,
    readAnswer,
    voice,
    play
};
Stage stage{};
uint64_t deadline{};
MonoPcm<1024> pcm{16000, {}};
ConversationSubmission submission{};
InputContent user{};
Buffer<1536> previousQuestion, previousAnswer;
InputContent historyQuestion{};
OutputContent historyAnswer{};
InputItem history[]{InputMessage{}, OutputMessage{}};

Status create(StackchanContext& ctx) {
    return ctx.ui.setDrawerButtons(controls);
}
void notify(StackchanContext& ctx, Text text) {
    ctx.ui.showBalloon(text);
}
Status stop(StackchanContext& ctx) {
    if (stage == Stage::idle)
        return Status::ok({});
    stage = Stage::idle;
    ctx.lifecycle.cancelTimer();
    notify(ctx, "Audio test: closing");
    agent.closeResponse();
    bool uncertain = false;
    if (pipeline) {
        auto closed = pipeline->close({CloseOptions::Mode::abort});
        uncertain |=
            closed.isErr() || closed.value().remoteFinalization == CloseResult::Finalization::unknown;
        pipeline->~Pipeline();
        pipeline = nullptr;
    }
    notify(ctx, uncertain ? Text("Audio test: closed: remote state unknown") : Text("Audio test: closed"));
    return Status::ok({});
}
Status failed(StackchanContext& ctx, Text message) {
    stop(ctx);
    notify(ctx, message);
    return Status::ok({});
}
Status arm(StackchanContext& ctx) {
    auto result = ctx.lifecycle.schedule(stage == Stage::ready || stage == Stage::connect ? 50 : 1);
    if (result.isErr())
        stop(ctx);
    return result;
}
Status toggle(StackchanContext& ctx) {
    if (stage == Stage::ready) {
        auto status = pipeline->setMicrophoneMuted(false);
        if (status.isOk())
            status = conversation.beginSpeech("ptt", {16000, 1});
        if (status.isErr())
            return status;
        stage = Stage::record;
        notify(ctx, "Audio test: recording");
    } else if (stage == Stage::record) {
        auto status = pipeline->setMicrophoneMuted(true);
        if (status.isErr())
            return status;
        status = conversation.finishInput();
        if (status.isErr())
            return status;
        stage = Stage::upload;
        notify(ctx, "Audio test: processing");
    }
    return Status::ok({});
}
Status action(StackchanContext& ctx, uint16_t id) {
    if (id == 2)
        return stop(ctx);
    if (id == 3)
        return toggle(ctx).isErr() ? failed(ctx, "Audio test: error") : Status::ok({});
    if (id != 1 || stage != Stage::idle)
        return Status::ok({});
    auto now = ctx.audio.speaker.runtime.timing();
    if (now.isErr())
        return failed(ctx, "Audio test: start failed: clock unavailable");
    deadline = now.value().now_us + uint64_t(voice_path::maxMs) * 1000;
    stage = Stage::connect;
    notify(ctx, "Audio test: connecting");
    return arm(ctx);
}
Status advance(StackchanContext& ctx) {
    switch (stage) {
    case Stage::idle:
    case Stage::ready:
        break;
    case Stage::connect: {
        auto net = ctx.connectivity.network();
        if (net.isErr())
            return Status::err(net.error());
        if (net.value() == NetworkState::connecting)
            break;
        if (net.value() != NetworkState::connected)
            return Status::err(SC_IO);
        pipeline = new (storage) Pipeline(Pipeline::create(
            {ctx.audio.microphone, ctx.audio.speaker, conversation, voice_path::mediaBudget, true}));
        auto status = pipeline->setVolume(voice_path::volume);
        if (status.isOk())
            status = pipeline->start();
        if (status.isErr())
            return status;
        stage = Stage::ready;
        notify(ctx, "Audio test: ready: record/send");
        break;
    }
    case Stage::record: {
        auto status = ctx.audio.microphone.read(pcm);
        if (status.isOk())
            status = conversation.appendSpeech({pcm.samples, 1024});
        if (status.isErr())
            return status;
        if (stt.captured() + 1024 > 16000 * 8)
            return toggle(ctx);
        break;
    }
    case Stage::upload: {
        auto done = stt.prepareFinal();
        if (done.isErr())
            return Status::err(done.error());
        if (done.value())
            stage = Stage::recognize;
        break;
    }
    case Stage::recognize:
        stage = Stage::readText;
        return stt.startRequest();
    case Stage::readText: {
        auto done = stt.pollResponse();
        if (done.isErr())
            return Status::err(done.error());
        if (!done.value())
            break;
        auto text = conversation.endSpeech();
        if (text.isErr())
            return Status::err(text.error());
        user = {InputContent::Type::text, text.value()};
        auto turn = pipeline->submit({Role::user, {&user, 1}});
        if (turn.isErr())
            return Status::err(turn.error());
        submission = turn.value();
        stage = Stage::model;
        break;
    }
    case Stage::model: {
        auto status = agent.encode(conversation.prepareAgent());
        if (status.isOk())
            status = agent.startRequest();
        stage = Stage::readAnswer;
        return status;
    }
    case Stage::readAnswer: {
        auto done = agent.pollResponse();
        if (done.isErr())
            return Status::err(done.error());
        if (done.value())
            stage = Stage::voice;
        break;
    }
    case Stage::voice: {
        auto status = conversation.collectAgent(submission.id);
        if (status.isOk())
            status = conversation.openReply("default", {16000, 1});
        if (status.isOk())
            status = conversation.writeReply();
        if (status.isOk())
            status = conversation.sealReply();
        stage = Stage::play;
        return status;
    }
    case Stage::play: {
        auto frames = conversation.readReply(pcm.samples, 1024);
        if (frames.isErr())
            return Status::err(frames.error());
        if (frames.value())
            return ctx.audio.speaker.write(pcm, frames.value());
        auto status = conversation.drainTurn(submission.id);
        if (status.isErr() || submission.done().isErr())
            return Status::err(SC_IO);
        if (!previousQuestion.assign(user.text) || !previousAnswer.assign(conversation.reply()))
            return Status::err(SC_LIMIT);
        historyQuestion = {InputContent::Type::text, previousQuestion.view()};
        historyAnswer = {OutputContent::Type::outputText, previousAnswer.view()};
        history[0] = InputMessage{Role::user, {&historyQuestion, 1}};
        history[1] = OutputMessage{{}, voice::Phase::finalAnswer, {&historyAnswer, 1}};
        status = conversation.setHistory({history, 2});
        if (status.isErr())
            return status;
        stage = Stage::ready;
        notify(ctx, "Audio test: turn completed");
        break;
    }
    }
    return Status::ok({});
}
Status tick(StackchanContext& ctx) {
    if (stage == Stage::idle)
        return Status::ok({});
    auto now = ctx.audio.speaker.runtime.timing();
    if (now.isErr())
        return failed(ctx, "Audio test: error");
    if (now.value().now_us >= deadline)
        return stop(ctx);
    bool connecting = stage == Stage::connect;
    auto result = advance(ctx);
    if (result.isErr())
        return failed(ctx, connecting ? Text("Audio test: start failed: check configuration/network")
                                      : Text("Audio test: turn failed"));
    return arm(ctx);
}
constexpr Mod mod{nullptr, create, nullptr, stop, action, tick};
} // namespace
STACKCHAN_MOD(mod)
