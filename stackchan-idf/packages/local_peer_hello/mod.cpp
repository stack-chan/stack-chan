#include "stackchan/mod.hpp"
#include "display_text.hpp"
namespace {
using namespace stackchan;
LocalPeerSession session{};
StackchanContext* robot{};
unsigned role{}, sequence{};
sc_peer_list peers{};
sc_peer_message outgoing{};
sc_peer_open options{"tech.stackchan.examples.hello", "", "", 0};
WidgetHandle choices[3]{};
void received(const sc_peer_message& m, void*) {
    static char display[257];
    unsigned length = 0;
    while (length < sizeof(m.payload) && m.payload[length])
        ++length;
    auto safe = hello::text(m.payload, length, display);
    if (safe.size)
        robot->ui.showBalloon(safe);
}
Status start(StackchanContext& ctx) {
    robot = &ctx;
    auto item = ctx.ui.addDrawerButton({1, "localPeerRole", "P2P", ""});
    return item.isErr() ? item : ctx.ui.showBalloon("P2P: 停止");
}
[[gnu::noinline]] bool openRole(StackchanContext& ctx, uint16_t id) {
    Text name = id == 2 ? Text("stackchan-sender") : Text("stackchan-receiver");
    detail::copy(options.name, name.data, name.size);
    options.name[name.size] = 0;
    auto opened = ctx.connectivity.localPeer.open(options);
    if (opened.isErr())
        return false;
    session = opened.value();
    role = id;
    return true;
}
[[gnu::noinline]] Status receiveRole(StackchanContext& ctx) {
    if (session.subscribe("text", received).isErr())
        return Status::err(SC_LIMIT);
    return ctx.ui.showBalloon("受信機: メッセージを待っています");
}
Status setRole(StackchanContext& ctx, uint16_t id) {
    ctx.lifecycle.cancelTimer();
    session.close();
    role = 0;
    outgoing.peer.id[0] = 0;
    sequence = 1;
    if (id == 1)
        return ctx.ui.showBalloon("P2P: 停止");
    if (!openRole(ctx, id))
        return ctx.ui.showBalloon("Peer unavailable");
    if (role == 2) {
        ctx.ui.showBalloon("送信機: 受信機を探しています");
        return ctx.lifecycle.schedule(1);
    }
    return receiveRole(ctx);
}
void showChoices(void*, MainScreenHandle screen) {
    constexpr Text labels[]{"停止", "送信", "受信"};
    for (unsigned i = 0; i < 3; ++i) {
        auto row = screen.button({}, {8, int16_t(8 + 48 * i), 304, 44},
                                 role == i + 1 || (!role && !i) ? 0xbdf9 : 0xdefb);
        if (row.isErr()) {
            screen.close();
            return;
        }
        choices[i] = row.value();
        if (screen.label(choices[i], {0, 0, 304, 44}, labels[i]).isErr()) {
            screen.close();
            return;
        }
    }
}
void selectRole(void*, MainScreenHandle screen, WidgetHandle tapped) {
    for (unsigned i = 0; i < 3; ++i)
        if (choices[i].session == tapped.session && choices[i].id == tapped.id) {
            if (screen.close().isOk())
                setRole(*robot, i + 1);
            return;
        }
}
Status action(StackchanContext& ctx, uint16_t id) {
    if (id != 1)
        return Status::err(SC_INVALID);
    ctx.ui.closeDrawer();
    MainScreen hooks{};
    hooks.text = "P2P";
    hooks.onTimeout = showChoices;
    hooks.onTap = selectRole;
    auto screen = ctx.ui.setMain(hooks);
    if (screen.isErr())
        return Status::err(screen.error());
    return screen.value().schedule(1);
}
Status tick(StackchanContext& ctx) {
    if (role != 2)
        return Status::ok({});
    if (!outgoing.peer.id[0] && session.discover(peers, 1000).isOk())
        for (unsigned i = 0; i < peers.count; ++i) {
            if (!peer_detail::equal(peers.peers[i].name, "stackchan-receiver"))
                continue;
            outgoing.peer = peers.peers[i];
            detail::copy(outgoing.type, "text", 5);
            break;
        }
    if (!outgoing.peer.id[0]) {
        ctx.ui.showBalloon("送信機: 受信機が見つかりません");
        return ctx.lifecycle.schedule(2000);
    }
    {
        constexpr char prefix[] = "{\"text\":\"hello world ";
        detail::copy(outgoing.payload, prefix, sizeof(prefix) - 1);
        char digits[6];
        unsigned n = 0, v = sequence;
        do {
            digits[n++] = char('0' + v % 10);
            v /= 10;
        } while (v);
        unsigned p = sizeof(prefix) - 1;
        while (n)
            outgoing.payload[p++] = digits[--n];
        detail::copy(outgoing.payload + p, "\"}", 3);
        if (session.send(outgoing).isErr()) {
            outgoing.peer.id[0] = 0;
            ctx.ui.showBalloon("送信失敗");
            return ctx.lifecycle.schedule(2000);
        }
        sequence = sequence == 999999 ? 1 : sequence + 1;
        char status[35] = "送信: ";
        auto length = p - 9;
        detail::copy(status + 8, outgoing.payload + 9, length);
        ctx.ui.showBalloon({status, 8 + length});
    }
    return ctx.lifecycle.schedule(3000);
}
Status close(StackchanContext&) {
    session.close();
    return Status::ok({});
}
constexpr Mod mod{nullptr, start, nullptr, close, action, tick};
} // namespace
STACKCHAN_MOD(mod)
