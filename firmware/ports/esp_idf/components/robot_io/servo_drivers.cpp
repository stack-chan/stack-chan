#include "servo_drivers.hpp"
#include "../../../../core/motion/neck_trajectory.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace stackchan::robot_io::servo {
namespace {
constexpr double pi = 3.14159265358979323846;
constexpr double toDegrees = 180 / pi;
bool valid(Pose pose, double seconds) {
    const auto &p = pose.rotation;
    return std::isfinite(p.y) && std::isfinite(p.p) && std::isfinite(p.r) && std::isfinite(seconds) &&
           seconds >= 0 && seconds <= 655.35;
}
bool writeLittle(Registers &regs, uint8_t id, uint8_t addr, int64_t value, size_t n) {
    uint8_t data[4];
    for (size_t i = 0; i < n; ++i)
        data[i] = uint8_t(uint64_t(value) >> (i * 8));
    return regs.write(id, addr, data, n);
}
void word(uint8_t *dest, int value, bool little) {
    const auto w = uint16_t(value);
    dest[!little] = uint8_t(w);
    dest[little] = uint8_t(w >> 8);
}
} // namespace
uint32_t pwmDuty(double degrees) {
    constexpr unsigned maximum = (1u << 14) - 1;
    constexpr unsigned low = (maximum * 500 + 17999) / 18000;
    constexpr unsigned high = maximum * 2400 / 18000;
    return uint32_t(std::lround(low + std::clamp(degrees, 0., 180.) * (high - low) / 180.));
}
Driver driverFor(std::string_view key) {
    if (key == "m5stackchan")
        return Driver::board;
    if (key == "none")
        return Driver::none;
    if (key == "pwm")
        return Driver::pwm;
    if (key == "scservo")
        return Driver::scservo;
    if (key == "rs30x")
        return Driver::rs30x;
    if (key == "dynamixel")
        return Driver::dynamixel;
    return Driver::invalid;
}
Driver selectDriver(std::string_view configured, std::optional<std::string_view> preference, bool m5Base) {
    if (configured == "board" || (configured == "preferences" && !preference))
        return m5Base ? Driver::board : Driver::none;
    return driverFor(configured == "preferences" ? *preference : configured);
}
bool SerialMotion::setAngleInTime(float degrees, float centiseconds) {
    if (!rs30xPan() || !std::isfinite(degrees) || !std::isfinite(centiseconds) || centiseconds < 0 ||
        centiseconds > 65535)
        return false;
    uint8_t data[4];
    word(data, int(std::clamp(degrees, -150.f, 150.f) * 10), true);
    word(data + 2, int(centiseconds), true);
    return registers_.write(axes_[0].id, 30, data, sizeof(data));
}
std::optional<bool> SerialMotion::dynamixelRegister(uint8_t id, uint16_t address, int32_t& value) {
    if (driver_ != Driver::dynamixel || (id != axes_[0].id && id != axes_[1].id))
        return {};
    if (address == 128 || address == 132) {
        uint8_t bytes[4]{};
        if (!registers_.read(id, address, bytes, sizeof(bytes)))
            return false;
        uint32_t bits =
            bytes[0] | uint32_t(bytes[1]) << 8 | uint32_t(bytes[2]) << 16 | uint32_t(bytes[3]) << 24;
        std::memcpy(&value, &bits, sizeof(value));
        return true;
    }
    unsigned width;
    switch (address) {
    case 8:
        if (value < 0 || value > 4)
            return false;
        width = 1;
        break;
    case 11:
        if (value != 0 && value != 1 && value != 3 && value != 4 && value != 5 && value != 16)
            return false;
        width = 1;
        break;
    case 64:
    case 65: {
        if (value != 0 && value != 1)
            return false;
        uint8_t bit = id == axes_[0].id ? 1 : 2;
        auto& active = address == 64 ? dxlTorque_ : dxlLeds_;
        if (value)
            active |= bit;
        bool ok = writeLittle(registers_, id, address, value, 1);
        if (ok && !value)
            active &= ~bit;
        return ok;
    }
    case 102:
        if (value < INT16_MIN || value > INT16_MAX)
            return false;
        width = 2;
        break;
    case 108:
    case 112:
        if (value < 0)
            return false;
        width = 4;
        break;
    case 116:
        width = 4;
        break;
    default:
        return false;
    }
    return writeLittle(registers_, id, address, value, width);
}
void SerialMotion::closeDynamixel() {
    for (unsigned axis = 0; axis < axes_.size(); ++axis) {
        int32_t off = 0;
        if (dxlTorque_ & (1u << axis))
            dynamixelRegister(axes_[axis].id, 64, off);
        if (dxlLeds_ & (1u << axis))
            dynamixelRegister(axes_[axis].id, 65, off);
    }
}
bool SerialMotion::setTorqueBit(const Axis &axis, bool enabled) {
    const uint8_t reg = driver_ == Driver::dynamixel ? 64 : driver_ == Driver::rs30x ? 36 : 40;
    const uint8_t value = enabled;
    return registers_.write(axis.id, reg, &value, 1);
}
bool SerialMotion::readPosition(const Axis &axis, int64_t &value) {
    uint8_t raw[18]{};
    if (driver_ == Driver::dynamixel) {
        if (!registers_.read(axis.id, 132, raw, 4))
            return false;
        const uint32_t bits =
            raw[0] | (uint32_t(raw[1]) << 8) | (uint32_t(raw[2]) << 16) | (uint32_t(raw[3]) << 24);
        value = bits >= 0x80000000u ? int64_t(bits) - 0x100000000LL : int64_t(bits);
    } else if (driver_ == Driver::rs30x) {
        if (!registers_.read(axis.id, 0, raw, 18))
            return false;
        const int bits = raw[0] + (raw[1] << 8);
        value = bits >= 32768 ? bits - 65536 : bits;
    } else {
        if (!registers_.read(axis.id, 56, raw, 2))
            return false;
        value = (raw[0] << 8) | raw[1];
        if (value > 1023)
            return false;
    }
    return true;
}
std::optional<bool> SerialMotion::scsCalibrate(ScsAction action, unsigned index, double& angle) {
    if (driver_ != Driver::scservo || index >= axes_.size())
        return {};
    const auto& axis = axes_[index];
    auto& offset = scsOffsets_[index];
    uint8_t bytes[2]{};
    const auto writeWord = [&](uint8_t reg, int value) {
        word(bytes, value, false);
        return registers_.write(axis.id, reg, bytes, 2);
    };
    switch (action) {
    case ScsAction::zero:
        if (!writeWord(31, 0))
            return false;
        offset = 0;
        return true;
    case ScsAction::angle:
    case ScsAction::capture: {
        int64_t raw;
        if (!readPosition(axis, raw))
            return false;
        angle = raw * 200. / 1024 - offset;
        if (action == ScsAction::angle)
            return true;
        const double next = angle - 90;
        const int encoded = (next < 0 ? 0x8000 : 0) | (int(std::abs(next)) & 0x7fff);
        if (!writeWord(31, encoded))
            return false;
        offset = next;
        if (!writeLittle(registers_, axis.id, 48, 0, 1))
            return false;
        const bool saved = writeWord(31, encoded);
        const bool locked = writeLittle(registers_, axis.id, 48, 1, 1);
        return saved && locked;
    }
    case ScsAction::offset:
        if (!registers_.read(axis.id, 31, bytes, 2))
            return false;
        angle = ((bytes[0] & 127) * 256 + bytes[1]) * (bytes[0] & 128 ? -1 : 1);
        return true;
    case ScsAction::center:
        return writeWord(42, int(std::clamp(std::floor((100 + offset) * 1024 / 200), 0., 1023.)));
    case ScsAction::release:
        return setTorqueBit(axis, false);
    }
    return {};
}
bool SerialMotion::initDynamixel() {
    for (auto &axis : axes_) {
        int64_t position;
        if (!readPosition(axis, position) || !setTorqueBit(axis, false) ||
            !writeLittle(registers_, axis.id, 11, 5, 1))
            return false;
        axis.offset = position > 4096 ? 4096 : 0;
        axis.last = INT64_MIN;
    }
    return writeLittle(registers_, axes_[0].id, 108, 20, 4) &&
           writeLittle(registers_, axes_[0].id, 112, 100, 4);
}
bool SerialMotion::setTorque(bool enable) {
    if (enable && driver_ == Driver::dynamixel && !initialized_) {
        if (!initDynamixel()) {
            setTorqueBit(axes_[0], false);
            setTorqueBit(axes_[1], false);
            return false;
        }
        initialized_ = true;
    }
    const bool first = setTorqueBit(axes_[0], enable);
    const bool second = setTorqueBit(axes_[1], enable);
    enabled_ = first && second && enable;
    if (enable && !enabled_) {
        setTorqueBit(axes_[0], false);
        setTorqueBit(axes_[1], false);
    }
    return first && second;
}
bool SerialMotion::setPose(Pose pose, double seconds) {
    if (!valid(pose, seconds))
        return false;
    const double yaw = pose.rotation.y * toDegrees, pitch = pose.rotation.p * toDegrees;
    if (driver_ == Driver::dynamixel) {
        const double goal = std::floor((yaw + 180) * 4096 / 360);
        if (!std::isfinite(goal) || goal < INT32_MIN || goal > INT32_MAX - 4096)
            return false;
        axes_[0].goal = int64_t(goal);
        axes_[1].goal = int64_t(std::floor((std::clamp(pitch, -30., 10.) + 180) * 4096 / 360));
        return true;
    }
    const bool rs = driver_ == Driver::rs30x;
    if (!rs && seconds > 65.535)
        return false;
    const int time = int(std::lround(seconds * (rs ? 100 : 1000)));
    for (size_t i = 0; i < axes_.size(); ++i) {
        int raw;
        if (rs)
            raw = int((i ? std::clamp(-pitch, -25., 10.) : std::clamp(-yaw, -150., 150.)) * 10);
        else {
            const double angle = 100 - (i ? std::clamp(pitch, -25., 10.) : yaw);
            raw = int(std::clamp(std::floor((angle + scsOffsets_[i]) * 1024 / 200), 0., 1023.));
        }
        uint8_t data[4];
        word(data, raw, rs);
        word(data + 2, time, rs);
        if (!registers_.write(axes_[i].id, rs ? 30 : 42, data, seconds == 0 ? 2 : 4))
            return false;
    }
    return true;
}
std::optional<Pose> SerialMotion::getPose() {
    double degrees[2];
    for (size_t i = 0; i < axes_.size(); ++i) {
        int64_t raw;
        if (!readPosition(axes_[i], raw))
            return {};
        if (driver_ == Driver::dynamixel)
            degrees[i] = (raw - axes_[i].offset) * 360. / 4096 - 180;
        else if (driver_ == Driver::rs30x)
            degrees[i] = -raw / 10.;
        else
            degrees[i] = 90. - raw * 200. / 1024 + scsOffsets_[i];
    }
    return Pose{{degrees[0] / toDegrees, degrees[1] / toDegrees, 0}};
}
bool SerialMotion::tick() {
    if (driver_ != Driver::dynamixel || !enabled_)
        return true;
    for (size_t i = 0; i < axes_.size(); ++i) {
        auto &axis = axes_[i];
        if (axis.last != axis.goal) {
            if (!writeLittle(registers_, axis.id, 116, axis.goal + axis.offset, 4))
                return false;
            axis.last = axis.goal;
        }
        int64_t position;
        if (!readPosition(axis, position))
            return false;
        const auto error = std::abs(axis.goal - (position - axis.offset));
        const auto current = std::clamp<int64_t>(error * (i ? 4 : 1), i ? 0 : 40, i ? 800 : 80);
        if (!writeLittle(registers_, axis.id, 102, current, 2))
            return false;
    }
    return true;
}
bool PwmTrajectory::aim(Pose pose, double seconds, uint64_t now) {
    if (!valid(pose, seconds) || std::abs(pose.rotation.y) > 1e6 || std::abs(pose.rotation.p) > 1e6)
        return false;
    tick(now);
    from_ = current_;
    goal_ = pose;
    start_ = now;
    duration_ = uint64_t(std::llround(seconds * 1000000.));
    active_ = true;
    return true;
}
bool PwmTrajectory::tick(uint64_t now) {
    if (!active_)
        return false;
    const uint64_t elapsed = now >= start_ ? now - start_ : 0;
    current_.rotation = {sc_neck_target_rad(from_.rotation.y, goal_.rotation.y, elapsed, duration_),
                         sc_neck_target_rad(from_.rotation.p, goal_.rotation.p, elapsed, duration_), 0};
    active_ = elapsed < duration_;
    return true;
}
std::array<double, 2> PwmTrajectory::degrees(int pan, int tilt) const {
    return {std::clamp(90 + current_.rotation.y * toDegrees, 10., 170.) + pan,
            std::clamp(90 + current_.rotation.p * toDegrees, 65., 100.) + tilt};
}
} // namespace stackchan::robot_io::servo
