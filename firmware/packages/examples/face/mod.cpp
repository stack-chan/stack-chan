#include "stackchan/mod.hpp"

namespace {
using namespace stackchan;

struct Expression {
    Emotion emotion;
    Text balloon;
};

constexpr Expression expressions[]{
    {Emotion::happy, "happyyyyyyyy"},
    {Emotion::angry, "ANGRY!!"},
    {Emotion::sad, "SAD..."},
    {Emotion::sleepy, "sleepy."},
};
unsigned tick;

Status setup(StackchanContext& ctx) {
    tick = 0;
    auto result = ctx.face.setColor(Theme::primary, 250, 250, 250);
    return result.isErr() ? result : ctx.lifecycle.schedule(1000);
}

uint8_t channel(unsigned phase) {
    if (phase < 3)
        return uint8_t(phase * 51);
    if (phase < 9)
        return 153;
    if (phase < 12)
        return uint8_t((12 - phase) * 51);
    return 0;
}

Status advance(StackchanContext& ctx) {
    auto hue = tick % 18;
    auto result =
        ctx.face.setColor(Theme::secondary, channel((hue + 6) % 18), channel(hue), channel((hue + 12) % 18));
    if (result.isOk() && tick % 3 == 2) {
        const auto& expr = expressions[(tick / 3) % 4];
        ShowBalloonOptions position;
        position.right = 20;
        position.top = 10;
        position.width = 120;
        result = ctx.ui.showBalloon(expr.balloon, position);
        if (result.isOk())
            result = ctx.face.setEmotion(expr.emotion);
        if (result.isOk())
            result = expr.emotion == Emotion::sleepy ? ctx.ui.addEffect("sleepy", {10, 20, 50, 60})
                                                     : ctx.ui.removeEffect();
    }
    tick = (tick + 1) % 36;
    return result.isErr() ? result : ctx.lifecycle.schedule(1000);
}

constexpr Mod mod{nullptr, setup, nullptr, nullptr, nullptr, advance};
} // namespace
STACKCHAN_MOD(mod)
