#include "greetings.hpp"
namespace {
using namespace stackchan;
Status tick(StackchanContext& ctx) {
    auto next = ctx.connectivity.beacon.next();
    if (next.isOk()) {
        auto packet = next.value();
        if (packet.minor == 1 || packet.minor == 2) {
            auto spoken = ctx.audio.say(greetings::phrase(packet.minor, packet.major));
            if (spoken.isErr()) {
                auto scheduled = ctx.lifecycle.schedule(75);
                return scheduled.isErr() ? scheduled : spoken;
            }
        }
    } else if (next.error() != SC_BUSY)
        return Status::err(next.error());
    return ctx.lifecycle.schedule(75);
}
Status start(StackchanContext& ctx) {
    auto result = ctx.connectivity.beacon.scan(greetings::packet);
    return result.isOk() ? ctx.lifecycle.schedule(75) : result;
}
Status close(StackchanContext& ctx) {
    return ctx.connectivity.beacon.close();
}
constexpr Mod mod{nullptr, start, nullptr, close, nullptr, tick};
} // namespace
STACKCHAN_MOD(mod)
