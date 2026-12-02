#include "../../../../host/runtime/gaze_tracking.hpp"
#include "unitv2.hpp"
#include <cassert>
#include <string>
#include <vector>
using namespace stackchan;
class Motor final : public robot_io::Motion {
public:
    bool enabled{};
    bool failPose{};
    double seconds{};
    robot_io::Pose position{};
    unsigned moves{};
    bool setTorque(bool on) override {
        enabled = on;
        return true;
    }
    std::optional<robot_io::Pose> getPose() override { return position; }
    bool setPose(robot_io::Pose p, double duration) override {
        ++moves;
        position = p;
        seconds = duration;
        return !failPose;
    }
};
int main() {
    unitv2::Receiver receiver;
    std::vector<sc_point> points;
    auto found = [&](sc_point p) { points.push_back(p); };
    auto feed = [&](const std::string &s) {
        for (char c : s)
            receiver.feed(c, found);
    };
    feed(R"({"comment":"fake \"face\": |","face":[{"x":300,"y":0,"w":4e1,"h":48},{"x":0}])");
    feed("}|");
    feed(R"({"face":[]}|{"face":[{"x":-0.2,"y":2,"w":"4","h":4}]}|)");
    feed(std::string(4100, 'x') + "|");
    feed(R"({"face":[{"x":0,"y":120,"w":64,"h":240}]})");
    receiver.finish(found);
    assert(points.size() == 2 && points[0].y == 0 && std::abs(points[0].z - .05f) < .00001f);
    assert(std::abs(points[1].y - .72f) < .00001f && points[1].z == .5f);
    ExpressionState scene;
    Motor motor;
    motion::GazeState gaze(scene, &motor);
    assert(gaze.target({.8, 0, 0}) && gaze.tick(0, 500) == 100);
    auto frame = scene.snapshot(false);
    assert(frame.leftGaze.x > .99 && frame.rightGaze.x > .99 && frame.leftGaze.y == 1 && !motor.moves);
    assert(gaze.target({.8, .8, 0}));
    gaze.tick(100, 700);
    assert(motor.enabled && motor.moves == 1 && std::abs(motor.seconds - .7) < .0001);
    assert(std::abs(motor.position.rotation.y - std::atan(1.)) < .00001);
    gaze.away();
    assert(gaze.tick(200, 500) == 650 && motor.enabled);
    assert(gaze.tick(850, 500) == -1 && !motor.enabled);
    gaze.torque(true);
    gaze.target({.8, -.8, 0});
    gaze.tick(900, 500);
    gaze.away();
    gaze.tick(1450, 500);
    assert(motor.enabled);
    gaze.torque(false);
    assert(!motor.enabled);
    motor.failPose = true;
    gaze.target({.8, .8, 0});
    gaze.tick(1500, 500);
    assert(!motor.enabled);
    gaze.reset();
    assert(gaze.tick(1600, 500) == -1 && !gaze.target({NAN, 0, 0}));
    motor.failPose = false;
    assert(gaze.beginTemporary() && motor.enabled && !gaze.beginTemporary());
    assert(gaze.torque(false) && motor.enabled);
    assert(gaze.temporaryPose({.1, .12, 0}, .18));
    auto moved = motor.moves;
    gaze.supersedeTemporary();
    assert(gaze.temporaryPose({}, .18) && motor.moves == moved);
    assert(gaze.endTemporary() && !motor.enabled);
    assert(gaze.torque(true) && gaze.beginTemporary() && gaze.endTemporary() && motor.enabled);
    assert(gaze.torque(false) && gaze.beginTemporary());
    gaze.reset();
    assert(!motor.enabled && !gaze.temporaryPose({}, .18));
}
