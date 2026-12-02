#include "stackchan/mod.hpp"
namespace {
using namespace stackchan;
TimelineHandle current;
WidgetHandle message;
void show(void*, MainScreenHandle screen) {
    auto label = screen.label({}, {0, 0, 100, 40}, "Ready");
    auto button = screen.button({}, {0, 50, 100, 40});
    auto timeline = screen.createTimeline(0);
    if (label.isErr() || button.isErr() || timeline.isErr())
        return;
    message = label.value();
    current = timeline.value();
    current.bindX(button.value());
    TimelineStep plan[] = {{0, 0, 180, TimelineCurve::quadEaseOut, 160},
                           {1, 45, 90, TimelineCurve::linear, 0, 180}};
    current.play(plan, 2);
}
void tapped(void*, MainScreenHandle screen, WidgetHandle) {
    auto sample = current.sample();
    const auto delayed = current.sample(1);
    if (delayed.isOk() && delayed.value().value == 90 && sample.isOk() && sample.value().running &&
        sample.value().value == 120 && current.to(0, 180).isOk())
        screen.setLabel(message, "Reverse");
}
Status open(StackchanContext& ctx) {
    auto global = ctx.ui.createTimeline(-100);
    if (global.isErr())
        return Status::err(global.error());
    auto id = global.value();
    if (id.close().isErr() || id.sample().isOk())
        return Status::err(SC_INVALID);
    MainScreen screen{};
    screen.onShow = show;
    screen.onTap = tapped;
    return ctx.ui.setMain(screen).map([](MainScreenHandle) { return Unit{}; });
}
constexpr Mod mod{nullptr, open, nullptr, nullptr};
} // namespace
STACKCHAN_MOD(mod)
