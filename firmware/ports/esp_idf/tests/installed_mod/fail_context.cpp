#include "stackchan/mod.hpp"

namespace {
using namespace stackchan;
Status failAfterSetup(StackchanContext& ctx) {
    auto result = ctx.audio.speaker.runtime.acquire({100, 2048});
    if (result.isOk())
        result = ctx.showBalloon("Initialization rollback probe");
    if (result.isOk())
        result = ctx.lifecycle.schedule(10);
    if (result.isErr())
        return result;
    return Status::err(SC_IO);
}
constexpr Mod mod{nullptr, failAfterSetup, nullptr, nullptr};
} // namespace
STACKCHAN_MOD(mod)
