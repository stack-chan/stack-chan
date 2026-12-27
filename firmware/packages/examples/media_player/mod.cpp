#include "controls.hpp"
#include "players.hpp"
#include "xml/yxml.c"

namespace media_suite {
Controls controls;
Status setup(StackchanContext& ctx) {
    auto players = registerPlayers(ctx);
    return players.isErr() ? players : controls.install(ctx);
}
Status advance(StackchanContext& ctx) {
    auto delay = advancePlayers(ctx);
    delay = earlier(delay, controls.advance(ctx));
    return delay ? ctx.lifecycle.schedule(delay) : Status::ok({});
}
Status select(StackchanContext& ctx, uint16_t action, Text value) {
    if (action != volumeAction)
        return Status::err(SC_INVALID);
    auto saved = controls.select(ctx, value);
    if (saved.isErr())
        return saved;
    return radioActive() ? radio.setVolume(1) : podcast_player::player.setVolume(1);
}
Status toggle(StackchanContext& ctx, uint16_t action) {
    return action == lookAction ? controls.toggle(ctx) : Status::err(SC_INVALID);
}
Status close(StackchanContext& ctx) {
    auto players = closePlayers(ctx);
    auto released = controls.close(ctx);
    return players.isErr() ? players : released;
}
constexpr Mod mod{.onContextCreated = setup,
                  .onClose = close,
                  .onDrawerAction = toggle,
                  .onTimer = advance,
                  .onMiniAppCreate = create,
                  .onMiniAppDispose = dispose,
                  .onDrawerSelection = select};
} // namespace media_suite
STACKCHAN_MOD(media_suite::mod)
