#include "stackchan/mod.hpp"

using namespace stackchan;
namespace {
constexpr DrawerChoices<2> face{{{2, "face", "Face", ""}, SC_DRAWER_CHOICE, 0, 2, "normal"},
                                {{"normal", "Normal", 0, 0}, {"side", "Side", 0, 0}}};
constexpr DrawerChoices<2> color{{{3, "ink", "Color Scheme", ""}, SC_DRAWER_SWATCH, 0, 2, "light"},
                                 {{"light", "Light", 0xffff, 1}, {"dark", "Dark", 0, 1}}};
constexpr DrawerItem follow{{4, "follow", "Look Around", ""}, SC_DRAWER_TOGGLE, 0, 0, ""};
Status start(StackchanContext& ctx) {
    return ctx.ui.addDrawerButton({1, "plain", "Play", "play"})
        .andThen([&](Unit) { return ctx.ui.addDrawerItem(face); })
        .andThen([&](Unit) { return ctx.ui.addDrawerItem(color); })
        .andThen([&](Unit) { return ctx.ui.addDrawerItem(follow); })
        .andThen([&](Unit) { return ctx.ui.openDrawer(); });
}
Status action(StackchanContext& ctx, uint16_t id) {
    if (id == 4)
        return ctx.ui.setDrawerButtonState("follow", true);
    return ctx.ui.addDrawerButton({1, "plain", "Play again", "play"});
}
Status select(StackchanContext&, uint16_t id, Text value) {
    if (id == 2 && value.size == 4 && !__builtin_memcmp(value.data, "side", 4))
        return Status::ok({});
    if (id == 3 && value.size == 4 && !__builtin_memcmp(value.data, "dark", 4))
        return Status::ok({});
    return Status::err(SC_INVALID);
}
constexpr Mod definition{.onContextCreated = start, .onDrawerAction = action, .onDrawerSelection = select};
} // namespace
STACKCHAN_MOD(definition)
