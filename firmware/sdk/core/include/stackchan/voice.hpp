#pragma once

#include "voice_contracts.hpp"

namespace stackchan::voice {
enum class TurnStatus { completed, interrupted, failed };
struct TurnResult { uint32_t turnId; TurnStatus status; Text providerTurnId{}; };
struct ConversationSubmission {
    enum class Completion { unavailable, playback } completion{};
    uint32_t id{};
    void* provider{};
    Result<TurnResult> (*finish)(void*, uint32_t){};
    Text providerId{};
    Result<TurnResult> done() const {
        if (completion != Completion::playback || !finish) return Result<TurnResult>::err(SC_UNAVAILABLE);
        return finish(provider, id);
    }
};
struct Capabilities {
    enum class SubmitCompletion { unavailable, playback } submitCompletion{};
    bool textInput{}, imageInput{};
    uint8_t inputRoles = 1;
    enum class Interruption { localOnly, remoteCancel } interruption{};
    enum class HistoryRepair { restart, truncate, annotate } historyRepair{};
    enum class Reuse { restartRequired, reusable } interruptionReuse{};
    enum class TurnControl { client, provider } turnControl{};
    constexpr Capabilities() = default;
    constexpr Capabilities(bool text, bool image, bool playback, uint8_t roles=1)
        : submitCompletion(playback ? SubmitCompletion::playback : SubmitCompletion::unavailable),
          textInput(text), imageInput(image), inputRoles(roles) {}
};
struct ConversationEvent {
    enum class Type { turnStarted, turnEnded, inputTranscript, outputText, outputPlayback, error, inputLevel, outputLevel, inputTranscriptDelta } type;
    uint32_t turnId;
    Text text{};
    Text id{};
    float level{};
    TurnStatus turnStatus = TurnStatus::completed;
    bool final = false;
    bool fatal = false;
    PlaybackReceipt receipt{};
    Failure failure{};

    static ConversationEvent transcript(Transcript value) {
        ConversationEvent event{Type::inputTranscript,0,value.text,value.utteranceId};
        event.final = value.final;
        return event;
    }
    static ConversationEvent playback(PlaybackReceipt value) {
        ConversationEvent event{Type::outputPlayback,0,{},value.outputId};
        event.receipt = value;
        return event;
    }
    static ConversationEvent failed(Failure value, bool fatal) {
        ConversationEvent event{Type::error,0,value.message};
        event.failure = value;
        event.fatal = fatal;
        return event;
    }
};
using Listener = Callback<ConversationEvent>;
struct SessionOptions {
    Microphone microphone;
    Speaker speaker;
    View<InputItem> history;
    Listener onEvent;
    Scope scope{};
    bool microphoneMuted{};
};
struct Interruption {

    enum class Remote { unknown, cancelled, continued } remote{};
    enum class History { restartRequired, aligned, conservative, annotated } history = History::aligned;
    View<PlaybackReceipt> playback{};
    constexpr Interruption() = default;
    constexpr Interruption(bool cancelled, bool restart)
        : remote(cancelled ? Remote::cancelled : Remote::continued),
          history(restart ? History::restartRequired : History::aligned) {}
    constexpr Interruption(Remote remote, History history, View<PlaybackReceipt> receipts={})
        : remote(remote), history(history), playback(receipts) {}
};
struct CloseOptions {
    enum class Mode { abort, drain } mode = Mode::abort;
    uint32_t timeoutMs = 0;
};
struct CloseResult {
    enum class Reason { aborted, drained, drainTimeout } reason{};
    enum class Finalization { notRequired, confirmed, unknown } remoteFinalization{};
};

template<class Provider> struct PipelineOptions {
    Microphone microphone;
    Speaker speaker;
    Provider& conversation;
    sc_budget mediaBudget{250, 24000};
    bool microphoneMuted{};
    View<InputItem> history{};
    Listener onEvent{};
    bool abortOnClose{};
};

template <class Provider, class = void> inline constexpr bool providerOwnsAudio = false;
template <class Provider>
inline constexpr bool providerOwnsAudio<Provider, decltype(void(Provider::ownsAudio))> = Provider::ownsAudio;

// The MOD owns the provider and the history for this single-use session.
// A playback submission may be awaited while its provider is still open.
template<class Provider> class ConversationPipeline {
    enum class Phase : uint8_t { idle, starting, active, closing, closed };
    PipelineOptions<Provider> options_;
    Phase phase_ = Phase::idle;
    bool leased_ = false;
    bool opened_ = false;
    bool closeRequested_ = false;
    bool fatal_ = false;
    Scope scope_{};
    bool volumeSet_ = false;
    float volume_ = 1;
    Result<CloseResult> closing_ = Result<CloseResult>::ok({});

    explicit ConversationPipeline(PipelineOptions<Provider> options) : options_(options) {}
    static void deliver(void* self, const ConversationEvent& event) {
        auto& pipeline = *static_cast<ConversationPipeline*>(self);
        if ((pipeline.phase_ != Phase::active && pipeline.phase_ != Phase::starting) ||
            pipeline.closeRequested_ || pipeline.fatal_ || pipeline.scope_.cancelled())
            return;
        if (event.type == ConversationEvent::Type::error && event.fatal) pipeline.fatal_ = true;
        if (event.type == ConversationEvent::Type::inputLevel && pipeline.options_.microphoneMuted) {
            auto muted = event;
            muted.level = 0;
            pipeline.options_.onEvent(muted);
        } else pipeline.options_.onEvent(event);
    }
    Status applyMute(bool muted) {
        if constexpr (providerOwnsAudio<Provider>)
            return options_.conversation.setInputEnabled(!muted);
        auto& runtime = options_.microphone.runtime;
        auto off = runtime.setInputEnabled(false);
        if (off.isErr())
            return off;
        auto on = options_.conversation.setInputEnabled(!muted);
        if (on.isErr() || muted)
            return on;
        if (closeRequested_ || phase_ == Phase::closed || scope_.cancelled() || fatal_)
            return Status::err(SC_IO);
        auto enabled = runtime.setInputEnabled(true);
        if (enabled.isErr()) options_.conversation.setInputEnabled(false);
        return enabled;
    }

public:
    static ConversationPipeline create(PipelineOptions<Provider> options) { return ConversationPipeline(options); }
    ConversationPipeline(const ConversationPipeline&) = delete;
    ConversationPipeline& operator=(const ConversationPipeline&) = delete;
    ~ConversationPipeline() { close(); }
    Capabilities capabilities() const { return options_.conversation.capabilities(); }
    Status start(Scope scope = {}) {
        if (phase_ != Phase::idle) return Status::err(SC_BUSY);
        scope_ = scope;
        if (scope_.cancelled()) { close(); return Status::err(SC_UNAVAILABLE); }
        phase_ = Phase::starting;
        auto result = Status::ok({});
        if constexpr (!providerOwnsAudio<Provider>) {
            auto& runtime = options_.microphone.runtime;
            result = runtime.acquire(options_.mediaBudget);
            leased_ = result.isOk();
            if (leased_ && options_.microphoneMuted)
                result = runtime.setInputEnabled(false);
            if (result.isOk() && volumeSet_)
                result = options_.speaker.runtime.setVolume(volume_);
        }
        if (result.isOk() && !scope_.cancelled() && !closeRequested_) {
            result = options_.conversation.open({options_.microphone,
                                                 options_.speaker,
                                                 options_.history,
                                                 {this, deliver},
                                                 scope_,
                                                 options_.microphoneMuted});
            opened_ = result.isOk();
        }
        if (opened_ && !fatal_ && !scope_.cancelled() && !closeRequested_)
            result = applyMute(options_.microphoneMuted);
        phase_ = Phase::active;
        if (result.isErr()) {
            close();
            return result;
        }
        return check();
    }
    // Call from the MOD timer even when no input is being submitted.
    Status check() {
        if (phase_ != Phase::active)
            return Status::err(SC_BUSY);
        if (!closeRequested_ && !fatal_ && !scope_.cancelled())
            return Status::ok({});
        auto stopped = close();
        return Status::err(stopped.isErr() ? stopped.error() : SC_IO);
    }
    Result<ConversationSubmission> submit(const InputMessage& message, Scope scope = {}) {
        using Accepted = Result<ConversationSubmission>;
        if (phase_ != Phase::active) return Accepted::err(SC_BUSY);
        if (scope.cancelled()) return Accepted::err(SC_UNAVAILABLE);
        if (fatal_ || scope_.cancelled()) { close(); return Accepted::err(SC_IO); }
        auto caps = capabilities();
        const auto role = static_cast<unsigned>(message.role);
        if (message.content.size && !message.content.data)
            return Accepted::err(SC_INVALID);
        if (role >= 8 || !(caps.inputRoles & (1u << role)))
            return Accepted::err(SC_UNAVAILABLE);
        for (uint32_t i=0; i<message.content.size; ++i) {
            if (message.content.data[i].type == InputContent::Type::text ? !caps.textInput : !caps.imageInput)
                return Accepted::err(SC_UNAVAILABLE);
        }
        auto accepted = options_.conversation.submit(message);
        if (fatal_ || scope_.cancelled())
            close();
        return accepted;
    }
    Status setMicrophoneMuted(bool muted) {
        if (phase_ == Phase::closed || phase_ == Phase::closing)
            return Status::err(SC_BUSY);
        if (phase_ == Phase::active) {
            if (check().isErr())
                return Status::err(SC_IO);
            auto result = applyMute(muted);
            if (result.isErr())
                return result;
        }
        options_.microphoneMuted = muted;
        return Status::ok({});
    }
    Status setVolume(float gain) {
        if (!(gain >= 0 && gain <= 1)) return Status::err(SC_INVALID);
        if (phase_ == Phase::closed || phase_ == Phase::closing)
            return Status::err(SC_BUSY);
        if constexpr (providerOwnsAudio<Provider>)
            return options_.conversation.setVolume(gain);
        volumeSet_ = true;
        volume_ = gain;
        return leased_ ? options_.speaker.runtime.setVolume(gain) : Status::ok({});
    }
    Result<Interruption> interrupt() {
        if (phase_ != Phase::active) return Result<Interruption>::err(SC_BUSY);
        auto result = options_.conversation.interrupt();
        if (result.isOk() && result.value().history == Interruption::History::restartRequired) {
            auto stopped = close();
            if (stopped.isErr()) return Result<Interruption>::err(stopped.error());
        }
        return result;
    }
    Result<CloseResult> close(CloseOptions options = {}) {
        if (phase_ == Phase::closed) return closing_;
        // Synchronous audio drivers cannot promise a bounded drain.
        if (options.timeoutMs) return Result<CloseResult>::err(SC_INVALID);
        // An open callback may request shutdown before open returns ownership.
        if (phase_ == Phase::starting) {
            closeRequested_ = true;
            return Result<CloseResult>::err(SC_BUSY);
        }
        if (phase_ == Phase::closing)
            return Result<CloseResult>::err(SC_BUSY);
        phase_ = Phase::closing;
        options_.onEvent({ConversationEvent::Type::inputLevel,0});
        options_.onEvent({ConversationEvent::Type::outputLevel,0});
        if (opened_) closing_ = options_.conversation.close(options);
        if (closing_.isErr() && closing_.error() == SC_BUSY && options.mode == CloseOptions::Mode::drain) {
            phase_ = Phase::active;
            return closing_;
        }
        if (leased_ && closing_.isOk()) {
            auto& audio = options_.microphone.runtime;
            auto released = options_.abortOnClose && options.mode == CloseOptions::Mode::abort
                                ? audio.abortPlayback()
                                : audio.release();
            if (released.isErr()) closing_ = Result<CloseResult>::err(released.error());
        }
        phase_ = Phase::closed;
        return closing_;
    }
};
}
