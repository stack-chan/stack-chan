#pragma once
#include "../../stackchan-idf/sdk/include/stackchan/dynamixel_abi.h"
#include "../../stackchan-idf/sdk/include/stackchan/mod_abi.h"
#include "stackchan/robot_io.hpp"
#include <cstring>

namespace stackchan::robot_io {
inline sc_status dynamixelCall(Motion* motion, uint8_t* data, uint32_t size) {
    sc_dynamixel_register request{};
    if (size != sizeof(request))
        return SC_INVALID;
    std::memcpy(&request, data, size);
    if (request.reserved || request.id > 252)
        return SC_INVALID;
    if (!motion)
        return SC_UNAVAILABLE;
    auto result = motion->dynamixelRegister(request.id, request.address, request.value);
    if (!result)
        return SC_UNAVAILABLE;
    if (!*result)
        return SC_IO;
    std::memcpy(data, &request, size);
    return SC_OK;
}
} // namespace stackchan::robot_io
