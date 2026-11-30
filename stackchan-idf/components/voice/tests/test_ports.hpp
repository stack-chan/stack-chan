#pragma once
#include "stackchan/voice.hpp"

namespace stackchan::voice::test {
struct Runtime : AudioRuntime {
    std::vector<bool> enabled;
    float volume = -1;
    int leases = 0;
    LevelListener level;
    Status acquire(MediaBudget, LevelListener notify = {}) override {
        level = std::move(notify);
        ++leases;
        return success();
    }
    Status setInputEnabled(bool value) override { enabled.push_back(value); return success(); }
    Status setVolume(float value) override { volume = value; return success(); }
    Status read(PcmFormat, int16_t*, size_t) override { return success(); }
    Status write(PcmFormat, const int16_t*, size_t) override { return success(); }
    bool aborted = false;
    Status releaseStatus = success();
    Status release() override { --leases; return releaseStatus; }
    Status abortPlayback() override { aborted = true; return release(); }
};

struct Backend : Conversation {
    ConversationCapabilities caps{};
    std::vector<bool> enabled;
    bool openFails = false, closeFails = false, played = false;
    int closes = 0;
    CloseOptions lastClose;
    Backend() { caps.textInput = true; caps.submitCompletion = SubmitCompletion::playback; }
    const ConversationCapabilities& capabilities() const override { return caps; }
    EventListener emit;
    std::vector<InputItem> receivedHistory;
    Status open(const SessionOptions& options) override {
        emit = options.onEvent;
        receivedHistory = options.history;
        return openFails ? Status(Failure::provider_failed) : success();
    }
    Status setInputEnabled(bool value) override { enabled.push_back(value); return success(); }
    Outcome<ConversationSubmission> submit(const InputMessage&) override {
        return PlaybackSubmission{"first", [this]() -> Outcome<TurnResult> {
            if (!played) return Failure::deadline_exceeded;
            return TurnResult{"first", TurnStatus::completed};
        }};
    }
    Outcome<Interruption> interrupt() override {
        return Interruption{{}, Interruption::Remote::cancelled, Interruption::History::restart_required};
    }
    Outcome<CloseResult> close(CloseOptions options) override {
        ++closes;
        lastClose = options;
        if (closeFails) return Failure::cancelled_unconfirmed;
        const auto reason = options.mode == CloseOptions::Mode::drain ?
            CloseResult::Reason::drained : CloseResult::Reason::aborted;
        return CloseResult{reason, CloseResult::Finalization::confirmed};
    }
};


}
