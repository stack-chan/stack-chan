#include "jump.hpp"
#include <cassert>
#include <cstring>

namespace {
unsigned frames{}, scheduled{}, uploaded{};
int spriteY = 0, lastSlot = -1;
bool overlay{};
}
extern "C" int32_t stackchan_call(uint32_t op, void* bytes, uint32_t length) {
    switch (op) {
    case SC_MINI_APP_REGISTER: {
        const auto& app = *static_cast<const sc_mini_app*>(bytes);
        assert(app.handle == jump::handle && !std::strcmp(app.id,"sample.stackchan-jump"));
        return SC_OK;
    }
    case SC_MINI_APP_SPRITE: {
        const auto& sprite = *static_cast<const stackchan::MiniAppSprite<32,32>*>(bytes);
        assert(length == sizeof(sprite) && sprite.header.slot == uploaded++);
        unsigned visible = 0;
        for (uint16_t color : sprite.pixels) visible += color != sprite.header.transparent;
        assert(visible && visible < 1024);
        return SC_OK;
    }
    case SC_MINI_APP_CANVAS: {
        const auto& canvas = *static_cast<const stackchan::MiniAppCanvas<80>*>(bytes);
        assert(length == sizeof(canvas.header) + canvas.header.count*sizeof(sc_mini_draw));
        assert(canvas.header.count < 80);
        overlay = false;
        int sprites = 0;
        for (unsigned i=0; i<canvas.header.count; ++i) {
            const auto& cmd = canvas.commands[i];
            if (cmd.kind == SC_MINI_SPRITE) {
                ++sprites;
                assert(cmd.x==48 && cmd.width==32 && cmd.height==32);
                lastSlot=cmd.sprite;
                spriteY=cmd.y;
            } else if (cmd.sprite == 230 && cmd.width == 320 && cmd.height == 196) overlay = true;
        }
        assert(sprites == 1);
        ++frames;
        return SC_OK;
    }
    case SC_MINI_APP_SCHEDULE_FRAME: {
        auto& timer = *static_cast<const sc_mini_frame_timer*>(bytes);
        assert(timer.handle == jump::handle && timer.delay_ms == 40);
        ++scheduled;
        return SC_OK;
    }
    default: return SC_INVALID;
    }
}
int main() {
    stackchan::StackchanContext ctx;
    assert(jump::setup(ctx).isOk() && jump::create(ctx,jump::handle).isOk());
    assert(uploaded==8 && spriteY==146 && lastSlot==0 && frames==1 && scheduled==1);
    assert(jump::touch(ctx,40,150).isOk() && lastSlot==4);
    for (unsigned i=0; i<10; ++i) jump::frame(ctx,jump::handle);
    assert(spriteY==91 && !jump::game.grounded);
    auto before=frames;
    jump::touch(ctx,40,150);
    assert(frames==before);
    for (unsigned i=0; i<11; ++i) jump::frame(ctx,jump::handle);
    assert(jump::game.grounded && spriteY==146);
    while (!jump::game.gameOver) jump::frame(ctx,jump::handle);
    assert(overlay && jump::game.score==0 && lastSlot>=4);
    before=scheduled;
    jump::frame(ctx,jump::handle);
    assert(scheduled==before);
    jump::touch(ctx,10,10);
    assert(!overlay && scheduled==before+1 && jump::game.obstacleX==392 && jump::game.grounded);
    jump::dispose(ctx,jump::handle);
    before=frames;
    jump::frame(ctx,jump::handle);
    jump::touch(ctx,10,10);
    assert(frames==before);

    jump::Game game;
    for (unsigned n=0; n<22; ++n) {
        const int approach = 65 - game.obstacleWidth/2 + game.speed*11;
        while (game.obstacleX>approach) game.step();
        game.touch();
        for (unsigned i=0; i<180 && !game.gameOver && game.score==n; ++i) game.step();
        assert(game.score==n+1 && !game.gameOver);
        assert(game.speed == (n+1>=16 ? 8 : 4+int((n+1)/4)));
    }
}
