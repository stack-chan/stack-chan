#include "controller.hpp"
#include "stackchan/webrtc_conversation.hpp"
#ifdef STACKCHAN_PATH_CLIENT
#include "delegate.hpp"
#endif

#ifndef STACKCHAN_PATH_LIVE_KEY
#define STACKCHAN_PATH_LIVE_KEY ""
#define STACKCHAN_PATH_LIVE_MODEL ""
#define STACKCHAN_PATH_VOICE "marin"
#define STACKCHAN_PATH_BACKEND ""
#define STACKCHAN_PATH_DELEGATION SC_DELEGATE_NONE
#endif

namespace {
using namespace stackchan;
struct WebRtc {
    inline static bool ready{};
    static uint32_t delay() { return 25; }
    inline static constexpr sc_live_route_options options{
        {STACKCHAN_PATH_LIVE_MODEL, STACKCHAN_PATH_BACKEND, STACKCHAN_PATH_VOICE,
         "Reply in one short sentence. This is an audio path test.",
         uint32_t(voice_path::volume * 100 + 0.5f)},
        STACKCHAN_PATH_DELEGATION,
        voice_path::mediaBudget.milliseconds,
        voice_path::mediaBudget.bytes,
        STACKCHAN_PATH_LIVE_KEY};
    inline static voice::LiveSession conversation{options};
    static Status open(StackchanContext&) {
        ready = false;
        return conversation.start();
    }
    static Status record(StackchanContext&) { return Status::ok({}); }
    static Status pollClose() {
        auto status = conversation.status();
        if (status.isErr())
            return Status::err(status.error());
        if (status.value().state == SC_LIVE_IDLE)
            return Status::ok({});
        if (status.value().state == SC_LIVE_FAILED || status.value().state == SC_LIVE_CONFIGURATION)
            return Status::err(SC_IO);
        return Status::err(SC_BUSY);
    }
    static Status close(StackchanContext&) {
        if (!conversation.active())
            return Status::ok({});
        auto result = conversation.close();
        return result.isOk() ? pollClose() : result;
    }
    static Status tick(StackchanContext& ctx) {
        auto status = conversation.status();
        if (status.isErr())
            return Status::err(status.error());
        if (status.value().state == SC_LIVE_CONNECTING)
            return Status::ok({});
        if (status.value().state != SC_LIVE_CONNECTED)
            return Status::err(SC_IO);
        if (!ready) {
            ready = true;
            return ctx.ui.showBalloon("Audio test: ready: speak");
        }
#ifdef STACKCHAN_PATH_CLIENT
        return voice_path::delegate(STACKCHAN_PATH_MODEL, STACKCHAN_PATH_MODEL_URL, STACKCHAN_PATH_LLM_KEY);
#else
        return Status::ok({});
#endif
    }
};
} // namespace
using WebRtcController = voice_path::Controller<WebRtc, WebRtc::pollClose>;
STACKCHAN_MOD(WebRtcController::definition)
