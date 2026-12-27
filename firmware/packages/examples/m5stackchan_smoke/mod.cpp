#include "stackchan/mod.hpp"

namespace {
using namespace stackchan;
enum class Step { idle, neutral, turn, recenter, release, blink, rainbow, off };
Step next = Step::idle;
bool releaseTorque{}, releaseLight{};

Status torqueOff(StackchanContext& ctx) {
    if (!releaseTorque) return Status::ok({});
    auto status = ctx.motion.setTorque(false);
    if (status.isOk()) releaseTorque = false;
    return status;
}
Status lightsOff(StackchanContext& ctx) {
    if (!releaseLight) return Status::ok({});
    auto status = ctx.lighting.led.head.off();
    if (status.isOk()) releaseLight = false;
    return status;
}
Status stop(StackchanContext& ctx) {
    auto timer = next == Step::idle ? Status::ok({}) : ctx.lifecycle.cancelTimer();
    next = Step::idle;
    auto torque = torqueOff(ctx);
    auto lights = lightsOff(ctx);
    if (timer.isErr()) return timer;
    return torque.isErr() ? torque : lights;
}
Status after(StackchanContext& ctx, Step step, uint32_t ms) {
    next = step;
    auto status = ctx.lifecycle.schedule(ms);
    if (status.isErr()) stop(ctx);
    return status;
}
Status red(StackchanContext& ctx) {
    torqueOff(ctx);
    releaseLight = true;
    auto status = ctx.lighting.led.head.on(24, 0, 0);
    if (status.isOk()) return after(ctx, Step::blink, 1200);
    stop(ctx);
    return status;
}
Status start(StackchanContext& ctx) {
    return after(ctx, Step::neutral, 1000);
}
Status tick(StackchanContext& ctx) {
    auto current = next;
    next = Step::idle;
    switch (current) {
    case Step::neutral:
        releaseTorque = true;
        if (ctx.motion.setTorque(true).isErr() || ctx.motion.setPose({0, 0, 0, .5f}).isErr())
            return red(ctx);
        return after(ctx, Step::turn, 1200);
    case Step::turn:
        if (ctx.motion.setPose({.08f, -.06f, 0, .5f}).isErr()) return red(ctx);
        return after(ctx, Step::recenter, 1200);
    case Step::recenter:
        if (ctx.motion.setPose({0, 0, 0, .5f}).isErr()) return red(ctx);
        return after(ctx, Step::release, 500);
    case Step::release:
        return red(ctx);
    case Step::blink:
        if (auto status = ctx.lighting.led.head.blink(0, 24, 0, 250); status.isErr()) {
            stop(ctx);
            return status;
        }
        return after(ctx, Step::rainbow, 2400);
    case Step::rainbow:
        if (auto status = ctx.lighting.led.head.rainbow(); status.isErr()) {
            stop(ctx);
            return status;
        }
        return after(ctx, Step::off, 2400);
    case Step::off: {
        auto light = lightsOff(ctx);
        auto torque = torqueOff(ctx);
        return light.isErr() ? light : torque;
    }
    case Step::idle: return Status::ok({});
    }
    return Status::err(SC_INVALID);
}
Status setup(StackchanContext& ctx) {
    return ctx.ui.addDrawerButton({1, "smoke", "首・LEDの動作確認", ""});
}
Status run(StackchanContext& ctx, uint16_t id) {
    if (id != 1 || next != Step::idle)
        return Status::ok({});
    return start(ctx);
}
constexpr Mod mod{nullptr, setup, nullptr, stop, run, tick};
}
STACKCHAN_MOD(mod)
