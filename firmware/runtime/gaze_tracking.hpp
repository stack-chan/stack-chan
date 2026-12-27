#pragma once
#include "motion/gaze.h"
#include "stackchan/context.hpp"

namespace stackchan::motion {
struct Point {
    double x, y, z;
};
inline robot_io::Rotation angle(Point p) {
    const auto r = sc_gaze_angle({p.x, p.y, p.z});
    return {r.y, r.p, r.r};
}
inline Point relative(Point p, robot_io::Rotation r) {
    const auto out = sc_gaze_relative({p.x, p.y, p.z}, {r.y, r.p, r.r});
    return {out.x, out.y, out.z};
}
class GazeState {
    ExpressionState& scene_;
    robot_io::Motion* motion_;
    sc_gaze_state state_{};

  public:
    GazeState(ExpressionState& scene, robot_io::Motion* motion) : scene_(scene), motion_(motion) {
        sc_gaze_init(&state_);
    }
    bool target(Point p) { return sc_gaze_set_target(&state_, {p.x, p.y, p.z}) != 0; }
    void away() { sc_gaze_clear_target(&state_); }
    void reset() {
        if ((state_.release_at_ms != 0 || state_.temporary_active) && motion_ && !state_.explicit_torque)
            motion_->setTorque(false);
        sc_gaze_reset(&state_);
    }
    bool torque(bool enable) {
        if (!motion_ || !motion_->setTorque(sc_gaze_effective_torque(&state_, enable ? 1 : 0) != 0))
            return false;
        sc_gaze_set_explicit_torque(&state_, enable ? 1 : 0);
        return true;
    }
    bool beginTemporary() {
        if (!motion_ || !sc_gaze_can_begin_temporary(&state_) ||
            (!state_.explicit_torque && !motion_->setTorque(true)))
            return false;
        sc_gaze_begin_temporary(&state_);
        return true;
    }
    bool temporaryPose(robot_io::Rotation pose, double seconds) {
        return state_.temporary_active && (state_.temporary_superseded || motion_->setPose({pose}, seconds));
    }
    void supersedeTemporary() { sc_gaze_supersede_temporary(&state_); }
    bool endTemporary() {
        if (state_.temporary_active && !state_.explicit_torque && !motion_->setTorque(false))
            return false;
        sc_gaze_end_temporary(&state_);
        return true;
    }
    int tick(int64_t now, unsigned travelMs) {
        int hasPose = 0;
        sc_gaze_rotation bodyPose{};
        if (state_.has_target && now >= state_.sample_at_ms && motion_) {
            if (auto pose = motion_->getPose()) {
                hasPose = 1;
                bodyPose = {pose->rotation.y, pose->rotation.p, pose->rotation.r};
            }
        }
        sc_gaze_step_out out{};
        sc_gaze_step(&state_, now, hasPose, bodyPose, travelMs, &out);
        if (out.release_torque && motion_)
            motion_->setTorque(false);
        if (out.update_eyes) {
            scene_.setGaze(Eye::left, out.left_eye_x, out.left_eye_y);
            scene_.setGaze(Eye::right, out.right_eye_x, out.right_eye_y);
        }
        if (out.request_move) {
            if (!motion_ || !motion_->setTorque(true)) {
                sc_gaze_cancel_move(&state_);
            } else if (!motion_->setPose({{out.move_target.y, out.move_target.p, out.move_target.r}},
                                         out.move_duration_ms * .001)) {
                if (sc_gaze_cancel_move(&state_))
                    motion_->setTorque(false);
            }
        }
        return out.next_delay_ms;
    }
};
class Gaze {
  public:
    virtual bool lookAt(Point) = 0;
    virtual void lookAway() = 0;
    virtual bool setTorque(bool) = 0;
    virtual bool beginTemporary() { return false; }
    virtual bool temporaryPose(robot_io::Rotation, double) { return false; }
    virtual bool endTemporary() { return true; }
    virtual void supersedeTemporary() {}
    virtual void reset() = 0;

  protected:
    ~Gaze() = default;
};
Gaze& gazeController(ExpressionState&, robot_io::Motion*);
} // namespace stackchan::motion
