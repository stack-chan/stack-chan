#include "stackchan/mod.hpp"

namespace {
using namespace stackchan;
struct Selection {
    Text name;
    Emotion emotion = Emotion::neutral;
    float leftGaze = 0;
    bool moving = false;
};
constexpr Selection selections[]{
    {"simple"}, {"small-face"}, {"dog"}, {"image"}, {"jitome"},
    {"deal-with-it"}, {"relaxed"}, {"stackchan-demo"},
    {"stackchan-demo", Emotion::happy}, {"stackchan-demo", Emotion::sad},
    {"stackchan-demo", Emotion::angry}, {"image"}, {"image", Emotion::neutral, .5f},
    {"simple", Emotion::neutral, 0, true},
};
unsigned index;
Status show(StackchanContext& ctx) {
    const auto& s = selections[index];
    auto result = ctx.ui.setFace(s.name);
    if (result.isOk()) result = ctx.ui.setFaceMotionEnabled(s.moving);
    if (result.isOk()) result = ctx.face.setEmotion(s.emotion);
    if (result.isOk()) result = ctx.face.setGaze(Eye::left, s.leftGaze, 0);
    if (result.isOk()) result = ctx.face.setGaze(Eye::right, -s.leftGaze, 0);
    if (result.isOk()) result = ctx.face.setMouthOpen(.5f);
    return result;
}
Status next(StackchanContext& ctx) {
    index = (index + 1) % (sizeof(selections) / sizeof(*selections));
    return show(ctx);
}
constexpr Mod mod{nullptr, show, next, nullptr};
}
STACKCHAN_MOD(mod)
