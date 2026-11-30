#include "stackchan/mod.hpp"
namespace {
using namespace stackchan;
WidgetHandle message;
void show(void*, MainScreenHandle s) {
    auto label = s.label({}, {0, 0, 100, 24}, "Ready");
    if (label.isOk())
        message = label.value();
    s.button({}, {0, 30, 100, 24});
}
void tapped(void*, MainScreenHandle s, WidgetHandle) {
    s.setLabel(message, "Hello!");
    s.schedule(40);
}
void timeout(void*, MainScreenHandle s) {
    s.setLabel(message, "Elapsed");
}
Status open(StackchanContext& ctx) {
    MainScreen view{};
    view.onShow = show;
    view.onTap = tapped;
    view.onTimeout = timeout;
    auto result = ctx.ui.setMain(view);
    return result.isOk() ? Status::ok({}) : Status::err(result.error());
}
constexpr Mod mod{nullptr, open, open, nullptr};
} // namespace
STACKCHAN_MOD(mod)
