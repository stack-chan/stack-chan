#include "stackchan/mod.hpp"
#include "stackchan/scservo_abi.h"

namespace {
using namespace stackchan;
constexpr DrawerButton controls[]{{1, "cal-pan", "A: Save pan offset", ""},
                                  {2, "cal-tilt", "B: Save tilt offset", ""},
                                  {3, "cal-center", "C: Center, then release", ""}};
StackchanContext* active{};
unsigned buttonMask{}, drawerMask{};
uint64_t pollAt{}, releaseAt{};

Result<uint64_t> run(sc_scs_action command, unsigned axis = 0) {
    sc_scs_request request{uint32_t(command), axis, 0};
    return detail::call(SC_SCS_CALIBRATION, &request, sizeof(request)).map([&](Unit) {
        return request.now_ms;
    });
}
Status arm(StackchanContext& ctx) {
    auto now = run(SC_SCS_CLOCK);
    if (now.isErr())
        return Status::err(now.error());
    const auto next = releaseAt && releaseAt < pollAt ? releaseAt : pollAt;
    return ctx.lifecycle.schedule(next > now.value() ? uint32_t(next - now.value()) : 1);
}
Status releaseAxes() {
    auto tilt = run(SC_SCS_RELEASE, 1);
    auto pan = run(SC_SCS_RELEASE, 0);
    if (tilt.isErr() || pan.isErr())
        return Status::err(tilt.isErr() ? tilt.error() : pan.error());
    releaseAt = 0;
    return Status::ok({});
}
Status timer(StackchanContext& ctx) {
    auto now = run(SC_SCS_CLOCK);
    if (now.isErr()) {
        if (releaseAt)
            releaseAxes();
        return Status::err(now.error());
    }
    if (releaseAt && releaseAt <= now.value() && releaseAxes().isErr())
        releaseAt = now.value() + 100;
    if (pollAt <= now.value()) {
        pollAt += ((now.value() - pollAt) / 1000 + 1) * 1000;
        run(SC_SCS_POLL);
    }
    auto scheduled = arm(ctx);
    if (scheduled.isErr() && releaseAt)
        releaseAxes();
    return scheduled;
}
Status action(StackchanContext& ctx, uint16_t id) {
    if (releaseAt)
        return Status::ok({});
    if (id == 1 || id == 2)
        return run(SC_SCS_CAPTURE, id - 1).map([](uint64_t) { return Unit{}; });
    if (id != 3)
        return Status::err(SC_INVALID);
    auto tilt = run(SC_SCS_CENTER, 1);
    if (tilt.isErr())
        return Status::err(tilt.error());
    auto pan = run(SC_SCS_CENTER, 0);
    releaseAt = (pan.isOk() ? pan.value() : tilt.value()) + 500;
    auto scheduled = pan.isOk() ? arm(ctx) : Status::err(pan.error());
    if (scheduled.isErr())
        releaseAxes();
    return scheduled;
}
void pressed(const InputEvent& event) {
    if (active && event.pressed && event.code <= SC_BUTTON_C)
        action(*active, uint16_t(event.code + 1));
}
Status close(StackchanContext& ctx) {
    active = nullptr;
    auto result = ctx.lifecycle.cancelTimer();
    if (releaseAt) {
        auto released = releaseAxes();
        if (released.isErr())
            result = released;
    }
    ButtonInput* buttons[]{&ctx.input.button.a, &ctx.input.button.b, &ctx.input.button.c};
    for (unsigned i = 0; i < 3; ++i) {
        auto status = Status::ok({});
        if (buttonMask & (1u << i))
            status = buttons[i]->onEvent(nullptr);
        if (drawerMask & (1u << i)) {
            unsigned n = 0;
            while (controls[i].key[n])
                ++n;
            status = ctx.ui.removeDrawerButton({controls[i].key, n});
        }
        if (status.isErr())
            result = status;
    }
    buttonMask = drawerMask = 0;
    return result;
}
Status setup(StackchanContext& ctx) {
    auto pan = run(SC_SCS_ZERO, 0);
    auto tilt = run(SC_SCS_ZERO, 1);
    if (pan.error() == SC_UNAVAILABLE || tilt.error() == SC_UNAVAILABLE)
        return Status::err(SC_UNAVAILABLE);
    ButtonInput* buttons[]{&ctx.input.button.a, &ctx.input.button.b, &ctx.input.button.c};
    for (unsigned i = 0; i < 3; ++i) {
        auto present = buttons[i]->available();
        if (present.isErr() && present.error() != SC_UNAVAILABLE) {
            close(ctx);
            return Status::err(present.error());
        }
        const bool physical = present.isOk() && present.value();
        auto result = physical ? buttons[i]->onEvent(pressed) : ctx.ui.addDrawerButton(controls[i]);
        if (result.isErr()) {
            close(ctx);
            return result;
        }
        (physical ? buttonMask : drawerMask) |= 1u << i;
    }
    auto now = run(SC_SCS_CLOCK);
    if (now.isErr()) {
        close(ctx);
        return Status::err(now.error());
    }
    pollAt = now.value() + 1000;
    active = &ctx;
    auto status = arm(ctx);
    if (status.isErr())
        close(ctx);
    return status;
}
constexpr Mod mod{nullptr, setup, nullptr, close, action, timer};
} // namespace
STACKCHAN_MOD(mod)
