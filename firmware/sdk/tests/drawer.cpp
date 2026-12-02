#include "stackchan/drawer.hpp"

namespace {
using namespace stackchan;
Status setup(StackchanContext &ctx) {
    constexpr DrawerButton actions[]{
        {1, "sing", "Sing", "microphone"},
        {2, "stop", "Stop", "close"},
    };
    return ctx.ui.setDrawerButtons(actions)
        .andThen([&](Unit) { return ctx.ui.addDrawerButton({3, "settings", "設定", "settings"}); })
        .andThen([&](Unit) { return ctx.ui.removeDrawerButton("stop"); })
        .andThen([&](Unit) { return ctx.ui.openDrawer(); });
}
Status selected(StackchanContext &ctx, uint16_t action) {
    if (action != 3)
        return Status::err(SC_INVALID);
    return ctx.face.setEmotion(Emotion::happy).andThen([&](Unit) { return ctx.ui.closeDrawer(); });
}
constexpr Mod mod{nullptr, setup, nullptr, nullptr, selected};
} // namespace
STACKCHAN_MOD(mod)
