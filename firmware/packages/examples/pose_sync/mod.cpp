#include "stackchan/json_view.hpp"
#include "stackchan/mod.hpp"

namespace {
using namespace stackchan;
constexpr DrawerChoices<3> roles{
    {{1, "pose-sync:mode", "Pose Sync", ""}, SC_DRAWER_CHOICE, 0, 3, "stopped"},
    {{"stopped", "Stop", 0, 0}, {"leader", "Leader", 0, 0}, {"follower", "Follower", 0, 0}}};
LocalPeerSession session;
bool ownsMotion{}, sending{};
sc_peer_message message{.type = "pose"};

// Radians with four fractional digits, without bringing printf into Wasm.
char* angle(char* p, float value) {
    if (value < 0) {
        *p++ = '-';
        value = -value;
    }
    unsigned scaled = unsigned(value * 10000 + .5f);
    *p++ = char('0' + scaled / 10000);
    *p++ = '.';
    for (unsigned divisor = 1000; divisor; divisor /= 10)
        *p++ = char('0' + scaled / divisor % 10);
    return p;
}
bool valid(float value) { return value >= -3.142f && value <= 3.142f; }

Status stop(StackchanContext& ctx) {
    sending = false;
    ctx.lifecycle.cancelTimer();
    auto closed = session.close();
    if (ownsMotion) {
        auto released = ctx.motion.setTorque(false);
        if (released.isErr())
            return released;
        ownsMotion = false;
    }
    return closed.isOk() ? Status::ok({}) : Status::err(SC_IO);
}
Status failed(StackchanContext& ctx) {
    auto stopped = stop(ctx);
    return stopped.isErr() ? stopped : ctx.ui.showBalloon("Pose Sync: 停止しました");
}
void receive(const sc_peer_message& m, void* context) {
    unsigned n = 0;
    while (n < sizeof(m.payload) && m.payload[n])
        ++n;
    auto pose = JsonView::parse(m.payload, n);
    float y, p;
    if (!pose.uniqueAsciiIdentifier("y").number(y) || !pose.uniqueAsciiIdentifier("p").number(p) ||
        !valid(y) || !valid(p))
        return;
    auto& ctx = *static_cast<StackchanContext*>(context);
    if (ctx.motion.setPose({y, p, 0, .1f}).isErr())
        failed(ctx);
}
Status tick(StackchanContext& ctx) {
    if (!sending)
        return Status::ok({});
    auto pose = ctx.motion.getPose();
    if (pose.isErr() || !valid(pose.value().yaw) || !valid(pose.value().pitch))
        return failed(ctx);
    char* p = message.payload;
    detail::copy(p, "{\"y\":", 5);
    p = angle(p + 5, pose.value().yaw);
    detail::copy(p, ",\"p\":", 5);
    p = angle(p + 5, pose.value().pitch);
    detail::copy(p, ",\"r\":0}", 8);
    if (session.broadcast(message).isErr())
        return failed(ctx);
    return ctx.lifecycle.schedule(100).isOk() ? Status::ok({}) : failed(ctx);
}
Status selectRole(StackchanContext& ctx, uint16_t id, Text value) {
    if (id != 1)
        return Status::err(SC_INVALID);
    auto stopped = stop(ctx);
    if (stopped.isErr())
        return stopped;
    bool leader = value.size == 6 && !__builtin_memcmp(value.data, "leader", 6);
    if (!leader && !(value.size == 8 && !__builtin_memcmp(value.data, "follower", 8)))
        return ctx.ui.hideBalloon();
    constexpr sc_peer_open tx{"tech.stackchan.examples.pose-sync", "pose-sync-leader"};
    constexpr sc_peer_open rx{"tech.stackchan.examples.pose-sync", "pose-sync-follower"};
    auto opened = ctx.connectivity.localPeer.open(leader ? tx : rx);
    if (opened.isErr())
        return failed(ctx);
    session = opened.value();
    ownsMotion = true;
    if (leader) {
        if (ctx.motion.beginPoseSensing().isErr() || ctx.lifecycle.schedule(100).isErr())
            return failed(ctx);
        sending = true;
    } else if (ctx.motion.setTorque(true).isErr() || session.subscribe("pose", receive, &ctx).isErr()) {
        return failed(ctx);
    }
    return ctx.ui.hideBalloon();
}
Status start(StackchanContext& ctx) { return ctx.ui.addDrawerItem(roles); }
constexpr Mod mod{.onContextCreated = start, .onClose = stop, .onTimer = tick, .onDrawerSelection = selectRole};
} // namespace
STACKCHAN_MOD(mod)
