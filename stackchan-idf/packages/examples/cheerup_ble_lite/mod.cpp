#include "feedback.hpp"
#include "stackchan/stk_ble.hpp"
namespace {
using namespace stackchan;
using cheerup::emotion;
using cheerup::Target;
cheerup::Playback playback;
Target pose;
uint32_t connection{}, revision{}, motionMs{};
bool received{}, wasCheering{};
float yaw{}, pitch{};
Status opened(StackchanContext& ctx) {
    auto result = stkBle::open();
    return result.isErr() ? result : ctx.lifecycle.schedule(100);
}
Status tick(StackchanContext& ctx) {
    if (!motionMs) {
        auto next = stkBle::read();
        if (next.isErr())
            return Status::err(next.error());
        const auto& msg = next.value();
        if (msg.connection != connection) {
            connection = msg.connection;
            revision = 0;
            received = wasCheering = false;
            yaw = pitch = 0;
            ctx.motion.setTorque(connection != 0);
        }
        if (connection && msg.length && msg.length < sizeof(msg.json) && msg.revision != revision) {
            revision = msg.revision;
            auto data = JsonView::parse(msg.json, msg.length);
            Target value;
            if (data.field("yaw").number(value.yaw) && data.field("pitch").number(value.pitch)) {
                value.emotion = emotion(data.field("emotion"));
                value.cheer = data.field("hooray").equals("true");
                pose = value;
                received = true;
            }
        }
        if (connection && received) {
            yaw = (yaw + pose.yaw) * .5f;
            pitch = (pitch + pose.pitch) * .5f;
            ctx.motion.setPose({yaw, pitch, 0, .1f});
            if (pose.emotion >= 0)
                ctx.face.setEmotion(Emotion(pose.emotion));
            if (pose.cheer && !wasCheering && !playback.clip.bytes)
                playback.start(ctx);
            wasCheering = pose.cheer;
        }
    }
    playback.pump(ctx);
    unsigned delay = playback.clip.bytes ? 20 : 100 - motionMs;
    motionMs = (motionMs + delay) % 100;
    return ctx.lifecycle.schedule(delay);
}
Status closed(StackchanContext& ctx) {
    playback.stop(ctx, false);
    ctx.motion.setTorque(false);
    ctx.lifecycle.cancelTimer();
    return stkBle::close();
}
constexpr Mod mod{nullptr, opened, nullptr, closed, nullptr, tick};
} // namespace
STACKCHAN_MOD(mod)
