#pragma once

#include <cstdint>
#include <optional>
#include <string_view>

namespace stackchan::robot_io {
struct Rotation {
    double y = 0, p = 0, r = 0;
};
struct Pose {
    Rotation rotation;
};

class Rs30xPan {
  public:
    virtual bool setAngleInTime(float degrees, float centiseconds) = 0;

  protected:
    ~Rs30xPan() = default;
};

enum class ScsAction : uint8_t { zero, capture, center, release, angle, offset };

class Motion {
  public:
    virtual bool setTorque(bool enabled) = 0;
    virtual bool setPose(Pose pose, double seconds = .5) = 0;
    virtual std::optional<Pose> getPose() = 0;
    virtual bool sceneUsesSamples() const { return false; }
    virtual bool beginPoseSensing() { return false; }
    virtual void detach() { setTorque(false); }
    virtual ~Motion() = default;
};

class ServoMaintenance {
  public:
    virtual Rs30xPan* rs30xPan() { return nullptr; }
    virtual std::optional<bool> dynamixelRegister(uint8_t, uint16_t, int32_t&) { return {}; }
    virtual void closeDynamixel() {}
    virtual std::optional<bool> scsCalibrate(ScsAction, unsigned, double&) { return {}; }
    virtual ~ServoMaintenance() = default;
};

class Lighting {
  public:
    virtual bool lightOn(std::string_view name, uint8_t r, uint8_t g, uint8_t b, uint32_t durationMs = 0,
                         int index = 0, int count = 12) = 0;
    virtual bool lightOff(std::string_view name, int index = 0, int count = 12) = 0;
    virtual bool lightBlink(std::string_view name, uint8_t r, uint8_t g, uint8_t b, uint32_t durationMs,
                            int index = 0, int count = 12) = 0;
    virtual bool lightRainbow(std::string_view name, int index = 0, int count = 12) = 0;
    virtual bool enableTrace(bool) { return false; }
    virtual ~Lighting() = default;
};
struct Capabilities {
    Motion *motion = nullptr;
    ServoMaintenance* servoMaintenance = nullptr;
    Lighting *lighting = nullptr;
};
} // namespace stackchan::robot_io
