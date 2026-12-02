#include "stackchan/mod.hpp"

namespace {
using namespace stackchan;
Status setup(StackchanContext& ctx) {
    auto acquired = ctx.audio.speaker.runtime.acquire({100, 2048});
    if (acquired.isErr())
        return acquired;
    auto released = ctx.audio.speaker.runtime.release();
    if (released.isErr())
        return released;
    return ctx.showBalloon("User MOD ready");
}
constexpr Mod mod{nullptr, setup, nullptr, nullptr};
} // namespace
STACKCHAN_MOD(mod)
