#pragma once

#include "stackchan/robot_io.hpp"
#include <algorithm>
#include <cmath>

namespace stackchan::robot_io {
constexpr double radiansToTenths = 1800.0 / 3.14159265358979323846;
struct Axis {
    int center, minAngle, maxAngle;
    int minRaw = 0, maxRaw = 1000;
    bool calibrated = false;
};
constexpr Axis yawAxis{460, -1280, 1280}, pitchAxis{620, 50, 850};
struct BaseAxes {
    Axis yaw = yawAxis, pitch = pitchAxis;
    bool canMove() const { return yaw.minRaw <= yaw.maxRaw && pitch.minRaw <= pitch.maxRaw; }
};
struct Goal {
    uint16_t yaw, pitch, timeMs;
};

inline uint16_t rawPosition(double radians, Axis axis) {
    double angle =
        std::clamp(std::trunc(radians * radiansToTenths), double(axis.minAngle), double(axis.maxAngle));
    return static_cast<uint16_t>(std::clamp(axis.center + int(angle * .32), axis.minRaw, axis.maxRaw));
}
inline double radiansFromRaw(uint16_t raw, Axis axis) {
    int angle = int((std::clamp(int(raw), axis.minRaw, axis.maxRaw) - axis.center) / .32);
    return std::clamp(angle, axis.minAngle, axis.maxAngle) / radiansToTenths;
}
inline std::optional<Goal> goalFor(Pose pose, double seconds, BaseAxes axes = {}) {
    auto [y, p, r] = pose.rotation;
    if (!std::isfinite(y) || !std::isfinite(p) || !std::isfinite(r) || !std::isfinite(seconds) ||
        seconds < 0 || seconds > 65.535 || !axes.canMove())
        return {};
    return Goal{rawPosition(y, axes.yaw), rawPosition(-p, axes.pitch), uint16_t(std::lround(seconds * 1000))};
}
inline std::optional<Pose> measuredPose(uint16_t yaw, uint16_t pitch, BaseAxes axes) {
    if ((axes.yaw.calibrated && yaw > 1023) || (axes.pitch.calibrated && pitch > 1023))
        return {};
    return Pose{{radiansFromRaw(yaw, axes.yaw), -radiansFromRaw(pitch, axes.pitch), 0}};
}
struct LedRange {
    int start, end;
};
inline LedRange ledRange(int index, int count) {
    int start = std::clamp(index, 0, 12);
    return {start, start + std::clamp(count, 0, 12 - start)};
}
} // namespace stackchan::robot_io
