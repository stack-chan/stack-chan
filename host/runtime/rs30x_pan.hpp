#pragma once
#include "../../stackchan-idf/sdk/include/stackchan/mod_abi.h"
#include "../../stackchan-idf/sdk/include/stackchan/rs30x_abi.h"
#include "stackchan/robot_io.hpp"
#include <cmath>
#include <cstring>

namespace stackchan::robot_io {
inline int32_t rs30xPanCall(Motion* motion, uint32_t op, uint8_t* bytes, uint32_t size) {
    auto* pan = motion ? motion->rs30xPan() : nullptr;
    if (op == SC_RS30X_PAN_PRESENT) {
        if (size != sizeof(uint32_t))
            return SC_INVALID;
        const uint32_t present = pan != nullptr;
        std::memcpy(bytes, &present, size);
        return SC_OK;
    }
    sc_rs30x_timed_angle angle{};
    if (op != SC_RS30X_PAN_TIMED_ANGLE || size != sizeof(angle))
        return SC_INVALID;
    std::memcpy(&angle, bytes, size);
    if (!std::isfinite(angle.degrees) || !std::isfinite(angle.centiseconds) || angle.centiseconds < 0 ||
        angle.centiseconds > 65535)
        return SC_INVALID;
    if (!pan)
        return SC_UNAVAILABLE;
    return pan->setAngleInTime(angle.degrees, angle.centiseconds) ? SC_OK : SC_IO;
}
} // namespace stackchan::robot_io
