#include "stackchan/media.hpp"

#pragma push_macro("STACKCHAN_MOD")
#undef STACKCHAN_MOD
#define STACKCHAN_MOD(definition)
#include "../mod.cpp"
#pragma pop_macro("STACKCHAN_MOD")

namespace {
bool monitoring{};
uint32_t lastGroup{};

void decimal(char* destination, uint32_t value, unsigned width) {
    while (width) {
        destination[--width] = static_cast<char>('0' + value % 10);
        value /= 10;
    }
}
Status monitor(StackchanContext& ctx, uint16_t) {
    monitoring = true;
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
Status leave(StackchanContext&, uint16_t) {
    monitoring = false;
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
    return result;
}();
} // namespace
STACKCHAN_MOD(observed)
