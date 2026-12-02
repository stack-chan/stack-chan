#include "stackchan/mod.hpp"
using namespace stackchan;
#if defined(STACKCHAN_BAD_ABI)
extern "C" __attribute__((export_name("stackchan_abi_version"))) int32_t stackchan_abi_version() {
    return 42;
}
extern "C" __attribute__((export_name("stackchan_event"))) int32_t stackchan_event(int32_t) {
    return SC_OK;
}
#else
namespace {
#if defined(STACKCHAN_FAIL_LAUNCH)
Status launch() {
    return Status::err(SC_IO);
}
constexpr Mod mod{launch, nullptr, nullptr, nullptr};
#else
Status setup(StackchanContext& ctx) {
    auto& audio = ctx.audio.speaker.runtime;
    const auto tooLarge = audio.acquire({500, SC_AUDIO_MAX_BUFFER_BYTES + 1});
    if (tooLarge.isOk() || tooLarge.error() != SC_LIMIT)
        return Status::err(SC_INVALID);
    auto acquired = audio.acquire({500, SC_AUDIO_MAX_BUFFER_BYTES});
    if (acquired.isErr())
        return acquired;
    ctx.face.setEmotion(Emotion::angry);
    ctx.lifecycle.schedule(1);
    ctx.ui.showBalloon("stale");
#if defined(STACKCHAN_CLOSE_AT_START)
    return ctx.lifecycle.close();
#elif defined(STACKCHAN_BAD_CLOSE)
    return Status::ok({});
#else
    return Status::err(SC_IO);
#endif
}
Status badClose(StackchanContext& ctx) {
    ctx.audio.speaker.runtime.setVolume(.5f);
    __builtin_trap();
}
constexpr Mod mod{nullptr, setup, nullptr, badClose};
#endif
} // namespace
STACKCHAN_MOD(mod)

#endif
