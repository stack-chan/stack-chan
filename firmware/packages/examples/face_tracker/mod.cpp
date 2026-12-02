#include "stackchan/mod.hpp"
#include "unitv2.hpp"

#ifndef STACKCHAN_UNITV2_URL
#define STACKCHAN_UNITV2_URL "http://unitv2.local/func/result"
#endif

namespace {
using namespace stackchan;
Http::Request<256> request;
Http::Chunk<12> chunk;
unitv2::Receiver receiver;
bool open;

Status start(StackchanContext &ctx) { return ctx.lifecycle.schedule(1); }
Status tick(StackchanContext &ctx) {
    auto &io = ctx.connectivity.http;
    if (!open) {
        auto network = ctx.connectivity.network();
        if (network.isErr() || network.value() != NetworkState::connected)
            return ctx.lifecycle.schedule(1000);
        auto status = io.open(request, Http::Method::post, STACKCHAN_UNITV2_URL);
        if (status.isErr())
            return ctx.lifecycle.schedule(1000);
        if (status.value() / 100 != 2) {
            io.close();
            return ctx.lifecycle.schedule(1000);
        }
        open = true;
    }
    auto result = io.read(chunk);
    Status gaze = Status::ok({});
    auto found = [&](sc_point p) {
        if (gaze.isOk())
            gaze = ctx.motion.lookAt(p);
    };
    if (result.isOk() && result.value().size) {
        auto bytes = result.value();
        for (unsigned i = 0; i < bytes.size; i++)
            receiver.feed(bytes.data[i], found);
        if (gaze.isErr())
            return gaze;
        return ctx.lifecycle.schedule(1);
    }
    if (result.isOk())
        receiver.finish(found);
    else
        receiver.clear();
    io.close();
    open = false;
    return gaze.isErr() ? gaze : ctx.lifecycle.schedule(1000);
}
Status close(StackchanContext &ctx) {
    if (open)
        ctx.connectivity.http.close();
    open = false;
    receiver.clear();
    return ctx.motion.lookAway();
}
constexpr Mod mod{nullptr, start, nullptr, close, nullptr, tick};
} // namespace
STACKCHAN_MOD(mod)
