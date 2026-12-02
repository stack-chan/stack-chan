#include "stackchan/mod.hpp"

namespace {
using namespace stackchan;

Status setup(StackchanContext& ctx) {
    return ctx.showBalloon("Hello from a MOD!");
}

constexpr Mod mod{nullptr, setup};
} // namespace
STACKCHAN_MOD(mod)
