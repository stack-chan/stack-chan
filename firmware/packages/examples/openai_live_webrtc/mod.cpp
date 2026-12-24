#include "wake_listening.hpp"
#include <stackchan/balloon.hpp>
#include <stackchan/drawer.hpp>
#include <stackchan/webrtc_conversation.hpp>
#ifdef STACKCHAN_LIVE_DECISIONS
#include "decision_mode.hpp"
#endif

namespace {
using namespace stackchan;
constexpr char session[] = "openai-live:session";
constexpr char microphone[] = "openai-live:mute";
constexpr char wakeKey[] = "openai-live:wake";
constexpr DrawerItem wakeItem{{3, "openai-live:wake", "ウェイクワード待機", ""}, SC_DRAWER_TOGGLE, 0, 0, {}};
live::WakeListening wake;
bool hasWake{}, wakeEnabled{};
constexpr DrawerItem buttons[]{
    {{1, "openai-live:session", "OpenAI 会話", ""}, SC_DRAWER_TOGGLE, 0, 0, {}},
    {{2, "openai-live:mute", "マイクミュート", ""}, SC_DRAWER_TOGGLE, 0, 0, {}},
};
constexpr Text messages[]{"OpenAI 会話を終了しました",
                          "OpenAI に接続中",
                          "OpenAI 会話中",
                          "会話を終了中",
                          "API キーを設定してください",
                          "会話エラー。もう一度開始してください"};
constexpr sc_live_options options{"gpt-live-1.2", "gpt-6-luna", "harema",
                                  "日本語で短く自然に会話してください。", 10};
sc_live_status previous{};
uint64_t hideNoticeAt{};
#ifdef STACKCHAN_LIVE_DECISIONS
live::DecisionMode reactions;
constexpr sc_live_subscribed_options subscribed{options, live::decisions};
voice::LiveSession conversation{subscribed};
#else
voice::LiveSession conversation{options};
#endif
uint32_t mouth{};
bool active(uint32_t state) {
    return state >= SC_LIVE_CONNECTING && state <= SC_LIVE_CLOSING;
}
Status setWake(StackchanContext& ctx, bool enable) {
    wakeEnabled = enable;
    ctx.ui.setDrawerButtonState(wakeKey, enable);
    if (enable)
        return Status::ok({});
    auto closed = wake.close(ctx);
    if (wake.faulted())
        ctx.ui.showBalloon("音声の解放を確認できません");
    return closed;
}
Status wakeError(StackchanContext& ctx) {
    setWake(ctx, false);
    return ctx.ui.showBalloon(wake.faulted() ? Text("音声の解放を確認できません")
                                             : Text("ウェイクワードを開始できません"));
}
Status start(StackchanContext& ctx) {
    previous = {};
    hideNoticeAt = 0;
    mouth = 0;
    if (conversation.status().isErr())
        return ctx.ui.showBalloon("OpenAI WebRTC 対応ホストが必要です");
    auto configured = live::configured();
    auto network = ctx.connectivity.network();
    hasWake = configured.isOk() && configured.value() && network.isOk();
    wakeEnabled = false;
    if (hasWake) {
        auto added = ctx.ui.addDrawerItem(wakeItem);
        if (added.isErr())
            return added;
    }
    for (const auto& item : buttons) {
        auto added = ctx.ui.addDrawerItem(item);
        if (added.isErr())
            return added;
    }
    return ctx.lifecycle.schedule(100);
}
Status render(StackchanContext& ctx, sc_live_status value) {
    if (value.state > SC_LIVE_FAILED)
        return Status::err(SC_INVALID);
    if (value.state != previous.state) {
#ifdef STACKCHAN_LIVE_DECISIONS
        if (previous.state == SC_LIVE_CONNECTED)
            reactions.reset(ctx, false);
#endif
        ctx.ui.setFaceMotionEnabled(!active(value.state));
        ctx.ui.setDrawerButtonState(session, active(value.state));
        hideNoticeAt = 0;
        if (value.state == SC_LIVE_CONNECTED || value.state == SC_LIVE_IDLE) {
            auto now = ctx.lifecycle.epochMilliseconds();
            hideNoticeAt = now.isOk() ? now.value() + 1500 : 1;
        }
        ctx.ui.showBalloon(hasWake && value.state == SC_LIVE_CONNECTED ? Text("話しかけてください")
                                                                       : messages[value.state]);
        if (hasWake && (value.state == SC_LIVE_FAILED || value.state == SC_LIVE_CONFIGURATION))
            setWake(ctx, false);
    } else if (hideNoticeAt) {
        auto now = ctx.lifecycle.epochMilliseconds();
        if (now.isErr() || now.value() >= hideNoticeAt) {
            ctx.ui.hideBalloon();
            hideNoticeAt = 0;
        }
    }
    if (value.state != previous.state || value.muted != previous.muted)
        ctx.ui.setDrawerButtonState(microphone, value.state == SC_LIVE_CONNECTED && value.muted);
    auto next = value.state == SC_LIVE_CONNECTED ? (value.reference_level + 100) / 200 : 0;
    if (next > 10)
        next = 10;
    if (next != mouth) {
        ctx.face.setMouthOpen(float(next) / 10.f);
        mouth = next;
    }
    previous = value;
    return Status::ok({});
}
Status tick(StackchanContext& ctx) {
    auto status = conversation.status();
    if (status.isErr())
        return status.error() == SC_UNAVAILABLE ? Status::ok({}) : Status::err(status.error());
    auto drawn = render(ctx, status.value());
    if (drawn.isErr())
        return drawn;
    if (wakeEnabled && !active(status.value().state)) {
        if (!wake.listening()) {
            if (wake.open(ctx).isErr())
                wakeError(ctx);
            else
                ctx.ui.showBalloon("「Hi, Stack Chan」で会話を開始");
        } else {
            const auto detected = wake.poll(ctx);
            if (detected.isErr())
                wakeError(ctx);
            else if (detected.value()) {
                if (wake.close(ctx).isErr())
                    wakeError(ctx);
                else if (conversation.start().isErr())
                    setWake(ctx, false);
            }
        }
        return ctx.lifecycle.schedule(wake.listening() ? 1 : 100);
    }
#ifdef STACKCHAN_LIVE_DECISIONS
    return ctx.lifecycle.schedule(
        reactions.tick(ctx, conversation.active() && status.value().state == SC_LIVE_CONNECTED));
#else
    return ctx.lifecycle.schedule(100);
#endif
}
Status choose(StackchanContext& ctx, uint16_t action) {
    auto status = conversation.status();
    if (status.isErr())
        return Status::err(status.error());
    const auto value = status.value();
    if (hasWake && action == 3) {
        if (wake.faulted())
            return ctx.ui.showBalloon("音声の解放を確認できません");
        return setWake(ctx, !wakeEnabled);
    }
    if (action == 1) {
        bool ending = active(value.state);
        if (ending && !conversation.active())
            return Status::ok({});
        if (hasWake) {
            auto released = ending ? setWake(ctx, false) : wake.close(ctx);
            if (released.isErr() || wake.faulted())
                return ctx.ui.showBalloon("音声の解放を確認できません");
        }
        auto changed = ending ? conversation.close() : conversation.start();
        if (changed.isErr() && changed.error() == SC_BUSY)
            return Status::ok({});
        const uint32_t state = changed.isErr() ? SC_LIVE_FAILED
                               : ending        ? SC_LIVE_CLOSING
                                               : SC_LIVE_CONNECTING;
        return render(ctx, {state, 0, 0, 0});
    } else if (action == 2 && value.state == SC_LIVE_CONNECTED && !value.pending_mute) {
        conversation.mute(!value.muted);
    } else if (hasWake && action == 2 && !active(value.state) && wakeEnabled) {
        setWake(ctx, false);
    }
    return ctx.ui.setDrawerButtonState(microphone, value.state == SC_LIVE_CONNECTED && value.muted);
}
Status close(StackchanContext& ctx) {
#ifdef STACKCHAN_LIVE_DECISIONS
    reactions.reset(ctx, true);
#endif
    ctx.lifecycle.cancelTimer();
    ctx.ui.hideBalloon();
    hideNoticeAt = 0;
    if (hasWake) {
        setWake(ctx, false);
        ctx.ui.removeDrawerButton(wakeKey);
    }
    conversation.close();
    ctx.ui.setFaceMotionEnabled(true);
    ctx.face.setMouthOpen(0);
    ctx.ui.removeDrawerButton(session);
    ctx.ui.removeDrawerButton(microphone);
    return Status::ok({});
}
constexpr Mod mod{nullptr, start, nullptr, close, choose, tick};
} // namespace
STACKCHAN_MOD(mod)
