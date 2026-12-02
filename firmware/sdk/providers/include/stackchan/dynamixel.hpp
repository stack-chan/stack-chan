#pragma once
#include "stackchan/dynamixel_abi.h"
#include "stackchan/mod.hpp"

namespace stackchan::servos {
class Dynamixel {
    uint8_t id_;
    Result<int32_t> access(uint16_t address, int32_t value = 0) const {
        sc_dynamixel_register request{address, id_, 0, value};
        return detail::call(SC_DYNAMIXEL_REGISTER, &request, sizeof(request)).map([&](Unit) {
            return request.value;
        });
    }
    Status write(uint16_t address, int32_t value) const {
        return access(address, value).map([](int32_t) { return Unit{}; });
    }

  public:
    constexpr explicit Dynamixel(uint8_t id) : id_(id) {}
    Status setTorque(bool on) const { return write(64, on); }
    Status setBaudrate(uint8_t code) const {
        return setTorque(false).andThen([&](Unit) { return write(8, code); });
    }
    Status setOperatingMode(uint8_t mode) const {
        return setTorque(false).andThen([&](Unit) { return write(11, mode); });
    }
    Status setProfileAcceleration(int32_t value) const { return write(108, value); }
    Status setProfileVelocity(int32_t value) const { return write(112, value); }
    Status setGoalPosition(int32_t value) const { return write(116, value); }
    Status setGoalCurrent(int16_t value) const { return write(102, value); }
    Status setLED(bool on) const { return write(65, on); }
    Result<int32_t> readPresentPosition() const { return access(132); }
    Result<int32_t> readPresentVelocity() const { return access(128); }
};
} // namespace stackchan::servos
