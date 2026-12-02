#include "stackchan/mod.hpp"

namespace {
using namespace stackchan;
constexpr DrawerButton actions[]{{1, "light-color", "A: Next color", ""},
                                 {2, "light-off", "B: Off", ""},
                                 {3, "light-rainbow", "C: Rainbow", ""}};
constexpr uint8_t colors[][3]{{255, 0, 0}, {0, 255, 0}, {0, 0, 255}};
StackchanContext* active{};
unsigned nextColor{}, drawerMask{}, buttonMask{};

Status action(StackchanContext& ctx, uint16_t id) {
    if (!active)
        return Status::err(SC_UNAVAILABLE);
    switch (id) {
    case 1: {
        const auto& color = colors[nextColor];
        nextColor = (nextColor + 1) % 3;
        return ctx.lighting.lightOn("head", color[0], color[1], color[2]);
    }
    case 2:
        return ctx.lighting.lightOff("head");
    case 3:
        return ctx.lighting.lightRainbow("head");
    default:
        return Status::err(SC_INVALID);
    }
}
void pressed(const InputEvent& event) {
    if (active && event.pressed && event.code <= SC_BUTTON_C)
        action(*active, uint16_t(event.code + 1));
}
Status close(StackchanContext& ctx) {
    active = nullptr;
    auto result = Status::ok({});
    ButtonInput* buttons[]{&ctx.input.button.a, &ctx.input.button.b, &ctx.input.button.c};
    for (unsigned i = 0; i < 3; ++i) {
        if ((buttonMask | drawerMask) & (1u << i)) {
            unsigned length = 0;
            while (actions[i].key[length])
                ++length;
            auto status = buttonMask & (1u << i) ? buttons[i]->onEvent(nullptr)
                                                 : ctx.ui.removeDrawerButton({actions[i].key, length});
            if (status.isErr())
                result = status;
        }
    }
    buttonMask = drawerMask = 0;
    auto off = ctx.lighting.lightOff("head");
    return result.isErr() ? result : off;
}
Status setup(StackchanContext& ctx) {
    auto present = ctx.lighting.led["head"].available();
    if (present.isErr() || !present.value())
        return Status::err(present.isErr() ? present.error() : SC_UNAVAILABLE);
    ButtonInput* buttons[]{&ctx.input.button.a, &ctx.input.button.b, &ctx.input.button.c};
    nextColor = 0;
    for (unsigned i = 0; i < 3; ++i) {
        auto available = buttons[i]->available();
        if (available.isErr() && available.error() != SC_UNAVAILABLE) {
            close(ctx);
            return Status::err(available.error());
        }
        const bool physical = available.isOk() && available.value();
        auto status = physical ? buttons[i]->onEvent(pressed) : ctx.ui.addDrawerButton(actions[i]);
        if (status.isErr()) {
            close(ctx);
            return status;
        }
        (physical ? buttonMask : drawerMask) |= 1u << i;
    }
    active = &ctx;
    return Status::ok({});
}
constexpr Mod mod{nullptr, setup, nullptr, close, action};
} // namespace
STACKCHAN_MOD(mod)
