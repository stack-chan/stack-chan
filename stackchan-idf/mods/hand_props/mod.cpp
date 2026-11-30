#include "stackchan/context.hpp"
#include "stackchan/mod_host.hpp"

namespace {
constexpr std::array animations{
    "sing", "read-book", "play-guitar", "drink-mug", "play-bongos",
    "scratch-record", "type-keyboard", "pilot-joysticks", "turn-wheel",
    "take-photo", "whisk-bowl", "paint-brush", "water-plant", "use-magnifier"
};
}

stackchan::Mod<stackchan::StackchanContext> stackchan_selected_mod() {
    using namespace stackchan;
    return {nullptr, [](StackchanContext& ctx, ModScope& scope) {
        ctx.ui.playHandProp(animations.front());
        ctx.input.touch.onTouchEnded = [&ctx, index = size_t{0}]() mutable {
            index = (index + 1) % animations.size();
            ctx.ui.playHandProp(animations[index]);
        };
        scope.own([&ctx] {
            ctx.input.touch.onTouchEnded = {};
            ctx.ui.playHandProp("");
        });
        return ModResult::ok({});
    }};
}
