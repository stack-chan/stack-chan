#pragma once
#include <stdint.h>
#ifdef __cplusplus
enum : uint8_t {
#else
enum {
#endif
    SC_BEACON_ADVERTISE = 210,
    SC_BEACON_SCAN,
    SC_BEACON_NEXT,
    SC_BEACON_CLOSE
};
struct sc_beacon {
    uint16_t company, major, minor;
    uint8_t uuid[16];
    int8_t tx_power;
    uint8_t reserved;
};
