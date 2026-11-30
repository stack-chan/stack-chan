#include "stackchan/mod.hpp"

namespace {
using namespace stackchan;

struct Example {
    Emotion emotion;
    Text hand, prop, effect;
};

constexpr Example examples[]{
    {Emotion::neutral, {}, {}, {}},
    {Emotion::angry, {}, {}, {}}, {Emotion::sad, {}, {}, {}},
    {Emotion::happy, {}, {}, {}}, {Emotion::sleepy, {}, {}, {}},
    {Emotion::doubtful, {}, {}, {}}, {Emotion::cold, {}, {}, {}},
    {Emotion::hot, {}, {}, {}},
    {Emotion::neutral, "rock-paper-scissors", {}, {}},
    {Emotion::neutral, "clap", {}, {}}, {Emotion::neutral, "thinking", {}, {}},
    {Emotion::neutral, {}, "sing", {}}, {Emotion::neutral, {}, "read-book", {}},
    {Emotion::neutral, {}, "play-guitar", {}}, {Emotion::neutral, {}, "drink-mug", {}},
    {Emotion::neutral, {}, "play-bongos", {}}, {Emotion::neutral, {}, "scratch-record", {}},
    {Emotion::neutral, {}, "type-keyboard", {}}, {Emotion::neutral, {}, "pilot-joysticks", {}},
    {Emotion::neutral, {}, "turn-wheel", {}}, {Emotion::neutral, {}, "take-photo", {}},
    {Emotion::neutral, {}, "whisk-bowl", {}}, {Emotion::neutral, {}, "paint-brush", {}},
    {Emotion::neutral, {}, "water-plant", {}}, {Emotion::neutral, {}, "use-magnifier", {}},
    {Emotion::neutral, {}, {}, "heart"}, {Emotion::neutral, {}, {}, "angry"},
    {Emotion::neutral, {}, {}, "sweat"}, {Emotion::neutral, {}, {}, "tear"},
    {Emotion::neutral, {}, {}, "sleepy"}, {Emotion::neutral, {}, {}, "gloom"},
    {Emotion::neutral, {}, {}, "thinking"}, {Emotion::neutral, {}, {}, "idea"},
    {Emotion::neutral, {}, {}, "listening"}, {Emotion::neutral, {}, {}, "surprised"},
    {Emotion::neutral, {}, {}, "blush"}, {Emotion::neutral, {}, {}, "shiver"},
    {Emotion::happy, "clap", "play-bongos", "heart"},
};

unsigned selected;
Status show(StackchanContext& ctx) {
    const auto& example = examples[selected];
    auto result = ctx.face.setEmotion(example.emotion);
    if (result.isOk()) result = ctx.ui.setHandAnimation(example.hand);
    if (result.isOk()) result = ctx.ui.playHandProp(example.prop);
    if (result.isOk())
        result = example.effect.size ? ctx.ui.addEffect(example.effect) : ctx.ui.removeEffect();
    return result;
}
Status next(StackchanContext& ctx) {
    selected = (selected + 1) % (sizeof(examples) / sizeof(*examples));
    return show(ctx);
}
constexpr Mod mod{nullptr, show, next, nullptr};
}
STACKCHAN_MOD(mod)
