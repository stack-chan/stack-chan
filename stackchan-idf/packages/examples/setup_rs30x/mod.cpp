#include "stackchan/rs30x.hpp"

namespace {
using namespace stackchan;
bool right{}, listening{};

void rotate(const InputEvent& event) {
    if (!event.pressed)
        return;
    servos::Rs30xPan::setAngleInTime(right ? 10.f : -10.f, .3f);
    right = !right;
}
Status setup(StackchanContext& ctx) {
    right = false;
    return servos::Rs30xPan::available().andThen([&](bool present) {
        if (!present)
            return Status::ok({});
        return ctx.input.button.a.available().andThen([&](bool available) {
            if (!available)
                return Status::ok({});
            auto subscribed = ctx.input.button.a.onEvent(rotate);
            listening = subscribed.isOk();
            return subscribed;
        });
    });
}
Status close(StackchanContext& ctx) {
    if (!listening)
        return Status::ok({});
    listening = false;
    return ctx.input.button.a.onEvent(nullptr);
}
constexpr Mod mod{nullptr, setup, nullptr, close};
} // namespace
STACKCHAN_MOD(mod)
