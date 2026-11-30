#pragma once

#include "stackchan/robot_io.hpp"
#include <algorithm>
#include <cmath>

namespace stackchan::robot_io {
constexpr double radiansToTenths = 1800.0 / 3.14159265358979323846;
struct Axis {
    int center, minAngle, maxAngle;
};
constexpr Axis yawAxis{460, -1280, 1280}, pitchAxis{620, 50, 850};
struct Goal {
    uint16_t yaw, pitch, timeMs;
};

inline uint16_t rawPosition(double radians, Axis axis) {
    double angle =
        std::clamp(std::trunc(radians * radiansToTenths), double(axis.minAngle), double(axis.maxAngle));
    return static_cast<uint16_t>(std::clamp(axis.center + int(angle * .32), 0, 1000));
}
inline double radiansFromRaw(uint16_t raw, Axis axis) {
    int angle = int((std::clamp(int(raw), 0, 1000) - axis.center) / .32);
    return std::clamp(angle, axis.minAngle, axis.maxAngle) / radiansToTenths;
}
inline std::optional<Goal> goalFor(Pose pose, double seconds) {
    auto [y, p, r] = pose.rotation;
    if (!std::isfinite(y) || !std::isfinite(p) || !std::isfinite(r) || !std::isfinite(seconds) ||
        seconds < 0 || seconds > 65.535)
        return {};
    return Goal{rawPosition(y, yawAxis), rawPosition(-p, pitchAxis), uint16_t(std::lround(seconds * 1000))};
}
struct LedRange {
    int start, end;
};
inline LedRange ledRange(int index, int count) {
    int start = std::clamp(index, 0, 12);
    return {start, start + std::clamp(count, 0, 12 - start)};
}
} // namespace stackchan::robot_io
