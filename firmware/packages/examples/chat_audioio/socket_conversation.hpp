#pragma once

#include "stackchan/pipeline_slot.hpp"

namespace chat_audioio {
using namespace stackchan;

// The worker pumps wire events on each MOD tick. The pipeline owns the audio
// lease and gates both microphone capture and the worker's outgoing stream.
class SocketConversation {
    struct Provider {
        Status (*connect)(){};
        bool uploading{};
        Status open(voice::SessionOptions) { return connect(); }
        Status setInputEnabled(bool enabled) {
            uploading = enabled;
            return Status::ok({});
        }
        Result<voice::CloseResult> close(voice::CloseOptions) {
            uploading = false;
            return Result<voice::CloseResult>::ok({});
        }
    } provider_;
    voice::PipelineSlot<Provider> pipeline_;

  public:
    bool active() const { return bool(pipeline_); }
    bool uploading() const { return provider_.uploading; }
    Status start(StackchanContext& ctx, sc_budget budget, float volume, Status (*connect)(),
                 bool abortOnClose = true) {
        if (active())
            return Status::err(SC_BUSY);
        provider_.connect = connect;
        return pipeline_.start(
            {ctx.audio.microphone, ctx.audio.speaker, provider_, budget, true, {}, {}, abortOnClose}, volume);
    }
    Status enableInput(bool enabled) {
        return pipeline_ ? pipeline_->setMicrophoneMuted(!enabled) : Status::err(SC_BUSY);
    }
    Status close() { return pipeline_.close(); }
};
} // namespace chat_audioio
