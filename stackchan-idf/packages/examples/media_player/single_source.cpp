#include "stackchan/media.hpp"

#ifndef STACKCHAN_MEDIA_URL
#error "Use packages/examples/media_player/build.py --url http(s)://... -o player.scmod"
#endif
#ifndef STACKCHAN_MEDIA_LIVE
#define STACKCHAN_MEDIA_LIVE 0
#endif

namespace {
using namespace stackchan;
media::MediaPlayer player;
Status close(StackchanContext&) {
    return player.stop();
}
Status touch(StackchanContext& ctx) {
    auto state = player.state();
    if (state == media::State::playing || state == media::State::buffering) {
        return STACKCHAN_MEDIA_LIVE ? player.stop() : player.pause();
    }
    auto network = ctx.connectivity.wait(20000);
    if (network.isErr() || network.value() != NetworkState::connected)
        return ctx.face.setEmotion(Emotion::sad);
    Status ready = Status::ok({});
    if (state == media::State::paused)
        ready = player.resume();
    else {
        ready = player.stop();
        if (ready.isOk())
            ready = player.open(
                {STACKCHAN_MEDIA_URL, STACKCHAN_MEDIA_LIVE ? media::Mode::live : media::Mode::finite}, 0.65f);
    }
    if (ready.isErr())
        return ready;
    return ctx.lifecycle.schedule(1);
}
Status pump(StackchanContext& ctx) {
    auto next = player.pump();
    if (next.isErr()) {
        player.stop();
        return ctx.face.setEmotion(Emotion::sad);
    }
    return next.value() ? ctx.lifecycle.schedule(next.value()) : Status::ok({});
}
constexpr Mod mod{nullptr, nullptr, touch, close, nullptr, pump};
} // namespace
STACKCHAN_MOD(mod)
