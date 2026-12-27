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
        assert(scene.ownsNeck());
        assert(scene.cancel(native.id, 1) && scene.ownsNeck());
        scene.tick(t + 620);
        assert(!scene.ownsNeck() && !motion.leased && scene.next()->kind == SC_SCENE_CANCELLED);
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
    {
        InstalledScene scene(context);
        motion.sampled = false;
        motion.commands = 0;
        auto longMove = cue(scene_core::SC_CURVE_NATIVE);
        longMove.duration_ms = longMove.segments[0].duration_ms = 70000;
        const auto acquired = motion.acquired;
        auto emptyNeck = longMove;
        emptyNeck.segment_count = 0;
        assert(scene.start(emptyNeck, 1, SC_SCENE_WIRE_NECK) == SC_INVALID && !emptyNeck.id);
        assert(scene.start(longMove, 1, SC_SCENE_WIRE_NECK) == SC_BUSY);
        assert(motion.acquired == acquired);
        assert(scene.start(longMove, 1) == SC_OK);
        assert(scene.start(emptyNeck, 1) == SC_INVALID);
        const auto t = now();
        scene.tick(t + 35000);
        assert(motion.commands == 1 && motion.last.y > .24 && motion.last.y < .26 && !motion.seconds);
        scene.tick(t + 71000);
        assert(!motion.leased && motion.last.y == .5 && scene.next()->kind == SC_SCENE_COMPLETED);
    }
    {
        InstalledScene scene(context);
        const auto acquired = motion.acquired;
        for (unsigned i = 0; i < scene_core::SC_SCENE_MAX_ACTIVE; ++i) {
            sc_scene_start marker{};
            marker.duration_ms = 100;
            assert(scene.start(marker, 1) == SC_OK);
        }
        auto rejected = cue(scene_core::SC_CURVE_NATIVE);
        assert(scene.start(rejected, 1) == SC_BUSY && !rejected.id && motion.acquired == acquired);
    }
    context.motion = previousMotion;
    context.gaze = previousGaze;
}

void sceneCallbackContract(StackchanContext& context) {
    auto run = [&](bool allComplete) {
        InstalledScene scene(context);
        std::array<uint32_t, scene_core::SC_SCENE_MAX_ACTIVE> ids{};
        auto nextScene = [](uint32_t duration, int32_t tag) {
            sc_scene_start request{};
            request.duration_ms = duration;
            request.event_count = 1;
            request.events[0] = {duration, tag, SC_SCENE_MARKER, 0, {}};
            return request;
        };
        for (unsigned i = 0; i < ids.size(); ++i) {
            auto request = nextScene(allComplete || i == 0 ? 100u : 10000u, -100 - int32_t(i));
            assert(scene.start(request, 1) == SC_OK);
            ids[i] = request.id;
        }
        const unsigned completed = allComplete ? ids.size() : 1;
        const auto t = now();
        scene.tick(t + 1000);
        auto first = scene.next();
        assert(first && first->kind == SC_SCENE_MARKER && first->id == ids[0] && first->tag == -100);
        auto restart = nextScene(2000, 42);
        assert(scene.start(restart, 1) == SC_OK && restart.id != ids[0]);
        for (unsigned i = 1; i < completed; ++i) {
            const auto notice = scene.next();
            assert(notice && notice->kind == SC_SCENE_MARKER && notice->id == ids[i] &&
                   notice->tag == -100 - int32_t(i));
        }
        for (unsigned i = 0; i < completed; ++i) {
            const auto notice = scene.next();
            assert(notice && notice->kind == SC_SCENE_COMPLETED && notice->id == ids[i]);
        }
        assert(!scene.next() && scene.cancel(restart.id, 1));
    };
    {
        InstalledScene scene(context);
        sc_scene_start request{};
        request.duration_ms = 100;
        request.resource_mask = SC_SCENE_WIRE_AUDIO;
        request.event_count = 2;
        request.events[0] = {0, INT32_MIN, SC_SCENE_MARKER, 0, {}};
        request.events[1] = {100, INT32_MAX, SC_SCENE_SFX, 0, {}};
        auto extraResource = request;
        extraResource.resource_mask |= SC_SCENE_WIRE_HANDS;
        assert(scene.start(extraResource, 1) == SC_INVALID && !extraResource.id);
        auto missingResource = request;
        missingResource.resource_mask = 0;
        assert(scene.start(missingResource, 1) == SC_INVALID && !missingResource.id);
        assert(scene.start(request, 1) == SC_OK);
        scene.tick(now() + 200);
        const auto marker = scene.next();
        assert(marker && marker->id == request.id && marker->kind == SC_SCENE_MARKER &&
               marker->tag == INT32_MIN);
        const auto sfx = scene.next();
        assert(sfx && sfx->id == request.id && sfx->kind == SC_SCENE_SFX && sfx->tag == INT32_MAX);
        const auto end = scene.next();
        assert(end && end->id == request.id && end->kind == SC_SCENE_COMPLETED);
        assert(!scene.next());
    }
    {
        InstalledScene scene(context);
        sc_scene_start request{};
        request.duration_ms = 1000;
        request.event_count = 2;
        request.events[0] = {0, 11, SC_SCENE_MARKER, 0, {}};
        request.events[1] = {0, 22, SC_SCENE_MARKER, 0, {}};
        assert(scene.start(request, 1) == SC_OK);
        scene.tick(now() + 100);
        const auto first = scene.next();
        assert(first && first->id == request.id && first->tag == 11);
        assert(scene.cancel(first->id, 1)); // Same operation as closing in the first callback.
        assert(!scene.next());              // The other marker was queued before the callback.
        scene.tick(now() + 200);
        const auto end = scene.next();
        assert(end && end->id == request.id && end->kind == SC_SCENE_CANCELLED);
        assert(!scene.next());
    }
    run(false);
    run(true);
}
