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
constexpr DrawerChoices<3> roles{
    {{1, "localPeerRole", "P2P", ""}, SC_DRAWER_CHOICE, 0, 3, "stopped"},
    {{"stopped", "停止", 0, 0}, {"sender", "送信", 0, 0}, {"receiver", "受信", 0, 0}}};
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
    auto item = ctx.ui.addDrawerItem(roles);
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
Status selectRole(StackchanContext& ctx, uint16_t id, Text value) {
    if (id != 1)
        return Status::err(SC_INVALID);
    for (unsigned i = 0; i < 3; ++i) {
        const auto& option = roles.options[i];
        if (value.size < sizeof(option.value) && !option.value[value.size] &&
            !__builtin_memcmp(value.data, option.value, value.size))
            return setRole(ctx, i + 1);
    }
    return Status::err(SC_INVALID);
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
constexpr Mod mod{
    .onContextCreated = start, .onClose = close, .onTimer = tick, .onDrawerSelection = selectRole};
} // namespace
STACKCHAN_MOD(mod)
