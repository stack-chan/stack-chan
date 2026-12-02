#include "stackchan/mod.hpp"

namespace {
using namespace stackchan;
Status start(StackchanContext& ctx) {
    return ctx.showBalloon("CRC fixture executed");
}
constexpr Mod mod{nullptr, start, nullptr, nullptr};
} // namespace
STACKCHAN_MOD(mod)
