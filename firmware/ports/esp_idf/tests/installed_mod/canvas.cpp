#include "stackchan/mod.hpp"

namespace {
using namespace stackchan;
constexpr uint16_t game = 7;
constexpr MiniAppSprite<2, 1> player{{game, 0, 0, 2, 1, 0xf81f}, {0xffff, 0xf81f}};
MiniAppCanvas<2> frame;

Status setup(StackchanContext& ctx) { return ctx.ui.miniApps.registerApp({game, "test.canvas", "Canvas", 0, 0}); }
Status create(StackchanContext& ctx, uint16_t handle) {
    auto& apps = ctx.ui.miniApps;
    frame.clear(handle, 0);
    frame.sprite(9, 0, 0, 2, 1);
    if (!apps.present(frame).isErr()) return Status::err(SC_INVALID);
    auto uploaded = apps.setSprite(player);
    if (uploaded.isErr()) return uploaded;
    frame.clear(handle, 0x07e0);
    frame.rect(3, 2, 8, 4, 0xf800, 230);
    frame.sprite(0, -1, 2, 2, 1);
    if (!frame.rect(1, 1, 1, 1, 1).isErr()) return Status::err(SC_INVALID);
    auto shown = apps.present(frame);
    if (shown.isErr()) return shown;
    auto scheduled = ctx.lifecycle.schedule(1);
    if (scheduled.isErr()) return scheduled;
    return apps.scheduleFrame(handle, 1);
}
Status timer(StackchanContext& ctx) { return ctx.face.setMouthOpen(1); }
Status animation(StackchanContext& ctx, uint16_t handle) {
    auto happy = ctx.face.setEmotion(Emotion::happy);
    if (happy.isErr()) return happy;
    return ctx.ui.miniApps.scheduleFrame(handle, 60000);
}
Status press(StackchanContext& ctx, uint16_t x, uint16_t y) {
    if (x == 20 && y == 16) {
        auto& apps = ctx.ui.miniApps;
        apps.scheduleFrame(game, 0);
        // The harness delivers physical Back while this imported call runs.
        auto interrupted = ctx.motion.setTorque(true);
        if (interrupted.isErr()) return interrupted;
        frame.clear(game, 0);
        frame.sprite(15, 0, 0, 1, 1);
        if (!apps.present(frame).isErr()) return Status::err(SC_INVALID);
        frame.clear(game, 0);
        frame.sprite(0, 0, 0, 2, 1);
        auto retired = apps.present(frame);
        if (retired.isErr()) return retired;
        return apps.scheduleFrame(game, 1);
    }
    if (x == 12 && y == 8) return ctx.face.setEmotion(Emotion::angry);
    return ctx.face.setEyeOpen(Eye::left, float(y * 320 + x + 1) / 65536);
}
Status release(StackchanContext& ctx, uint16_t x, uint16_t y) {
    return ctx.face.setEyeOpen(Eye::right, float(y * 320 + x + 1) / 65536);
}
constexpr Mod mod{nullptr, setup, nullptr, nullptr, nullptr, timer, create, nullptr, release, animation, press};
}
STACKCHAN_MOD(mod)
