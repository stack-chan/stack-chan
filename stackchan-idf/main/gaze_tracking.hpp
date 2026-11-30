#pragma once
#include "stackchan/context.hpp"
#include <algorithm>
#include <cmath>
#include <optional>

namespace stackchan::motion {
struct Point {
    double x, y, z;
};
inline robot_io::Rotation angle(Point p) {
    return {std::atan2(p.y, p.x), -std::atan2(p.z, std::hypot(p.x, p.y)), 0};
}
inline Point relative(Point p, robot_io::Rotation r) {
    const double c = std::cos(-r.y), s = std::sin(-r.y), cp = std::cos(-r.p), sp = std::sin(-r.p);
    const double forward = p.x * c - p.y * s;
    return {forward * cp - p.z * sp, p.x * s + p.y * c, forward * sp + p.z * cp};
}
class GazeState {
    ExpressionState &scene_;
    robot_io::Motion *motion_;
    std::optional<Point> target_;
    robot_io::Rotation body_{};
    int64_t releaseAt_{}, sampleAt_{};
    bool explicitTorque_{}, temporary_{}, superseded_{};
    void release() {
        if (releaseAt_ && motion_ && !explicitTorque_)
            motion_->setTorque(false);
        releaseAt_ = 0;
    }

public:
    GazeState(ExpressionState &scene, robot_io::Motion *motion) : scene_(scene), motion_(motion) {}
    bool target(Point p) {
        if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z))
            return false;
        if (!target_)
            sampleAt_ = 0;
        target_ = p;
        return true;
    }
    void away() { target_.reset(); }
    void reset() {
        away();
        release();
        if (temporary_)
            endTemporary();
        explicitTorque_ = false;
        sampleAt_ = 0;
        body_ = {};
    }
    bool torque(bool enable) {
        if (!motion_ || !motion_->setTorque(enable || releaseAt_ != 0 || temporary_))
            return false;
        explicitTorque_ = enable;
        return true;
    }
    bool beginTemporary() {
        if (!motion_ || temporary_ || releaseAt_ || (!explicitTorque_ && !motion_->setTorque(true)))
            return false;
        temporary_ = true;
        superseded_ = false;
        return true;
    }
    bool temporaryPose(robot_io::Rotation pose, double seconds) {
        return temporary_ && (superseded_ || motion_->setPose({pose}, seconds));
    }
    void supersedeTemporary() { superseded_ = temporary_; }
    bool endTemporary() {
        if (temporary_ && !explicitTorque_ && !motion_->setTorque(false))
            return false;
        temporary_ = false;
        return true;
    }
    int tick(int64_t now, unsigned travelMs) {
        if (releaseAt_ && now >= releaseAt_)
            release();
        if (!target_)
            return releaseAt_ ? int(releaseAt_ - now) : -1;
        if (now >= sampleAt_) {
            sampleAt_ = now + 100;
            if (motion_)
                if (auto pose = motion_->getPose())
                    body_ = pose->rotation;
            const Point local = relative(*target_, body_);
            for (auto eye : {Eye::left, Eye::right}) {
                const auto r = angle({local.x - .03, local.y - (eye == Eye::left ? .009 : -.009), local.z});
                scene_.setGaze(eye, std::cos(r.y), std::cos(r.p));
            }
            const auto r = angle(local);
            constexpr double threshold = 3.14159265358979323846 / 6;
            if (motion_ && !temporary_ && !releaseAt_ &&
                (std::abs(r.y) > threshold || std::abs(r.p) > threshold) && motion_->setTorque(true)) {
                const unsigned ms = std::clamp(travelMs, 500u, 1000u);
                releaseAt_ = now + ms + 50;
                if (!motion_->setPose({angle(*target_)}, ms * .001))
                    release();
            }
        }
        return int(std::max<int64_t>(1, (releaseAt_ ? std::min(sampleAt_, releaseAt_) : sampleAt_) - now));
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
Gaze &gazeController(ExpressionState &, robot_io::Motion *);
} // namespace stackchan::motion
