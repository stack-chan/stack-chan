#include "stackchan/mod.hpp"
#include "stackchan/usb_audio.hpp"

namespace {
using namespace stackchan;
constexpr Text key = "codex-voice:session";
StackchanContext* robot{};
bool active{}, activated{}, listening{};
Text errorText(sc_status error) {
    switch (error) {
    case SC_BUSY: return "USB ポートを使用中";
    case SC_LIMIT: return "USB のメモリが不足";
    case SC_IO: return "USB 通信エラー";
    case SC_INVALID: return "USB 要求が無効";
    default: return "USB会話未接続";
    }
}
void showError(Text title, sc_status error) {
    const Text reason = errorText(error);
    char message[96];
    if (title.size + 1 + reason.size > sizeof(message))
        return;
    detail::copy(message, title.data, title.size);
    message[title.size] = '\n';
    detail::copy(message + title.size + 1, reason.data, reason.size);
    robot->showBalloon({message, title.size + 1 + reason.size});
}
void reflect(const sc_remote_status& status) {
    bool next = status.state != 0 && status.state != 5;
    if (next != active && robot->ui.setDrawerButtonState(key, next).isOk())
        active = next;
}
void request(bool start) {
    if (!robot)
        return;
    const auto& session = robot->conversation.remoteSession;
    if (!activated && start) {
        auto activation = session.activate();
        if (activation.isErr()) {
            reflect({});
            showError("Codex有効化失敗", activation.error());
            return;
        }
        activated = true;
    }
    if (!activated) {
        robot->showBalloon("USB会話未接続");
        return;
    }
    auto result = start ? session.requestStart() : session.requestStop();
    if (result.isErr()) {
        if (start)
            reflect({});
        showError(start ? Text{"Codex開始失敗"} : Text{"Codex停止失敗"}, result.error());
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
