#include "stackchan/mod.hpp"
namespace {
using namespace stackchan;
WidgetHandle message;
void show(void*, MainScreenHandle s) {
    auto label = s.label({}, {0, 0, 100, 24}, "Ready");
    if (label.isOk())
        message = label.value();
    s.button({}, {0, 30, 100, 24});
    s.slider({}, {0, 60, 100, 36}, 50);
    s.scrollRegion({}, {0, 100, 100, 90}, true);
}
void tapped(void*, MainScreenHandle s, WidgetHandle) {
    s.setLabel(message, "Hello!");
    s.schedule(40);
}
void timeout(void*, MainScreenHandle s) {
    s.setLabel(message, "Elapsed");
}
void scroll(void*, MainScreenHandle s, int delta) {
    if (delta == -9)
        s.setLabel(message, "Scroll");
}
void slide(void*, MainScreenHandle s, WidgetHandle node, unsigned percent, bool released) {
    if (node.session == s.session && node.id == 3 && percent == 75)
        s.setLabel(message, released ? Text{"Released"} : Text{"Draft"});
}
Status open(StackchanContext& ctx) {
    MainScreen view{};
    view.onShow = show;
    view.onTap = tapped;
    view.onTimeout = timeout;
    view.onPixelScroll = scroll;
    view.onSlide = slide;
    auto result = ctx.ui.setMain(view);
    return result.isOk() ? Status::ok({}) : Status::err(result.error());
}
constexpr Mod mod{nullptr, open, open, nullptr};
} // namespace
STACKCHAN_MOD(mod)
