#include "stackchan/mod.hpp"

namespace {
using namespace stackchan;
enum class Phase : uint8_t { idle, probed, outward, returning };
Phase phase{};
sc_pose initial{};
unsigned samples{};
bool ownsTorque{};

Status release(StackchanContext& ctx) {
    phase = Phase::idle;
    auto timer = ctx.lifecycle.cancelTimer();
    if (ownsTorque) {
        auto off = ctx.motion.setTorque(false);
        if (off.isErr())
            return off;
        ownsTorque = false;
    }
    return timer;
}
Status fail(StackchanContext& ctx, sc_status error) {
    auto cleanup = release(ctx);
    return cleanup.isErr() ? cleanup : Status::err(error);
}
Status next(StackchanContext& ctx) {
    auto timer = ctx.lifecycle.schedule(34);
    return timer.isOk() ? timer : fail(ctx, timer.error());
}
Status action(StackchanContext& ctx, uint16_t id) {
    if (id != 1 || phase == Phase::outward || phase == Phase::returning)
        return Status::ok({});
    ownsTorque = true;
    auto on = ctx.motion.setTorque(true);
    if (on.isErr())
        return fail(ctx, on.error());
    auto actual = ctx.motion.getPose();
    if (actual.isErr())
        return fail(ctx, actual.error());
    if (phase == Phase::idle) {
        initial = actual.value();
        auto off = release(ctx);
        if (off.isOk())
            phase = Phase::probed;
        return off;
    }
    const auto pose = actual.value();
    if (__builtin_fabsf(pose.pitch - initial.pitch) > .02f || __builtin_fabsf(pose.yaw - initial.yaw) > .02f)
        return fail(ctx, SC_INVALID);
    initial = pose;
    initial.seconds = .2f;
    auto goal = initial;
    constexpr float minDown = -0.08726646f;
    goal.pitch += goal.pitch + .16f <= minDown ? .16f : -.16f;
    auto write = ctx.motion.setPose(goal);
    if (write.isErr())
        return fail(ctx, write.error());
    phase = Phase::outward;
    samples = 0;
    return next(ctx);
}
Status tick(StackchanContext& ctx) {
    if (phase != Phase::outward && phase != Phase::returning)
        return Status::ok({});
    auto actual = ctx.motion.getPose();
    if (actual.isErr())
        return fail(ctx, actual.error());
    if (++samples < 10)
        return next(ctx);
    if (phase == Phase::returning)
        return release(ctx);
    auto back = ctx.motion.setPose(initial);
    if (back.isErr())
        return fail(ctx, back.error());
    phase = Phase::returning;
    samples = 0;
    return next(ctx);
}
Status start(StackchanContext& ctx) {
    return ctx.ui.addDrawerButton({1, "neck-follow", "Measure neck", ""});
}
Status stop(StackchanContext& ctx) {
    auto off = release(ctx);
    auto removed = ctx.ui.removeDrawerButton("neck-follow");
    return off.isErr() ? off : removed;
}
constexpr Mod mod{nullptr, start, nullptr, stop, action, tick};
} // namespace
STACKCHAN_MOD(mod)
