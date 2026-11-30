#pragma once
#include "game.hpp"
#include "assets.hpp"
namespace catching {
using namespace stackchan;
inline Game game;
inline bool active;
inline MiniAppCanvas<128> frameBuffer;
inline constexpr int xs[]{52, 160, 268}, ys[]{31, 50, 69, 88, 107};
inline Status setup(StackchanContext &ctx) {
    return ctx.ui.miniApps.registerApp({handle, "sample.stackchan-catch", "ｽﾀｯｸﾁｬﾝ CATCH", 1, 0});
}
inline void border(int x, int y, int w, int h, int stroke, uint16_t color) {
    auto &c = frameBuffer;
    c.rect(x, y, w, stroke, color);
    c.rect(x, y + h - stroke, w, stroke, color);
    c.rect(x, y + stroke, stroke, h - 2 * stroke, color);
    c.rect(x + w - stroke, y + stroke, stroke, h - 2 * stroke, color);
}
inline Status paint(StackchanContext &ctx) {
    auto &c = frameBuffer;
    c.clear(handle, background);
    c.rect(4, 3, 312, 2, ink);
    c.rect(4, 191, 312, 2, ink);
    c.rect(4, 5, 2, 186, ghost);
    c.rect(314, 5, 2, 186, ghost);
    for (int x : xs) {
        c.rect(x - 1, 31, 2, 94, ghost);
        c.rect(x - 18, 174, 36, 2, ghost);
    }
    char score[] = "SCORE 000";
    for (int i = 8, n = game.score; i >= 6; --i, n /= 10)
        score[i] = char('0' + n % 10);
    c.label(10, 9, score, ink);
    c.label(125, 9, "CATCH", ink);
    c.label(211, 9, "MISS", ink);
    for (int i = 0; i < 3; ++i)
        c.sprite(i < game.misses ? 7 : 8, 260 + i * 16, 8, 12, 12);
    for (auto &d : game.drops)
        if (d.active) {
            for (int y : ys)
                c.rect(xs[d.spec.lane] - 6, y + 11, 12, 2, ghost);
            c.sprite(3 + d.spec.kind, xs[d.spec.lane] - 12, ys[d.step], 24, 24);
            if (d.spec.kind == bomb)
                c.label(xs[d.spec.lane] - 21, ys[d.step] + 4, "!", ink);
        }
    c.sprite(game.player, xs[game.player] - 24, 125, 48, 48);
    c.rect(xs[game.player] - 18, 174, 36, 2, ink);
    Text labels[]{"LEFT", "START", "RIGHT"};
    for (unsigned i = 0; i < 3; ++i) {
        auto color = ((i == 1) != (game.phase == Phase::playing)) ? ink : ghost;
        int x = 8 + 104 * i;
        border(x, 178, 96, 15, 1, color);
        c.label(x + 48 - int(labels[i].size) * 4, 179, labels[i], color);
    }
    if (game.phase != Phase::playing) {
        bool over = game.phase == Phase::gameOver;
        int x = over ? 66 : 82, y = over ? 54 : 61, w = 320 - x * 2, h = over ? 78 : 60;
        c.rect(x, y, w, h, background);
        border(x, y, w, h, 3, ink);
        Text title = over ? Text("GAME OVER") : Text("CATCH");
        c.label(160 - title.size * 8, y + 5, title, ink, 2);
        c.label(120, over ? 106 : 95, "TAP CENTER", ink);
    }
    return ctx.ui.miniApps.present(c);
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
