#pragma once

#include "live.hpp"
#include "pipeline_slot.hpp"

namespace stackchan::voice {
// The host worker owns duplex audio. Options must outlive the provider.
template <class Options> class LiveConversation {
    const Options& options_;
    bool owned_{}, muted_{};
    Listener listener_{};

  public:
    static constexpr bool ownsAudio = true;
    constexpr explicit LiveConversation(const Options& options) : options_(options) {}
    LiveConversation(const Options&&) = delete;
    LiveConversation(const LiveConversation&) = delete;
    Capabilities capabilities() const {
        Capabilities caps(false, false, false, 0);
        caps.turnControl = Capabilities::TurnControl::provider;
        return caps;
    }
    Status open(const SessionOptions& session) {
        if (owned_)
            return Status::err(SC_BUSY);
        // This ABI cannot guarantee mute before the worker starts capture.
        if (session.microphoneMuted || session.history.size)
            return Status::err(SC_UNAVAILABLE);
        auto result = live::open(options_);
        if (result.isOk()) {
            owned_ = true;
            muted_ = false;
            listener_ = session.onEvent;
        }
        return result;
    }
    bool owned() const { return owned_; }
    Result<sc_live_status> status() {
        auto result = live::status();
        if (!owned_ || result.isErr())
            return result;
        const auto value = result.value();
        if (value.state == SC_LIVE_IDLE || value.state == SC_LIVE_FAILED ||
            value.state == SC_LIVE_CONFIGURATION) {
            owned_ = false;
            listener_ = {};
        } else if (value.state == SC_LIVE_CONNECTED) {
            if (!value.pending_mute)
                muted_ = value.muted;
            ConversationEvent event{ConversationEvent::Type::outputLevel, 0};
            event.level = value.reference_level >= 2000 ? 1.f : value.reference_level / 2000.f;
            listener_(event);
        }
        return result;
    }
    Status setInputEnabled(bool enabled) {
        if (!owned_)
            return Status::err(SC_BUSY);
        if (muted_ == !enabled)
            return Status::ok({});
        auto changed = live::mute(!enabled);
        if (changed.isOk())
            muted_ = !enabled;
        return changed;
    }
    Status setVolume(float) { return Status::err(SC_UNAVAILABLE); }
    Result<ConversationSubmission> submit(const InputMessage&) {
        return Result<ConversationSubmission>::err(SC_UNAVAILABLE);
    }
    Result<Interruption> interrupt() {
        return Result<Interruption>::ok(
            {Interruption::Remote::unknown, Interruption::History::restartRequired});
    }
    Result<CloseResult> close(CloseOptions) {
        listener_ = {};
        if (owned_) {
            auto result = live::close();
            if (result.isErr())
                return Result<CloseResult>::err(result.error());
            owned_ = false;
        }
        // CLOSE acknowledges the request. Only a later STATUS can confirm idle.
        return Result<CloseResult>::ok({CloseResult::Reason::aborted, CloseResult::Finalization::unknown});
    }
};
// Reuse fixed MOD storage, constructing a fresh single-use pipeline per connection.
template <class Options> class LiveSession {
    using Provider = LiveConversation<Options>;
    Provider provider_;
    PipelineSlot<Provider> current_;

  public:
    constexpr explicit LiveSession(const Options& options) : provider_(options) {}
    LiveSession(const Options&&) = delete;
    Status start() { return current_.start({{}, {}, provider_}); }
    bool active() const { return bool(current_); }
    Result<sc_live_status> status() {
        auto result = provider_.status();
        if (current_ && !provider_.owned())
            close();
        return result;
    }
    Status mute(bool muted) { return current_ ? current_->setMicrophoneMuted(muted) : Status::err(SC_BUSY); }
    Status close() { return current_.close(); }
};
} // namespace stackchan::voice
