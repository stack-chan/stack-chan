#pragma once
#include <stdint.h>

#define SC_DYNAMIXEL_REGISTER 216u
struct sc_dynamixel_register {
    uint16_t address;
    uint8_t id, reserved;
    int32_t value;
};
