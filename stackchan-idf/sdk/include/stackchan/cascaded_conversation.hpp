#pragma once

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
    char transcriptStorage_[1536]{};
    InputItem items_[9] = {InputMessage{}, InputMessage{}, InputMessage{}, InputMessage{}, InputMessage{},
                           InputMessage{}, InputMessage{}, InputMessage{}, InputMessage{}};
    bool opened_{}, inputEnabled_{}, eof_{};
    uint32_t turn_{}, completedTurn_{};

    static void transcript(void *context, const Transcript &data) {
        auto &self = *static_cast<CascadedConversation *>(context);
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
        if (!turn || turn != self.completedTurn_)
            return Result<TurnResult>::err(SC_BUSY);
        return Result<TurnResult>::ok({turn, TurnStatus::completed});
    }

  public:
    constexpr CascadedConversation(STT &stt, Agent &agent, TTS &tts) : stt_(stt), agent_(agent), tts_(tts) {}
    Capabilities capabilities() const { return {true, false, true}; }
    Status open(SessionOptions options) {
        if (opened_ || options.history.size > 8)
            return Status::err(SC_BUSY);
        host_ = options;
        transcript_ = reply_ = {};
        message_ = {};
        eof_ = false;
        opened_ = true;
        return Status::ok({});
    }
    Status setInputEnabled(bool enabled) {
        inputEnabled_ = enabled;
        return Status::ok({});
    }
    Status beginSpeech(Text id, PcmFormat format) {
        if (!opened_ || !inputEnabled_ || capture_)
            return Status::err(SC_BUSY);
        auto result = stt_.open({id, format, {this, transcript}, host_.scope});
        if (result.isErr())
            return Status::err(SC_IO);
        capture_ = result.value();
        return Status::ok({});
    }
    Status appendSpeech(View<int16_t> audio) {
        if (!capture_)
            return Status::err(SC_BUSY);
        return capture_->input().write(audio).mapErr([](Failure) { return SC_LIMIT; });
    }
    void discardSpeech() {
        if (capture_)
            capture_->close();
        capture_ = nullptr;
        transcript_ = {};
    }
    Result<Text> endSpeech() {
        if (!capture_)
            return Result<Text>::err(SC_BUSY);
        auto status = capture_->finish();
        capture_->close();
        capture_ = nullptr;
        if (status.isErr() || !transcript_.size)
            return Result<Text>::err(SC_IO);
        return Result<Text>::ok(transcript_);
    }
    Result<ConversationSubmission> submit(const InputMessage &message) {
        using Accepted = Result<ConversationSubmission>;
        if (!opened_ || !message.content.size || message_.content.size)
            return Accepted::err(SC_BUSY);
        if (message.content.size > 8)
            return Accepted::err(SC_LIMIT);
        detail::copy(queued_, message.content.data, message.content.size * sizeof(InputContent));
        message_ = {message.role, {queued_, message.content.size}};
        eof_ = false;
        reply_ = {};
        ++turn_;
        return Accepted::ok({ConversationSubmission::Completion::playback, turn_, this, done});
    }
    AgentRequest prepareAgent() {
        for (uint32_t i = 0; i < host_.history.size; ++i)
            items_[i] = host_.history.data[i];
        items_[host_.history.size] = InputItem(message_);
        host_.onEvent({ConversationEvent::Type::turnStarted, turn_});
        return agentRequest();
    }
    AgentRequest agentRequest() const { return {{items_, host_.history.size + 1}, {}, {}}; }
    Status collectAgent() {
        auto result = agent_.run(agentRequest(), {host_.scope, {}});
        if (result.status != AgentResult::Status::completed)
            return Status::err(SC_IO);
        for (uint32_t i = 0; i < result.response.output.size; ++i) {
            const auto &item = result.response.output.data[i];
            if (item.type != OutputItem::Type::message)
                continue;
            for (uint32_t j = 0; j < item.message.content.size; ++j) {
                const auto &content = item.message.content.data[j];
                if (content.type == OutputContent::Type::outputText && content.text.size) {
                    reply_ = content.text;
                    break;
                }
            }
            if (reply_.size)
                break;
        }
        if (!reply_.size)
            return Status::err(SC_IO);
        host_.onEvent({ConversationEvent::Type::outputText, turn_, reply_});
        return Status::ok({});
    }
    Text reply() const { return reply_; }
    Status openReply(Text voice, PcmFormat format) {
        if (!opened_ || !reply_.size || speech_)
            return Status::err(SC_BUSY);
        auto opened = tts_.open({voice, format, host_.scope});
        if (opened.isErr())
            return Status::err(SC_IO);
        speech_ = opened.value();
        return Status::ok({});
    }
    Status writeReply() {
        if (!speech_)
            return Status::err(SC_BUSY);
        return speech_->write(reply_).isOk() ? Status::ok({}) : Status::err(SC_IO);
    }
    Status sealReply() {
        if (!speech_)
            return Status::err(SC_BUSY);
        return speech_->endInput().isOk() ? Status::ok({}) : Status::err(SC_IO);
    }
    Result<uint32_t> readReply(int16_t *samples, uint32_t capacity) {
        if (!speech_)
            return Result<uint32_t>::err(SC_BUSY);
        auto read = speech_->output().read(samples, capacity);
        if (read.isErr())
            return Result<uint32_t>::err(SC_IO);
        if (!read.value())
            eof_ = true;
        return Result<uint32_t>::ok(read.value());
    }
    Status drainTurn() {
        if (!opened_ || !eof_ || !speech_) return Status::err(SC_BUSY);
        auto result = host_.speaker.runtime.drainPlayback();
        if (result.isErr()) return result;
        speech_->close();
        speech_ = nullptr;
        message_ = {};
        completedTurn_ = turn_;
        host_.onEvent({ConversationEvent::Type::turnEnded, turn_});
        return Status::ok({});
    }
    Status setHistory(View<InputItem> history) {
        if (!opened_ || message_.content.size) return Status::err(SC_BUSY);
        if (history.size > 8 || (history.size && !history.data)) return Status::err(SC_INVALID);
        host_.history = history;
        return Status::ok({});
    }
    void confirmPlayback() {
        if (eof_ && !opened_) completedTurn_ = turn_;
    }
    Result<Interruption> interrupt() {
        if (speech_) {
            speech_->close();
            speech_ = nullptr;
        }
        if (capture_) {
            capture_->close();
            capture_ = nullptr;
        }
        return Result<Interruption>::ok({false, true});
    }
    Result<CloseResult> close(CloseOptions options) {
        if (speech_) {
            speech_->close();
            speech_ = nullptr;
        }
        if (capture_) {
            capture_->close();
            capture_ = nullptr;
        }
        if (options.mode != CloseOptions::Mode::drain) eof_ = false;
        opened_ = inputEnabled_ = false;
        return Result<CloseResult>::ok({options.mode == CloseOptions::Mode::drain
                                            ? CloseResult::Reason::drained
                                            : CloseResult::Reason::aborted});
    }
};
} // namespace stackchan::voice
