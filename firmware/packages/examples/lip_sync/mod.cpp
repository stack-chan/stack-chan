#include "stackchan/mod.hpp"

namespace {
using namespace stackchan;
voice::MonoPcm<320> block{16000, {}};
bool acquired;

Status stop(StackchanContext &ctx) {
    auto cancelled = ctx.lifecycle.cancelTimer();
    if (!acquired) return cancelled;
    auto released = ctx.audio.microphone.runtime.release();
    if (released.isOk()) acquired = false;
    return released.isErr() ? released : cancelled;
}

Status listen(StackchanContext &ctx) {
    auto status = ctx.audio.microphone.runtime.acquire({100, 8192});
    if (status.isErr()) return status;
    acquired = true;
    status = ctx.audio.microphone.runtime.setInputEnabled(true);
    if (status.isOk()) status = ctx.lifecycle.schedule(1);
    if (status.isErr()) stop(ctx);
    return status;
}

Status update(StackchanContext &ctx) {
    auto status = ctx.audio.microphone.read(block);
    if (status.isOk()) {
        unsigned sum = 0;
        for (int sample : block.samples)
            sum += sample < 0 ? -sample : sample;
        constexpr unsigned fullScale = 320 * 150;
        status = ctx.face.setMouthOpen(sum >= fullScale ? 1.f : float(sum) / fullScale);
    }
    if (status.isOk()) status = ctx.lifecycle.schedule(1);
    if (status.isErr()) stop(ctx);
    return status;
}

constexpr Mod mod{nullptr, listen, nullptr, stop, nullptr, update};
}
STACKCHAN_MOD(mod)
