#include "stackchan/koe.hpp"

namespace {
using namespace stackchan;
voice::StackchanVoice synth;
bool leased = false;
Status stop(StackchanContext& ctx) {
    synth.close();
    if (!leased) return Status::ok({});
    leased = false;
    return ctx.audio.speaker.runtime.release();
}
Status touch(StackchanContext& ctx) {
    if (leased) return Status::ok({});
    auto status = ctx.audio.speaker.runtime.acquire({100, 2048});
    if (status.isErr()) return status;
    leased = true;
    status = synth.setKoe("konnichiwa, sutakkuchan desu.", 100, true);
    if (status.isOk()) status = ctx.lifecycle.schedule(1);
    if (status.isErr()) stop(ctx);
    return status;
}
Status pump(StackchanContext& ctx) {
    if (!leased) return Status::ok({});
    voice::MonoPcm<SC_KOE_FRAME> frame;
    auto read = synth.read(frame);
    if (read.isOk() && !read.value()) return stop(ctx);
    auto status = read.isOk() ? ctx.audio.speaker.write(frame, read.value()) : Status::err(read.error());
    if (status.isOk()) status = ctx.lifecycle.schedule(1);
    if (status.isErr()) stop(ctx);
    return status;
}
constexpr Mod mod{nullptr, nullptr, touch, stop, nullptr, pump};
}
STACKCHAN_MOD(mod)
