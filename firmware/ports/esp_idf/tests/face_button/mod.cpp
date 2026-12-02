#include "stackchan/mod.hpp"

namespace {
using namespace stackchan;
uint32_t token{};
Status create(StackchanContext& ctx) {
    auto handle = ctx.ui.addFaceButton({0, 88, 168, 144, 40, 0x21a8, 0x134e, 0xffff, "押して話す"});
    if (handle.isErr())
        return Status::err(handle.error());
    token = handle.value();
    return ctx.face.setEmotion(Emotion::neutral);
}
Status press(StackchanContext& ctx, uint32_t handle, bool held) {
    if (handle != token)
        return Status::err(SC_INVALID);
    return ctx.face.setEmotion(held ? Emotion::happy : Emotion::neutral);
}
Status close(StackchanContext& ctx) {
    return ctx.ui.removeFaceButton(token);
}
constexpr Mod mod{.onContextCreated = create, .onClose = close, .onFaceButton = press};
} // namespace
STACKCHAN_MOD(mod)
