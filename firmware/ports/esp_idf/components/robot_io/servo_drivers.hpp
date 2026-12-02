#pragma once
#include "stackchan/robot_io.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace stackchan::robot_io::servo {
enum class Driver { board, none, pwm, scservo, rs30x, dynamixel, invalid };
Driver driverFor(std::string_view name);
Driver selectDriver(std::string_view configured, std::optional<std::string_view> preference, bool m5Base);
uint32_t pwmDuty(double degrees);

class Registers {
public:
    virtual bool write(uint8_t id, uint8_t reg, const uint8_t *data, size_t size) = 0;
    virtual bool read(uint8_t id, uint8_t reg, uint8_t *data, size_t size) = 0;

protected:
    ~Registers() = default;
};

class Wire {
public:
    virtual bool send(const uint8_t *, size_t) = 0;
    virtual bool next(uint8_t &) = 0;

protected:
    ~Wire() = default;
};

// Wire::next shares a single response deadline across discarded echoes and partial packets.
class PacketRegisters : public Registers {
    Driver protocol_;
    Wire &wire_;
    bool exchange(uint8_t id, uint8_t address, const uint8_t *source, uint8_t *target, size_t n);

public:
    PacketRegisters(Driver protocol, Wire &wire) : protocol_(protocol), wire_(wire) {}
    bool write(uint8_t id, uint8_t reg, const uint8_t *data, size_t n) override {
        return exchange(id, reg, data, nullptr, n);
    }
    bool read(uint8_t id, uint8_t reg, uint8_t *data, size_t n) override {
        return exchange(id, reg, nullptr, data, n);
    }
};

class SerialMotion final : public Motion, public ServoMaintenance, private Rs30xPan {
    struct Axis {
        uint8_t id;
        int64_t goal{2048}, last{}, offset{};
    };
    Driver driver_;
    Registers &registers_;
    std::array<Axis, 2> axes_;
    std::array<double, 2> scsOffsets_{};
    uint8_t dxlTorque_{}, dxlLeds_{};
    bool enabled_{}, initialized_{};
    bool setTorqueBit(const Axis &, bool);
    bool initDynamixel();
    bool readPosition(const Axis &, int64_t &);

public:
    SerialMotion(Driver driver, Registers &regs, uint8_t yaw, uint8_t pitch)
        : driver_(driver), registers_(regs), axes_{Axis{yaw}, Axis{pitch}} {}
    bool setTorque(bool) override;
    std::optional<bool> dynamixelRegister(uint8_t id, uint16_t address, int32_t& value) override;
    void closeDynamixel() override;
    Rs30xPan* rs30xPan() override { return driver_ == Driver::rs30x ? this : nullptr; }
    bool setAngleInTime(float degrees, float centiseconds) override;
    bool setPose(Pose pose, double seconds) override;
    std::optional<Pose> getPose() override;
    std::optional<bool> scsCalibrate(ScsAction, unsigned, double&) override;
    bool tick();
};

class PwmTrajectory {
    Pose from_{}, goal_{}, current_{};
    uint64_t start_{}, duration_{};
    bool active_{};

public:
    bool aim(Pose pose, double seconds, uint64_t now);
    bool tick(uint64_t now);
    Pose pose() const { return current_; }
    std::array<double, 2> degrees(int offsetPan, int offsetTilt) const;
    void cancel() { active_ = false; }
};
} // namespace stackchan::robot_io::servo
