#include "stackchan/hand_pose.hpp"
#include "tracking.hpp"
namespace {
using namespace stackchan;
LocalPeerSession session{};
StackchanContext* robot{};
uint64_t lastReceived{}, retryAt{};
bool received{}, torque{}, posePending{};
int shownEmotion = -1;
tracking::Update pending;
void message(const sc_peer_message& m, void*) {
    unsigned size = 0;
    while (size < sizeof(m.payload) && m.payload[size])
        ++size;
    if (size == sizeof(m.payload))
        return;
    tracking::Update update;
    if (!tracking::parse(m.payload, size, update))
        return;
    auto clock = robot->audio.speaker.runtime.timing();
    if (clock.isErr())
        return;
    lastReceived = clock.value().now_us;
    received = posePending = true;
    pending.yaw = update.yaw;
    pending.pitch = update.pitch;
    if (update.emotion >= 0)
        pending.emotion = update.emotion;
    if (update.hasHands) {
        pending.hands = update.hands;
        pending.hasHands = true;
    }
    if (update.hasParts) {
        pending.leftEye = update.leftEye;
        pending.rightEye = update.rightEye;
        pending.mouth = update.mouth;
        pending.hasParts = true;
    }
}
void reset(StackchanContext& ctx) {
    received = ctx.motion.setTorque(false).isErr();
    retryAt = 0;
    posePending = torque = false;
    pending = {};
    if (shownEmotion != 0) {
        ctx.face.setEmotion(Emotion::neutral);
        shownEmotion = 0;
    }
    ctx.face.setEyeOpen(Eye::left, 1);
    ctx.face.setEyeOpen(Eye::right, 1);
    ctx.face.setMouthOpen(0);
    setHandPose({});
}
Status start(StackchanContext& ctx) {
    robot = &ctx;
    sc_peer_open options{"tech.stackchan.demos.mediapipe", "stackchan-mediapipe", "", 2};
    auto result = ctx.connectivity.localPeer.open(options);
    if (result.isErr())
        return Status::ok({});
    session = result.value();
    auto sub = session.subscribe("tracking.update", message, nullptr);
    if (sub.isErr()) {
        session.close();
        return Status::ok({});
    }
    return ctx.lifecycle.schedule(100);
}
Status tick(StackchanContext& ctx) {
    if (received) {
        auto clock = ctx.audio.speaker.runtime.timing();
        if (clock.isErr() || clock.value().now_us < lastReceived ||
            clock.value().now_us - lastReceived >= 1000000) {
            reset(ctx);
            if (received)
                return ctx.lifecycle.schedule(5000);
        } else {
            if (!torque && clock.value().now_us >= retryAt) {
                torque = ctx.motion.setTorque(true).isOk();
                retryAt = clock.value().now_us + 5000000;
            }
            if (torque && posePending && ctx.motion.setPose({pending.yaw, pending.pitch, 0, .12f}).isOk())
                posePending = false;
            if (pending.emotion >= 0) {
                if (pending.emotion != shownEmotion) {
                    ctx.face.setEmotion(Emotion(pending.emotion));
                    shownEmotion = pending.emotion;
                }
                pending.emotion = -1;
            }
            if (pending.hasParts) {
                ctx.face.setEyeOpen(Eye::left, pending.leftEye);
                ctx.face.setEyeOpen(Eye::right, pending.rightEye);
                ctx.face.setMouthOpen(pending.mouth);
                pending.hasParts = false;
            }
            if (pending.hasHands) {
                setHandPose(pending.hands);
                pending.hasHands = false;
            }
        }
    }
    return ctx.lifecycle.schedule(100);
}
Status close(StackchanContext& ctx) {
    if (received)
        reset(ctx);
    ctx.lifecycle.cancelTimer();
    session.close();
    robot = nullptr;
    return Status::ok({});
}
constexpr Mod mod{nullptr, start, nullptr, close, nullptr, tick};
} // namespace
STACKCHAN_MOD(mod)
