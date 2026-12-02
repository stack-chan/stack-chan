#include "stackchan/usb_audio.hpp"

namespace {
using namespace stackchan;
usb::AudioDock dock;
bool running{};
Status start(StackchanContext &ctx) {
    auto state = dock.start();
    if (state.isErr())
        return state;
    running = true;
    return ctx.lifecycle.schedule(1);
}
Status stop(StackchanContext &) {
    if (!running)
        return Status::ok({});
    running = false;
    return dock.close();
}
Status touch(StackchanContext &ctx) { return running ? stop(ctx) : start(ctx); }
Status poll(StackchanContext &ctx) {
    if (!running)
        return Status::ok({});
    auto state = dock.poll();
    if (state.isErr()) {
        stop(ctx);
        return state;
    }
    return ctx.lifecycle.schedule(1);
}
constexpr Mod mod{nullptr, start, touch, stop, nullptr, poll};
} // namespace
STACKCHAN_MOD(mod)
