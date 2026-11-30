#include "stackchan/mod.hpp"
#include "stackchan/usb_audio.hpp"

namespace {
using namespace stackchan;
constexpr Text key = "codex-voice:session";
StackchanContext* robot{};
bool active{}, activated{}, listening{};
void reflect(const sc_remote_status& status) {
    bool next = status.state != 0 && status.state != 5;
    if (next != active && robot->ui.setDrawerButtonState(key, next).isOk())
        active = next;
}
void request(bool start) {
    if (!robot)
        return;
    const auto& session = robot->conversation.remoteSession;
    if (!activated && start)
        activated = session.activate().isOk();
    if (!activated) {
        robot->showBalloon(start ? Text{"Codex有効化失敗\nUSB会話未接続"} : Text{"USB会話未接続"});
        return;
    }
    auto result = start ? session.requestStart() : session.requestStop();
    if (result.isErr()) {
        robot->showBalloon(start ? Text{"Codex開始失敗\nUSB会話未接続"}
                                 : Text{"Codex停止失敗\nUSB会話未接続"});
        return;
    }
    reflect(result.value());
    robot->hideBalloon();
}
void gesture(const InputEvent& event) {
    if (event.code == SC_FORWARD_SWIPE)
        request(true);
    else if (event.code == SC_BACKWARD_SWIPE)
        request(false);
}
Status start(StackchanContext& ctx) {
    robot = &ctx;
    auto result =
        ctx.ui.addDrawerItem({{1, "codex-voice:session", "Codex会話", ""}, SC_DRAWER_TOGGLE, 0, 0, {}});
    if (result.isErr())
        return result;
    activated = ctx.conversation.remoteSession.activate().isOk();
    auto& panel = ctx.input.touchPanel;
    auto available = panel.available();
    if (available.isOk() && available.value())
        listening = panel.subscribe(gesture).isOk();
    return ctx.lifecycle.schedule(1);
}
Status action(StackchanContext&, uint16_t id) {
    if (id == 1)
        request(!active);
    return Status::ok({});
}
Status poll(StackchanContext& ctx) {
    if (activated) {
        auto result = usb::AudioDock{}.poll();
        auto state = ctx.conversation.remoteSession.status();
        if (result.isOk() && state.isOk())
            reflect(state.value());
    }
    return ctx.lifecycle.schedule(activated ? 1 : 100);
}
Status close(StackchanContext& ctx) {
    if (listening)
        ctx.input.touchPanel.unsubscribe(gesture);
    ctx.lifecycle.cancelTimer();
    ctx.ui.removeDrawerButton(key);
    auto closed = activated ? ctx.conversation.remoteSession.deactivate() : Status::ok({});
    robot = nullptr;
    active = listening = activated = false;
    return closed;
}
constexpr Mod mod{nullptr, start, nullptr, close, action, poll};
} // namespace
STACKCHAN_MOD(mod)
