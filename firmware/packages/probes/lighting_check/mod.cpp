#include "stackchan/mod.hpp"

namespace {
using namespace stackchan;
constexpr uint16_t app = 1;
unsigned phase;

Status setup(StackchanContext& ctx) {
    return ctx.ui.miniApps.registerApp({app, "lighting-check", "Lighting check", 1, 0});
}
Status create(StackchanContext& ctx, uint16_t) {
    phase = 0;
    return ctx.ui.miniApps.scheduleFrame(app, 20);
}
Status dispose(StackchanContext& ctx, uint16_t) {
    auto off = ctx.lighting.lightOff("head");
    detail::write(SC_LIGHT_TRACE, 0u);
    return off;
}
Status next(StackchanContext& ctx, uint16_t) {
    auto light = ctx.lighting.led["head"];
    Status result = Status::ok({});
    switch (phase++) {
    case 0:
        if (!light.available().value() || ctx.lighting.led["missing"].available().value()) return Status::err(SC_INVALID);
        result = detail::write(SC_LIGHT_TRACE, 1u);
        if (result.isOk()) result = light.on(0,64,0,100,2,3);
        break;
    case 1: result = ctx.lighting.lightBlink("head", 0,0,64,300,2,3); break;
    case 2: result = ctx.lighting.lightRainbow("head",2,3); break;
    case 3: {
        result = light.off();
        if (result.isErr()) break;
        auto level = ctx.power.readBatteryLevel();
        MiniAppView view{app,"Head LEDs OK, battery unavailable",{}};
        if (level.isOk()) {
            if (level.value() > 100) return Status::err(SC_INVALID);
            view = {app, "Head LEDs OK, battery 000%", {}};
            view.text[22] = char('0' + level.value()/100);
            view.text[23] = char('0' + level.value()/10%10);
            view.text[24] = char('0' + level.value()%10);
        } else if (level.error() != SC_UNAVAILABLE) return Status::err(level.error());
        return ctx.ui.miniApps.setView(view);
    }
    }
    if (result.isErr()) return result;
    return ctx.ui.miniApps.scheduleFrame(app, 750);
}
constexpr Mod mod{nullptr, setup, nullptr, nullptr, nullptr, nullptr, create, dispose, nullptr, next};
}
STACKCHAN_MOD(mod)
