#pragma once
#include <stdint.h>
#ifdef __cplusplus
enum : uint16_t {
#else
enum {
#endif
    SC_STK_BLE_OPEN = 410,
    SC_STK_BLE_READ,
    SC_STK_BLE_CLOSE
};
struct sc_stk_sample {
    uint32_t connection, revision, length;
    char json[245];
};
