#include "stackchan/wakeword.hpp"

namespace {
using namespace stackchan;
voice::WakeNet detector;
voice::MonoPcm<320> frame;
bool leased{};
Status stop(StackchanContext& ctx) {
    auto result = detector.close();
    if (leased) {
        leased = false;
        auto released = ctx.audio.microphone.runtime.release();
        if (released.isErr())
            return released;
    }
    return result;
}
Status listen(StackchanContext& ctx) {
    if (leased)
        return Status::ok({});
    auto result = detector.start();
    if (result.isOk()) {
        result = ctx.audio.microphone.runtime.acquire({100, 3200});
        leased = result.isOk();
    }
    if (result.isOk())
        result = ctx.audio.microphone.runtime.setInputEnabled(true);
    if (result.isOk())
        result = ctx.showBalloon("Hi, Stack Chan?");
    if (result.isOk())
        result = ctx.lifecycle.schedule(1);
    if (result.isErr())
        stop(ctx);
    return result;
}
Status tick(StackchanContext& ctx) {
    if (!leased)
        return Status::ok({});
    frame.sampleRate = 16000;
    auto result = ctx.audio.microphone.read(frame);
    if (result.isOk()) {
        auto detected =
            detector.detect({reinterpret_cast<const uint8_t*>(frame.samples), sizeof(frame.samples)});
        if (detected.isErr())
            result = Status::err(detected.error());
        else if (detected.value()) {
            result = stop(ctx);
            return result.isErr() ? result : ctx.showBalloon("Hi! Tap to listen again.");
        }
    }
    if (result.isOk())
        result = ctx.lifecycle.schedule(1);
    if (result.isErr())
        stop(ctx);
    return result;
}
constexpr Mod mod{nullptr, listen, listen, stop, nullptr, tick};
} // namespace
STACKCHAN_MOD(mod)
