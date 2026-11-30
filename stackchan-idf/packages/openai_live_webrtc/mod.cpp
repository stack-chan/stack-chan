#include <stackchan/balloon.hpp>
#include <stackchan/drawer.hpp>
#include <stackchan/live.hpp>
#ifdef STACKCHAN_LIVE_DECISIONS
#include "decision_mode.hpp"
#endif

namespace {
using namespace stackchan;
constexpr char session[] = "openai-live:session";
constexpr char microphone[] = "openai-live:mute";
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
constexpr sc_live_options options{"gpt-live-1", "gpt-6-luna", "marin", "日本語で短く自然に会話してください。",
                                  10};
sc_live_status previous{};
#ifdef STACKCHAN_LIVE_DECISIONS
live::DecisionMode reactions;
constexpr sc_live_subscribed_options subscribed{options, live::decisions};
#endif
uint32_t mouth{};
bool active(uint32_t state) {
    return state >= SC_LIVE_CONNECTING && state <= SC_LIVE_CLOSING;
}
Status start(StackchanContext& ctx) {
    previous = {};
    mouth = 0;
    if (live::status().isErr())
        return ctx.ui.showBalloon("OpenAI WebRTC 対応ホストが必要です");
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
        ctx.ui.showBalloon(messages[value.state]);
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
    auto status = live::status();
    if (status.isErr())
        return status.error() == SC_UNAVAILABLE ? Status::ok({}) : Status::err(status.error());
    auto drawn = render(ctx, status.value());
    if (drawn.isErr())
        return drawn;
#ifdef STACKCHAN_LIVE_DECISIONS
    return ctx.lifecycle.schedule(reactions.tick(ctx, status.value().state == SC_LIVE_CONNECTED));
#else
    return ctx.lifecycle.schedule(100);
#endif
}
Status choose(StackchanContext& ctx, uint16_t action) {
    auto status = live::status();
    if (status.isErr())
        return Status::err(status.error());
    const auto value = status.value();
    if (action == 1) {
        bool ending = active(value.state);
#ifdef STACKCHAN_LIVE_DECISIONS
        auto changed = ending ? live::close() : live::open(subscribed);
#else
        auto changed = ending ? live::close() : live::open(options);
#endif
        if (changed.isErr() && changed.error() == SC_BUSY)
            return Status::ok({});
        const uint32_t state = changed.isErr() ? SC_LIVE_FAILED
                               : ending        ? SC_LIVE_CLOSING
                                               : SC_LIVE_CONNECTING;
        return render(ctx, {state, 0, 0, 0});
    } else if (action == 2 && value.state == SC_LIVE_CONNECTED && !value.pending_mute) {
        live::mute(!value.muted);
    }
    return ctx.ui.setDrawerButtonState(microphone, value.state == SC_LIVE_CONNECTED && value.muted);
}
Status close(StackchanContext& ctx) {
#ifdef STACKCHAN_LIVE_DECISIONS
    reactions.reset(ctx, true);
#endif
    ctx.lifecycle.cancelTimer();
    live::close();
    ctx.ui.setFaceMotionEnabled(true);
    ctx.face.setMouthOpen(0);
    ctx.ui.removeDrawerButton(session);
    ctx.ui.removeDrawerButton(microphone);
    return Status::ok({});
}
constexpr Mod mod{nullptr, start, nullptr, close, choose, tick};
} // namespace
STACKCHAN_MOD(mod)
