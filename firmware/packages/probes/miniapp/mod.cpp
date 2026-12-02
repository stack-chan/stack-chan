#include "stackchan/mod.hpp"

namespace {
using namespace stackchan;
constexpr uint16_t about = 1, quickSmile = 2;
unsigned taps;

Status setup(StackchanContext& ctx) {
    auto registered = ctx.ui.miniApps.registerApp({about, "stackchan.about", "About", 1, 0});
    if (registered.isErr()) return registered;
    return ctx.ui.miniApps.registerApp({quickSmile, "stackchan.smile", "Quick smile", 1, 0});
}

Status create(StackchanContext& ctx, uint16_t handle) {
    if (handle == about) {
        taps = 0;
        return ctx.ui.miniApps.setView({about, "Hello from a C++ MiniApp. Tap to count.", {}});
    }
    if (handle != quickSmile) return Status::err(SC_INVALID);
    return ctx.ui.miniApps.close();
}

Status dispose(StackchanContext& ctx, uint16_t handle) {
    if (handle == quickSmile) return ctx.face.setEmotion(Emotion::happy);
    return Status::ok({});
}

Status touch(StackchanContext& ctx, uint16_t x, uint16_t y) {
    if (x >= MiniApps::width || y >= MiniApps::height) return Status::err(SC_INVALID);
    MiniAppView view{about, "Taps: 0", {}};
    taps = (taps + 1) % 10;
    view.text[6] = char('0' + taps);
    return ctx.ui.miniApps.setView(view);
}

constexpr Mod mod{nullptr, setup, nullptr, nullptr, nullptr, nullptr, create, dispose, touch};
}
STACKCHAN_MOD(mod)
