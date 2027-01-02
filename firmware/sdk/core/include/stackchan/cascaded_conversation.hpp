#pragma once

#include "../../../../core/conversation/turn.h"
#include "agent_text.hpp"
#include "voice.hpp"

namespace stackchan::voice {
class CascadedConversation {
    STT &stt_;
    Agent &agent_;
    TTS &tts_;
    SessionOptions host_{};
    Transcription *capture_{};
    Synthesis *speech_{};
    Text transcript_{}, reply_{};
    InputContent queued_[8]{};
    InputMessage message_{};
    char transcriptStorage_[1536];
    char replyStorage_[4096];
    char* externalReply_{};
    uint32_t externalCapacity_{};
    InputItem items_[9] = {InputMessage{}, InputMessage{}, InputMessage{}, InputMessage{}, InputMessage{},
                           InputMessage{}, InputMessage{}, InputMessage{}, InputMessage{}};
    bool opened_{}, inputEnabled_{};
    sc_turn_state turn_{};
    uint32_t completedTurn_{}, interruptedTurn_{};
    bool advance(uint32_t event) { return sc_turn_apply(&turn_, turn_.generation, event); }
    void cancelTurn() {
        if (advance(SC_TURN_INTERRUPT)) {
            interruptedTurn_ = turn_.generation;
            message_ = {};
            reply_ = {};
        }
    }
    void closeStreams() {
        // Provider close callbacks may re-enter the session.
        auto* speech = speech_;
        auto* capture = capture_;
        speech_ = nullptr;
        capture_ = nullptr;
        if (speech)
            speech->close();
        if (capture)
            capture->close();
    }
    bool owns(uint32_t owner, uint32_t phase) const {
        return opened_ && turn_.generation == owner && turn_.phase == phase;
    }
    Status abortTurn() {
        const bool playback = turn_.phase == SC_TURN_PLAYING || turn_.phase == SC_TURN_DRAINING;
        cancelTurn();
        return playback ? host_.speaker.runtime.abortPlayback() : Status::ok({});
    }

    static void transcript(void* context, uint32_t owner, const Transcript& data) {
        auto &self = *static_cast<CascadedConversation *>(context);
        if (owner != self.turn_.generation ||
            (self.turn_.phase != SC_TURN_RECOGNIZING && self.turn_.phase != SC_TURN_CAPTURING))
            return;
        if (data.final) {
            self.transcript_ = {};
            if (data.text.size <= sizeof(self.transcriptStorage_)) {
                detail::copy(self.transcriptStorage_, data.text.data, data.text.size);
                self.transcript_ = {self.transcriptStorage_, data.text.size};
            }
        }
        self.host_.onEvent(ConversationEvent::transcript(data));
    }
    static Result<TurnResult> done(void *context, uint32_t turn) {
        auto &self = *static_cast<CascadedConversation *>(context);
        if (turn && turn == self.interruptedTurn_)
            return Result<TurnResult>::ok({turn, TurnStatus::interrupted});
        if (!turn || turn != self.completedTurn_)
            return Result<TurnResult>::err(SC_BUSY);
        return Result<TurnResult>::ok({turn, TurnStatus::completed});
    }

  public:
    constexpr CascadedConversation(STT &stt, Agent &agent, TTS &tts)
        : stt_(stt), agent_(agent), tts_(tts), transcriptStorage_{}, replyStorage_{} {}
    template <size_t N>
    constexpr CascadedConversation(STT& stt, Agent& agent, TTS& tts, char (&storage)[N])
        : stt_(stt), agent_(agent), tts_(tts), transcriptStorage_{}, replyStorage_{}, externalReply_(storage), externalCapacity_(N) {
        static_assert(N <= UINT32_MAX);
    }
    struct RuntimeStorage {};
    template<size_t N>
    CascadedConversation(STT& stt, Agent& agent, TTS& tts, char (&storage)[N], RuntimeStorage)
        : stt_(stt), agent_(agent), tts_(tts), externalReply_(storage), externalCapacity_(N) {
        static_assert(N <= UINT32_MAX);
    }
    Capabilities capabilities() const { return {true, false, true}; }
    Status open(SessionOptions options) {
        if (opened_ || options.history.size > 8)
            return Status::err(SC_BUSY);
        if (options.history.size && !options.history.data)
            return Status::err(SC_INVALID);
        host_ = options;
        transcript_ = reply_ = {};
        message_ = {};
        cancelTurn();
        opened_ = true;
        return Status::ok({});
    }
    Status setInputEnabled(bool enabled) {
        inputEnabled_ = enabled;
        return Status::ok({});
    }
    Status beginSpeech(Text id, PcmFormat format) {
        if (!opened_ || !inputEnabled_ || capture_ || !advance(SC_TURN_BEGIN_SPEECH))
            return Status::err(SC_BUSY);
        transcript_ = {};
        const auto owner = turn_.generation;
        auto result = stt_.open({id, format, {this, nullptr, owner, transcript}, host_.scope});
        if (result.isErr()) {
            if (turn_.generation == owner)
                cancelTurn();
            return Status::err(SC_IO);
        }
        if (turn_.generation != owner || turn_.phase != SC_TURN_CAPTURING) {
            result.value()->close();
            return Status::err(SC_BUSY);
        }
        capture_ = result.value();
        return Status::ok({});
    }
    Status appendSpeech(View<int16_t> audio) {
        if (!capture_ || turn_.phase != SC_TURN_CAPTURING)
            return Status::err(SC_BUSY);
        const auto owner = turn_.generation;
        auto status = capture_->input().write(audio);
        if (!owns(owner, SC_TURN_CAPTURING))
            return Status::err(SC_BUSY);
        return status.mapErr([](Failure) { return SC_LIMIT; });
    }
    void discardSpeech() {
        if (!capture_)
            return;
        cancelTurn();
        auto* previous = capture_;
        capture_ = nullptr;
        transcript_ = {};
        previous->close();
    }
    Status finishInput() {
        return capture_ && advance(SC_TURN_END_SPEECH) ? Status::ok({}) : Status::err(SC_BUSY);
    }
    Result<Text> endSpeech() {
        if (!capture_)
            return Result<Text>::err(SC_BUSY);
        if (turn_.phase == SC_TURN_CAPTURING && finishInput().isErr())
            return Result<Text>::err(SC_BUSY);
        auto owner = turn_.generation;
        auto* previous = capture_;
        auto status = previous->finish();
        if (turn_.generation != owner || previous != capture_)
            return Result<Text>::err(SC_BUSY);
        capture_ = nullptr;
        if (status.isErr() || !transcript_.size || !advance(SC_TURN_TRANSCRIPT_READY)) {
            cancelTurn();
            previous->close();
            return Result<Text>::err(SC_IO);
        }
        previous->close();
        if (!owns(owner, SC_TURN_TRANSCRIBED))
            return Result<Text>::err(SC_BUSY);
        return Result<Text>::ok(transcript_);
    }
    Result<ConversationSubmission> submit(const InputMessage &message) {
        using Accepted = Result<ConversationSubmission>;
        if (!opened_ || !message.content.size || message_.content.size)
            return Accepted::err(SC_BUSY);
        if (!message.content.data)
            return Accepted::err(SC_INVALID);
        if (message.content.size > 8)
            return Accepted::err(SC_LIMIT);
        if (!advance(SC_TURN_SUBMIT))
            return Accepted::err(SC_BUSY);
        detail::copy(queued_, message.content.data, message.content.size * sizeof(InputContent));
        message_ = {message.role, {queued_, message.content.size}};
        reply_ = {};
        return Accepted::ok({ConversationSubmission::Completion::playback, turn_.generation, this, done});
    }
    AgentRequest prepareAgent() {
        for (uint32_t i = 0; i < host_.history.size; ++i)
            items_[i] = host_.history.data[i];
        items_[host_.history.size] = InputItem(message_);
        host_.onEvent({ConversationEvent::Type::turnStarted, turn_.generation});
        return agentRequest();
    }
    AgentRequest agentRequest() const { return {{items_, host_.history.size + 1}, {}, {}}; }
    Status collectAgent(uint32_t owner) {
        if (!owns(owner, SC_TURN_THINKING))
            return Status::err(SC_BUSY);
        auto result = agent_.run(agentRequest(), {host_.scope, {}});
        if (!owns(owner, SC_TURN_THINKING))
            return Status::err(SC_BUSY);
        if (result.status != AgentResult::Status::completed)
            return Status::err(SC_IO);
        auto text = externalReply_ ? outputText(result.response, externalReply_, externalCapacity_)
                                   : outputText(result.response, replyStorage_, sizeof(replyStorage_),
                                                OversizeSingleText::borrow);
        if (text.isErr())
            return Status::err(text.error().code == Failure::Code::resourceExhausted ? SC_LIMIT : SC_IO);
        reply_ = text.value();
        if (!reply_.size || !advance(SC_TURN_RESPONSE_READY))
            return Status::err(SC_IO);
        host_.onEvent({ConversationEvent::Type::outputText, turn_.generation, reply_});
        return Status::ok({});
    }
    Status collectAgent() { return collectAgent(turn_.generation); }
    Text reply() const { return reply_; }
    Status openReply(Text voice, PcmFormat format) {
        if (!opened_ || !reply_.size || speech_ || turn_.phase != SC_TURN_SYNTHESIZING)
            return Status::err(SC_BUSY);
        const auto owner = turn_.generation;
        auto opened = tts_.open({voice, format, host_.scope});
        if (opened.isErr())
            return Status::err(SC_IO);
        if (!owns(owner, SC_TURN_SYNTHESIZING)) {
            opened.value()->close();
            return Status::err(SC_BUSY);
        }
        speech_ = opened.value();
        return Status::ok({});
    }
    Status writeReply() {
        if (!speech_ || turn_.phase != SC_TURN_SYNTHESIZING)
            return Status::err(SC_BUSY);
        const auto owner = turn_.generation;
        auto status = speech_->write(reply_);
        if (!owns(owner, SC_TURN_SYNTHESIZING))
            return Status::err(SC_BUSY);
        return status.isOk() ? Status::ok({}) : Status::err(SC_IO);
    }
    Status sealReply() {
        if (!speech_ || turn_.phase != SC_TURN_SYNTHESIZING)
            return Status::err(SC_BUSY);
        const auto owner = turn_.generation;
        if (speech_->endInput().isErr())
            return Status::err(SC_IO);
        return sc_turn_apply(&turn_, owner, SC_TURN_PLAYBACK_BEGIN) ? Status::ok({}) : Status::err(SC_BUSY);
    }
    Result<uint32_t> readReply(int16_t *samples, uint32_t capacity) {
        if (!speech_ || turn_.phase != SC_TURN_PLAYING)
            return Result<uint32_t>::err(SC_BUSY);
        const auto owner = turn_.generation;
        auto read = speech_->output().read(samples, capacity);
        if (!owns(owner, SC_TURN_PLAYING))
            return Result<uint32_t>::err(SC_BUSY);
        if (read.isErr())
            return Result<uint32_t>::err(read.error().code == Failure::Code::deviceBusy ? SC_BUSY : SC_IO);
        if (!read.value())
            advance(SC_TURN_EOF);
        return Result<uint32_t>::ok(read.value());
    }
    Status drainTurn(uint32_t owner) {
        if (!owns(owner, SC_TURN_DRAINING) || !speech_)
            return Status::err(SC_BUSY);
        auto result = host_.speaker.runtime.drainPlayback();
        if (result.isErr()) return result;
        if (!owns(owner, SC_TURN_DRAINING))
            return Status::err(SC_BUSY);
        closeStreams();
        if (!owns(owner, SC_TURN_DRAINING))
            return Status::err(SC_BUSY);
        message_ = {};
        advance(SC_TURN_DRAINED);
        completedTurn_ = owner;
        host_.onEvent({ConversationEvent::Type::turnEnded, turn_.generation});
        return Status::ok({});
    }
    Status drainTurn() { return drainTurn(turn_.generation); }
    Status setHistory(View<InputItem> history) {
        if (!opened_ || message_.content.size) return Status::err(SC_BUSY);
        if (history.size > 8 || (history.size && !history.data)) return Status::err(SC_INVALID);
        host_.history = history;
        return Status::ok({});
    }
    void confirmPlayback(uint32_t owner) {
        if (!opened_ && sc_turn_apply(&turn_, owner, SC_TURN_DRAINED))
            completedTurn_ = owner;
    }
    void confirmPlayback() { confirmPlayback(turn_.generation); }
    Result<Interruption> interrupt() {
        const auto stopped = abortTurn();
        closeStreams();
        return stopped.isErr() ? Result<Interruption>::err(stopped.error())
                               : Result<Interruption>::ok({false, true});
    }
    Result<CloseResult> close(CloseOptions options) {
        if (options.timeoutMs) return Result<CloseResult>::err(SC_INVALID);
        if (options.mode == CloseOptions::Mode::drain && !sc_turn_can_begin(turn_.phase)) {
            // The caller owns readReply and must consume PCM through EOF before closing.
            if (turn_.phase != SC_TURN_DRAINING)
                return Result<CloseResult>::err(SC_BUSY);
            auto drained = drainTurn();
            if (drained.isErr()) return Result<CloseResult>::err(drained.error());
        }
        auto stopped = sc_turn_can_begin(turn_.phase) ? Status::ok({}) : abortTurn();
        closeStreams();
        opened_ = inputEnabled_ = false;
        if (stopped.isErr())
            return Result<CloseResult>::err(stopped.error());
        return Result<CloseResult>::ok({options.mode == CloseOptions::Mode::drain
                                            ? CloseResult::Reason::drained
                                            : CloseResult::Reason::aborted});
    }
};
} // namespace stackchan::voice
