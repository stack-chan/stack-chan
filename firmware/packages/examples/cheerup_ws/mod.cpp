#include "../cheerup_ble_lite/feedback.hpp"
#include "stackchan/preferences.hpp"
#include "stackchan/websocket.hpp"

namespace {
using namespace stackchan;
cheerup::Playback playback;
cheerup::Target pose;
sc_ws_snapshot message{};
uint32_t connection{}, revision{}, elapsed{};
bool received{}, cheering{}, torque{}, opened{};
float yaw{}, pitch{};

Status resetConnection(StackchanContext& ctx) {
    playback.stop(ctx, false);
    received = cheering = false;
    yaw = pitch = 0;
    revision = 0;
    if (!torque)
        return Status::ok({});
    auto result = ctx.motion.setTorque(false);
    if (result.isOk())
        torque = false;
    return result;
}
Status start(StackchanContext& ctx) {
    static PreferenceBuffer<SC_WS_URL_LIMIT> preference;
    Text url{"ws://192.168.7.112:8080"};
    if (Preference::get("cheerup", "wsUrl", preference).isOk() && preference.header.kind == SC_PREF_TEXT)
        url = preference.text();
    auto socket = websocket::open(url);
    if (socket.isErr())
        return socket;
    opened = true;
    auto timer = ctx.lifecycle.schedule(20);
    if (timer.isErr()) {
        websocket::close();
        opened = false;
    }
    return timer;
}
void messageReceived() {
    auto data = JsonView::parse(message.text, message.length);
    cheerup::Target target;
    if (!data.field("yaw").number(target.yaw) || !data.field("pitch").number(target.pitch))
        return;
    target.cheer = data.field("hooray").equals("true");
    target.emotion = cheerup::emotion(data.field("emotion"));
    pose = target;
    received = true;
}
void apply(StackchanContext& ctx) {
    yaw = .5f * yaw + .5f * pose.yaw;
    pitch = .5f * pitch + .5f * pose.pitch;
    if (torque)
        ctx.motion.setPose({yaw, pitch, 0, .1f});
    if (pose.emotion >= 0)
        ctx.face.setEmotion(Emotion(pose.emotion));
    if (pose.cheer && !cheering && !playback.clip.bytes)
        playback.start(ctx);
    cheering = pose.cheer;
}
Status stop(StackchanContext& ctx) {
    ctx.lifecycle.cancelTimer();
    auto release = resetConnection(ctx);
    connection = 0;
    opened = false;
    auto closed = websocket::close();
    return release.isErr() ? release : closed;
}
Status tick(StackchanContext& ctx) {
    if (!opened)
        return Status::ok({});
    auto result = websocket::snapshot(message);
    if (result.isErr()) {
        stop(ctx);
        return result;
    }
    if (connection && (!message.connected || connection != message.connection)) {
        if (resetConnection(ctx).isErr())
            return ctx.lifecycle.schedule(20);
        connection = 0;
    }
    if (message.connected) {
        if (!connection) {
            connection = message.connection;
            elapsed = 0;
        }
        if (!torque)
            torque = ctx.motion.setTorque(true).isOk();
        if (message.revision && message.revision != revision) {
            revision = message.revision;
            messageReceived();
        }
        elapsed += 20;
        if (elapsed >= 200) {
            elapsed = 0;
            if (received)
                apply(ctx);
        }
        playback.pump(ctx);
    }
    auto timer = ctx.lifecycle.schedule(20);
    if (timer.isErr())
        stop(ctx);
    return timer;
}
constexpr Mod mod{nullptr, start, nullptr, stop, nullptr, tick};
} // namespace
STACKCHAN_MOD(mod)
