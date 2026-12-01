#include "stackchan/media.hpp"

#pragma push_macro("STACKCHAN_MOD")
#undef STACKCHAN_MOD
#define STACKCHAN_MOD(definition)
#include "../mod.cpp"
#pragma pop_macro("STACKCHAN_MOD")

namespace {
bool monitoring{};
bool probeOwned{};
bool showProbe{};
uint32_t lastGroup{};

void decimal(char* destination, uint32_t value, unsigned width) {
    while (width) {
        destination[--width] = static_cast<char>('0' + value % 10);
        value /= 10;
    }
}
Status monitor(StackchanContext& ctx, uint16_t) {
    monitoring = true;
    if (showProbe)
        return Status::ok({});
    const auto result = ctx.audio.speaker.runtime.playbackStats();
    if (result.isErr())
        return Status::ok({});
    const auto stats = result.value();
    const auto group = stats.output_frames / 12000;
    if (group == lastGroup)
        return Status::ok({});
    lastGroup = group;
    MiniAppView snapshot{1, "audio O=00000000 U=00000", {}};
    decimal(snapshot.text + 8, stats.output_frames, 8);
    decimal(snapshot.text + 19, stats.underruns, 5);
    return ctx.ui.miniApps.setView(snapshot);
}
Status probe(StackchanContext& ctx, uint16_t, uint16_t) {
    if (showProbe) {
        showProbe = false;
        return monitor(ctx, 1);
    }
    showProbe = true;
    auto& speaker = ctx.audio.speaker;
    auto acquired = speaker.runtime.acquire({250, 8192});
    if (acquired.isErr())
        return acquired.error() == SC_BUSY ? ctx.ui.miniApps.setView({1, "audio probe busy", {}}) : acquired;
    probeOwned = true;
    static voice::MonoPcm<320> pcm{16000, {}};
    for (unsigned i = 0; i < 320; ++i)
        pcm.samples[i] = (i / 16) % 2 ? 512 : -512;
    auto written = speaker.write(pcm);
    return written.isErr() ? written : ctx.ui.miniApps.setView({1, "audio probe ready", {}});
}
Status leave(StackchanContext& ctx, uint16_t) {
    monitoring = false;
    showProbe = false;
    if (probeOwned) {
        probeOwned = false;
        return ctx.audio.speaker.runtime.release();
    }
    return Status::ok({});
}
Status startMonitor(StackchanContext& ctx) {
    const auto registered = ctx.ui.miniApps.registerApp({1, "radio-stats", "Radio Stats", 1, 0});
    return registered.isErr() ? registered : setup(ctx);
}
Status tickMonitor(StackchanContext& ctx) {
    const auto pumped = pump(ctx);
    if (pumped.isErr() || !monitoring)
        return pumped;
    return monitor(ctx, 1);
}
constexpr Mod observed = [] {
    auto result = mod;
    result.onContextCreated = startMonitor;
    result.onTimer = tickMonitor;
    result.onMiniAppCreate = monitor;
    result.onMiniAppDispose = leave;
    result.onMiniAppTouch = probe;
    return result;
}();
} // namespace
STACKCHAN_MOD(observed)
