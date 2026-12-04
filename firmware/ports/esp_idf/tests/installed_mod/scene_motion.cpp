#include "gaze_tracking.hpp"
#include "installed_scene.hpp"
#include "stackchan/mod_abi.h"
#include <cassert>

using namespace stackchan;
namespace {
struct Motion final : robot_io::Motion, motion::Gaze {
    bool sampled{}, leased{};
    unsigned acquired{}, detached{}, commands{};
    robot_io::Rotation last{};
    double seconds{};
    bool sceneUsesSamples() const override { return sampled; }
    bool setTorque(bool) override { return true; }
    bool setPose(robot_io::Pose pose, double duration) override {
        assert(leased);
        last = pose.rotation;
        seconds = duration;
        ++commands;
        return true;
    }
    std::optional<robot_io::Pose> getPose() override { return robot_io::Pose{}; }
    void detach() override { ++detached; }
    bool lookAt(motion::Point) override { return false; }
    void lookAway() override {}
    bool beginTemporary() override {
        assert(!leased);
        ++acquired;
        leased = true;
        return true;
    }
    bool temporaryPose(robot_io::Rotation pose, double duration) override {
        return setPose({pose}, duration);
    }
    bool endTemporary() override {
        assert(leased);
        leased = false;
        return true;
    }
    void reset() override { leased = false; }
};

int64_t now() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

sc_scene_start cue(uint8_t curve) {
    sc_scene_start request{};
    request.resource_mask = SC_SCENE_WIRE_NECK;
    request.duration_ms = 1000;
    request.segment_count = 1;
    request.segments[0] = {0, 1000, .5f, SC_SCENE_YAW, scene_core::SC_TRACK_POS_ABS, curve};
    return request;
}
} // namespace

void sceneMotionContract(StackchanContext& context) {
    Motion motion;
    const auto previousMotion = context.motion;
    const auto previousGaze = context.gaze;
    context.motion = &motion;
    context.gaze = &motion;
    {
        InstalledScene scene(context);
        auto invalid = cue(UINT8_MAX);
        assert(scene.start(invalid, 1) == SC_INVALID && !motion.acquired);
        auto native = cue(scene_core::SC_CURVE_NATIVE);
        assert(scene.start(native, 1) == SC_OK);
        const auto t = now();
        scene.tick(t + 20);
        assert(motion.commands == 1 && motion.last.y == .5 && motion.seconds > .8);
        scene.tick(t + 600);
        assert(motion.commands == 1);
        auto replacement = cue(scene_core::SC_CURVE_NATIVE);
        replacement.segments[0].track = SC_SCENE_PITCH;
        assert(scene.start(replacement, 1) == SC_BUSY && !replacement.id && motion.commands == 1);
        assert(!scene.cancel(native.id, 99));
        assert(scene.owns(SC_SCENE_WIRE_NECK));
        assert(scene.cancel(native.id, 1));
        scene.tick(t + 620);
        assert(!motion.leased && scene.next()->kind == SC_SCENE_CANCELLED);
    }
    {
        InstalledScene scene(context);
        motion.commands = 0;
        auto staggered = cue(scene_core::SC_CURVE_NATIVE);
        staggered.segment_count = 2;
        staggered.segments[1] = {
            200, 100, .4f, SC_SCENE_PITCH, scene_core::SC_TRACK_POS_ABS, scene_core::SC_CURVE_NATIVE};
        assert(scene.start(staggered, 1) == SC_OK);
        const auto t = now();
        scene.tick(t + 50);
        scene.tick(t + 230);
        assert(motion.commands == 2 && motion.last.y > .09 && motion.last.y < .15);
        assert(motion.last.p > .08 && motion.last.p < .2 && !motion.seconds);
    }
    {
        InstalledScene scene(context);
        motion.sampled = true;
        motion.commands = 0;
        auto pwm = cue(scene_core::SC_CURVE_NATIVE);
        assert(scene.start(pwm, 1) == SC_OK);
        const auto t = now();
        scene.tick(t + 200);
        assert(motion.commands == 1 && motion.last.y > .08 && motion.last.y < .2 && !motion.seconds);
        scene.tick(t + 1100); // No step at the exact deadline.
        assert(motion.commands == 2 && motion.last.y == .5 && !motion.leased && !motion.detached);
        assert(scene.next()->kind == SC_SCENE_COMPLETED);
        auto abort = cue(scene_core::SC_CURVE_NATIVE);
        assert(scene.start(abort, 1) == SC_OK);
        assert(scene.cancel(abort.id, 1));
        scene.tick(now());
        assert(!motion.leased && motion.detached == 1 && scene.next()->kind == SC_SCENE_CANCELLED);
    }
    context.motion = previousMotion;
    context.gaze = previousGaze;
}
