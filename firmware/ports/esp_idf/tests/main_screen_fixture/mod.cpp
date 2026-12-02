#include "stackchan/mod.hpp"
namespace {
using namespace stackchan;
StackchanContext* context{};
MainScreenHandle current{};
bool messagePending{};
void touch(void*, MainScreenHandle screen, uint16_t x, uint16_t) {
    if (x < 96) {
        screen.close();
        return;
    }
    if (screen.setText("Back       Hello!").isOk()) {
        messagePending = true;
        context->lifecycle.schedule(1500);
    }
}
void closed(void*) {
    if (messagePending)
        context->lifecycle.cancelTimer();
    current = {};
    messagePending = false;
}
Status open(StackchanContext& ctx) {
    context = &ctx;
    auto closedDrawer = ctx.ui.closeDrawer();
    if (closedDrawer.isErr())
        return closedDrawer;
    auto result = ctx.ui.setMain({"Back       Ready", nullptr, nullptr, nullptr, closed, touch});
    if (result.isErr())
        return Status::err(result.error());
    current = result.value();
    return Status::ok({});
}
Status start(StackchanContext& ctx) {
    auto result = ctx.ui.addDrawerButton({1, "screen", "Custom screen", "menu"});
    if (result.isOk())
        result = ctx.ui.miniApps.registerApp({1, "screen-test", "MiniApp", 1, 0});
    return result;
}
Status action(StackchanContext& ctx, uint16_t) {
    return open(ctx);
}
Status timer(StackchanContext&) {
    if (!messagePending)
        return Status::ok({});
    messagePending = false;
    return current.setText("Back       Ready");
}
Status mini(StackchanContext& ctx, uint16_t id) {
    MiniAppView view{id, "MiniApp - tap to open custom screen", {}};
    return ctx.ui.miniApps.setView(view);
}
Status miniTouch(StackchanContext& ctx, uint16_t, uint16_t) {
    return open(ctx);
}
Status dispose(StackchanContext& ctx, uint16_t) {
    return ctx.ui.showFace();
}
constexpr Mod mod{nullptr, start, open, nullptr, action, timer, mini, dispose, miniTouch};
} // namespace
STACKCHAN_MOD(mod)
