#include "stackchan/voice.hpp"

namespace {
using namespace stackchan;
using namespace stackchan::voice;
constexpr size_t blockCount = 8;
MonoPcm<1600> recording[blockCount];

class Echo {
    SessionOptions session_{};
    bool active_ = false;
    bool input_ = false;
    bool pending_ = false;
    uint32_t next_ = 0;

    Result<TurnResult> play(uint32_t turn) {
        if (!active_ || !pending_ || next_ != turn) return Result<TurnResult>::err(SC_BUSY);
        pending_ = false;
        for (const auto& block : recording) {
            auto status = session_.speaker.write(block);
            if (status.isErr()) return Result<TurnResult>::err(status.error());
        }
        session_.onEvent({ConversationEvent::Type::turnEnded, turn});
        return Result<TurnResult>::ok({turn, TurnStatus::completed});
    }
public:
    Capabilities capabilities() const { return {true, false, true}; }
    Status open(SessionOptions options) { session_ = options; active_ = true; return Status::ok({}); }
    Status setInputEnabled(bool value) { input_ = value; return Status::ok({}); }
    Result<ConversationSubmission> submit(const InputMessage&) {
        using Submitted = Result<ConversationSubmission>;
        if (!active_ || !input_ || pending_) return Submitted::err(SC_BUSY);
        session_.onEvent({ConversationEvent::Type::turnStarted, ++next_});
        for (auto& block : recording) {
            block.sampleRate = 16000;
            auto status = session_.microphone.read(block);
            if (status.isErr()) return Submitted::err(status.error());
        }
        pending_ = true;
        return Submitted::ok({ConversationSubmission::Completion::playback, next_, this,
            [](void* self, uint32_t turn) { return static_cast<Echo*>(self)->play(turn); }});
    }
    Result<Interruption> interrupt() { pending_ = false; return Result<Interruption>::ok({false,false}); }
    Result<CloseResult> close(CloseOptions options) {
        if (options.mode == CloseOptions::Mode::drain && pending_) {
            auto played = play(next_);
            if (played.isErr()) return Result<CloseResult>::err(played.error());
        }
        pending_ = active_ = false;
        return Result<CloseResult>::ok({options.mode == CloseOptions::Mode::drain
            ? CloseResult::Reason::drained : CloseResult::Reason::aborted});
    }
};
Status echo(StackchanContext& ctx) {
    Echo backend;
    Listener listener{&ctx, [](void* user, const ConversationEvent& event) {
        auto& face = static_cast<StackchanContext*>(user)->face;
        if (event.type == ConversationEvent::Type::turnStarted) face.setEmotion(Emotion::doubtful);
        if (event.type == ConversationEvent::Type::turnEnded) face.setEmotion(Emotion::happy);
    }};
    auto conversation = ConversationPipeline<Echo>::create(
        {ctx.audio.microphone, ctx.audio.speaker, backend, {100,3200}, false, {}, listener});
    constexpr InputContent command{InputContent::Type::text, "echo"};
    auto turn = conversation.start().andThen([&](Unit) {
        return conversation.submit({Role::user, {&command,1}});
    }).andThen([&](ConversationSubmission accepted) {
        return conversation.setMicrophoneMuted(true).andThen([&](Unit) { return accepted.done(); });
    });
    auto closed = conversation.close({turn.isOk() ? CloseOptions::Mode::drain : CloseOptions::Mode::abort});
    if (closed.isErr()) return Status::err(closed.error());
    return ctx.face.setEmotion(turn.isOk() ? Emotion::neutral : Emotion::sad);
}
constexpr Mod mod{nullptr, nullptr, echo, nullptr};
}
STACKCHAN_MOD(mod)
