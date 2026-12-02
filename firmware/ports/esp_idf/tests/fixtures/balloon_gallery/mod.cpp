#include "stackchan/mod.hpp"

namespace {
using namespace stackchan;
unsigned page;

Status hello(StackchanContext& ctx) {
    page = 0;
    return ctx.showBalloon("Hello from a MOD!");
}
Status advance(StackchanContext& ctx) {
    ShowBalloonOptions options;
    options.left = 12;
    options.top = 164;
    options.width = 112;
    options.tail = BalloonTail::bottomRight;
    switch (++page) {
    case 1: return ctx.ui.showBalloon("日本語", options);
    case 2: return ctx.ui.showBalloon("音声", options);
    case 3: {
        const Text lines[]{"音声", "次"};
        return ctx.ui.showBalloonLines(lines, options);
    }
    case 4: {
        const Text lines[]{"次", "了解"};
        return ctx.ui.showBalloonLines(lines, options);
    }
    case 5:
        options.width = 52;
        return ctx.ui.showBalloon("日本語です", options);
    case 6: return ctx.hideBalloon();
    default: return hello(ctx);
    }
}
constexpr Mod mod{nullptr, hello, advance, nullptr};
}
STACKCHAN_MOD(mod)
