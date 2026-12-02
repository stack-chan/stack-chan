#include "stackchan/mod.hpp"

using namespace stackchan;
namespace {
constexpr DrawerChoices<2> face{{{7, "face", "Face", ""}, SC_DRAWER_CHOICE, 0, 2, "a"},
                                {{"a", "First", 0, 0}, {"b", "Second", 0, 0}}};
constexpr DrawerItem toggle{{8, "toggle", "Toggle", ""}, SC_DRAWER_TOGGLE, 0, 0, ""};
Status start(StackchanContext& ctx) {
    return ctx.ui.addDrawerItem(face)
        .andThen([&](Unit) { return ctx.ui.addDrawerItem(toggle); })
        .andThen([&](Unit) { return ctx.ui.addDrawerButton({9, "log", "None", ""}); });
}
Status action(StackchanContext& ctx, uint16_t id) {
    if (id == 8)
        return ctx.ui.setDrawerButtonState("toggle", true);
    return ctx.ui.addDrawerItem(face);
}
Status selection(StackchanContext& ctx, uint16_t id, Text value) {
    if (id != 7 || value.size != 1)
        return Status::err(SC_INVALID);
    DrawerButton result{9, "log", "?", ""};
    result.label[0] = value.data[0];
    return ctx.ui.addDrawerButton(result);
}
constexpr Mod definition{.onContextCreated = start, .onDrawerAction = action, .onDrawerSelection = selection};
} // namespace
STACKCHAN_MOD(definition)
