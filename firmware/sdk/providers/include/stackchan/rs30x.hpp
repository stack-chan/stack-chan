#pragma once
#include "stackchan/mod.hpp"
#include "stackchan/rs30x_abi.h"

namespace stackchan::servos {
struct Rs30xPan {
    static Result<bool> available() {
        uint32_t present{};
        auto status = detail::call(SC_RS30X_PAN_PRESENT, &present, sizeof(present));
        return status.isOk() ? Result<bool>::ok(present != 0) : Result<bool>::err(status.error());
    }
    static Status setAngleInTime(float degrees, float centiseconds) {
        sc_rs30x_timed_angle cmd{degrees, centiseconds};
        return detail::call(SC_RS30X_PAN_TIMED_ANGLE, &cmd, sizeof(cmd));
    }
};
} // namespace stackchan::servos
