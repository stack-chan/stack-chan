#pragma once
#include "game.hpp"
#include "sprites.hpp"
#include "scene.hpp"

namespace jump {
using namespace stackchan;
inline constexpr uint16_t handle = 0x4a;
inline constexpr MiniAppSprite<32,32> sprites[] = {
    makeSprite(handle,0), makeSprite(handle,1), makeSprite(handle,2), makeSprite(handle,3),
    makeSprite(handle,4), makeSprite(handle,5), makeSprite(handle,6), makeSprite(handle,7)
};
inline Game game;
inline bool active;
inline Scene scene;
inline auto& canvas = scene.canvas;
inline void paint() { scene.update(game, handle); }
inline Status present(StackchanContext& ctx) { paint(); return ctx.ui.miniApps.present(canvas); }
inline Status next(StackchanContext& ctx) { return ctx.ui.miniApps.scheduleFrame(handle,40); }
inline Status setup(StackchanContext& ctx) {
    return ctx.ui.miniApps.registerApp({handle,"sample.stackchan-jump","ｽﾀｯｸﾁｬﾝ JUMP",1,0});
}
inline Status create(StackchanContext& ctx,uint16_t id) {
    if (id != handle) return Status::err(SC_INVALID);
    for (const auto& sprite : sprites) {
        const auto status = ctx.ui.miniApps.setSprite(sprite);
        if (status.isErr()) return status;
    }
    active = true;
    game = {};
    const auto status = present(ctx);
    return status.isErr() ? status : next(ctx);
}
inline Status dispose(StackchanContext&,uint16_t id) {
    if (id == handle) active = false;
    return Status::ok({});
}
inline Status touch(StackchanContext& ctx,uint16_t,uint16_t) {
    if (!active) return Status::ok({});
    if (!game.gameOver && !game.grounded) return Status::ok({});
    const bool restart = game.gameOver;
    game.touch();
    const auto status = present(ctx);
    return restart && status.isOk() ? next(ctx) : status;
}
inline Status frame(StackchanContext& ctx,uint16_t id) {
    if (!active || id != handle || game.gameOver) return Status::ok({});
    game.step();
    const auto status = present(ctx);
    return status.isErr() || game.gameOver ? status : next(ctx);
}
}
