#include "stackchan/mod.hpp"

namespace {
using namespace stackchan;
bool following;
uint32_t randomState = 0x3a461d25;
void toggle(const InputEvent &event) {
    if (event.pressed)
        following = !following;
}
float between(float lo, float hi) {
    randomState ^= randomState << 13;
    randomState ^= randomState >> 17;
    randomState ^= randomState << 5;
    return lo + (hi - lo) * (float(randomState >> 8) / 16777216.f);
}
Status setup(StackchanContext &ctx) {
    following = false;
    auto frame = ctx.ui.renderedFrames();
    if (frame.isOk())
        randomState |= frame.value();
    auto present = ctx.input.button.a.available();
    if (present.isErr())
        return Status::err(present.error());
    if (present.value()) {
        auto result = ctx.input.button.a.onEvent(toggle);
        if (result.isErr())
            return result;
    }
    auto result = ctx.ui.addDrawerButton({1, "look-around", "あたりを見回す", ""});
    if (result.isErr())
        return result;
    return ctx.lifecycle.schedule(5000);
}
Status action(StackchanContext &ctx, uint16_t id) {
    if (id != 1)
        return Status::err(SC_INVALID);
    following = !following;
    return ctx.ui.closeDrawer();
}
Status next(StackchanContext &ctx) {
    auto result = following ? ctx.motion.lookAt({between(.4f, 1.f), between(-.4f, .4f), between(-.02f, .2f)})
                            : ctx.motion.lookAway();
    return result.isErr() ? result : ctx.lifecycle.schedule(5000);
}
Status close(StackchanContext &ctx) {
    following = false;
    return ctx.motion.lookAway();
}
constexpr Mod mod{nullptr, setup, nullptr, close, action, next};
} // namespace
STACKCHAN_MOD(mod)
