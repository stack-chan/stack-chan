#include "../media_player/players.hpp"

namespace {
using namespace media_suite;
Status setup(StackchanContext& ctx) { return registerPlayers(ctx, false); }
Status advance(StackchanContext& ctx) {
    auto delay = advancePlayers(ctx);
    return delay ? ctx.lifecycle.schedule(delay) : Status::ok({});
}
constexpr Mod mod{.onContextCreated = setup,
                  .onClose = closePlayers,
                  .onTimer = advance,
                  .onMiniAppCreate = create,
                  .onMiniAppDispose = dispose};
}
STACKCHAN_MOD(mod)
