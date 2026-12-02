#include "stackchan/mod.hpp"

namespace {
using namespace stackchan;
constexpr Text animations[] = {
    "sing", "read-book", "play-guitar", "drink-mug", "play-bongos",
    "scratch-record", "type-keyboard", "pilot-joysticks", "turn-wheel",
    "take-photo", "whisk-bowl", "paint-brush", "water-plant", "use-magnifier"
};
size_t selection;
Status setup(StackchanContext& ctx) {
    selection = 0;
    return ctx.ui.playHandProp(animations[selection]);
}
Status touch(StackchanContext& ctx) {
    selection = (selection + 1) % (sizeof(animations) / sizeof(*animations));
    return ctx.ui.playHandProp(animations[selection]);
}
Status close(StackchanContext& ctx) { return ctx.ui.playHandProp(""); }
constexpr Mod mod{nullptr, setup, touch, close};
}
STACKCHAN_MOD(mod)
