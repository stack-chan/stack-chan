#include "../lan_dialogue/providers.hpp"
#include "stackchan/windows_tts.hpp"
#ifdef __wasm__
inline void *operator new(size_t, void *address) noexcept { return address; }
#else
#include <new>
#endif

namespace {
using namespace dialogue;
class MutedStt final : public STT {
public:
    ProviderResult<Transcription*> open(const Options&) override {
        return ProviderResult<Transcription*>::err({Failure::Code::unsupportedCapability,"Microphone muted"});
    }
};
constexpr Text questions[]{"Hello.", "What did I just say?"};
Transport transport;
MutedStt stt;
LanAgent agent(transport);
WindowsTts tts(STACKCHAN_PCM_ORIGIN "/synthesize");
CascadedConversation conversation(stt,agent,tts);
using Pipeline = ConversationPipeline<CascadedConversation>;
alignas(Pipeline) uint8_t storage[sizeof(Pipeline)];
Pipeline* pipeline{};
ConversationSubmission pending{};
MonoPcm<1024> pcm;
Buffer<1536> firstAnswer;
InputContent firstQuestion{InputContent::Type::text,questions[0]};
OutputContent previousOutput{};
InputItem history[]{InputMessage{Role::user,{&firstQuestion,1}},OutputMessage{}};
unsigned index{};
enum class Step { submit, modelRead, play };
Step step{};

Status close(StackchanContext&) {
    agent.closeResponse();
    if (pipeline) {
        auto result = pipeline->close();
        pipeline->~Pipeline();
        pipeline = nullptr;
        if (result.isErr()) return Status::err(result.error());
    }
    return Status::ok({});
}
Status start(StackchanContext& ctx) {
    if (pipeline) return Status::err(SC_BUSY);
    auto network = ctx.connectivity.wait(20000);
    if (network.isErr() || network.value() != NetworkState::connected)
        return ctx.face.setEmotion(Emotion::sad);
    index = 0;
    step = Step::submit;
    pcm.sampleRate = 16000;
    pipeline = new(storage) Pipeline(Pipeline::create({ctx.audio.microphone,ctx.audio.speaker,
                                                       conversation,{250,8192},true}));
    auto started = pipeline->start();
    if (started.isOk()) started = ctx.lifecycle.schedule(1);
    if (started.isErr()) close(ctx);
    return started;
}
Status advance(StackchanContext& ctx) {
    if (!pipeline) return Status::ok({});
    switch (step) {
    case Step::submit: {
        InputContent content{InputContent::Type::text,questions[index]};
        auto accepted = pipeline->submit({Role::user,{&content,1}});
        if (accepted.isErr()) return Status::err(accepted.error());
        pending = accepted.value();
        auto request = agent.encode(conversation.prepareAgent());
        if (request.isOk()) request = agent.startRequest();
        if (request.isErr()) return request;
        step = Step::modelRead;
        break;
    }
    case Step::modelRead: {
        auto received = agent.pollResponse();
        if (received.isErr()) return Status::err(received.error());
        if (!received.value()) break;
        auto result = conversation.collectAgent(pending.id);
        if (result.isOk()) result = conversation.openReply("default",{16000,1});
        if (result.isOk()) result = conversation.writeReply();
        if (result.isOk()) result = conversation.sealReply();
        if (result.isErr()) return result;
        step = Step::play;
        break;
    }
    case Step::play: {
        auto frames = conversation.readReply(pcm.samples,1024);
        if (frames.isErr()) return Status::err(frames.error());
        if (frames.value()) {
            auto written = ctx.audio.speaker.write(pcm,frames.value());
            if (written.isErr()) return written;
            break;
        }
        auto drained = conversation.drainTurn(pending.id);
        if (drained.isErr()) return drained;
        if (pending.done().isErr()) return Status::err(SC_IO);
        if (++index == 2) {
            auto stopped = pipeline->close({CloseOptions::Mode::drain,5000});
            if (stopped.isErr()) return Status::err(stopped.error());
            return close(ctx);
        }
        if (!firstAnswer.assign(conversation.reply())) return Status::err(SC_LIMIT);
        previousOutput = {OutputContent::Type::outputText,firstAnswer.view()};
        history[1] = InputItem(OutputMessage{{},Phase::finalAnswer,{&previousOutput,1}});
        auto saved = conversation.setHistory({history,2});
        if (saved.isErr()) return saved;
        step = Step::submit;
        break;
    }
    }
    return ctx.lifecycle.schedule(1);
}
Status tick(StackchanContext& ctx) {
    auto result = advance(ctx);
    if (result.isErr()) close(ctx);
    return result;
}
constexpr Mod mod{nullptr,start,nullptr,close,nullptr,tick};
}
STACKCHAN_MOD(mod)
