#include "stackchan/usb_audio.hpp"
namespace {
using namespace stackchan;
unsigned phase{};
Status start(StackchanContext& ctx) {
    return ctx.lifecycle.schedule(500);
}
Status tick(StackchanContext& ctx) {
    auto& remote = ctx.conversation.remoteSession;
    if (!phase) {
        auto activated = remote.activate();
        if (activated.isErr())
            return activated;
        phase = 1;
    }
    auto pumped = usb::AudioDock{}.poll();
    if (pumped.isErr())
        return pumped;
    auto observed = remote.status();
    if (observed.isErr())
        return Status::err(observed.error());
    auto state = observed.value();
    if (phase == 1 && state.transport == 1) {
        if (remote.requestStart().isErr())
            return Status::err(SC_IO);
        phase = 2;
    } else if (phase == 2 && state.state == 2) {
        if (remote.requestStop().isErr())
            return Status::err(SC_IO);
        phase = 3;
    } else if (phase == 3 && state.state == 5) {
        if (remote.requestStart().isErr())
            return Status::err(SC_IO);
        phase = 4;
    } else if (phase == 4 && state.state == 4) {
        phase = 5;
        return remote.deactivate();
    }
    return ctx.lifecycle.schedule(5);
}
constexpr Mod mod{nullptr, start, nullptr, nullptr, nullptr, tick};
} // namespace
STACKCHAN_MOD(mod)
