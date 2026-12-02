#pragma once
#include "scene.hpp"
#include "assets.hpp"
namespace catching {
using namespace stackchan;
inline Game game;
inline bool active;
inline Scene scene;
inline Status setup(StackchanContext &ctx) {
    return ctx.ui.miniApps.registerApp({handle, "sample.stackchan-catch", "ｽﾀｯｸﾁｬﾝ CATCH", 1, 0});
}
inline Status paint(StackchanContext& ctx) {
    scene.update(game);
    return ctx.ui.miniApps.present(scene.canvas);
}
inline Status create(StackchanContext &ctx, uint16_t id) {
    if (id != handle)
        return Status::err(SC_INVALID);
    auto status = uploadAssets(ctx);
    if (status.isErr())
        return status;
    active = true;
    game = {};
    return paint(ctx);
}
inline Status dispose(StackchanContext &, uint16_t id) {
    if (id == handle)
        active = false;
    return Status::ok({});
}
inline Status touch(StackchanContext &ctx, uint16_t x, uint16_t) {
    bool start = game.phase != Phase::playing;
    if (!active || !game.touch(x))
        return Status::ok({});
    auto result = paint(ctx);
    return start && result.isOk() ? ctx.ui.miniApps.scheduleFrame(handle, game.interval()) : result;
}
inline Status frame(StackchanContext &ctx, uint16_t id) {
    if (id != handle || !active || game.phase != Phase::playing)
        return Status::ok({});
    game.step();
    auto result = paint(ctx);
    return result.isOk() && game.phase == Phase::playing
               ? ctx.ui.miniApps.scheduleFrame(handle, game.interval())
               : result;
}
} // namespace catching
