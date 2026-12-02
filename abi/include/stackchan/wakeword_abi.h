#pragma once
#include <stdint.h>
#ifdef __cplusplus
enum : uint8_t {
#else
enum {
#endif
    SC_WAKE_START = 240,
    SC_WAKE_CHUNK,
    SC_WAKE_DETECT,
    SC_WAKE_RESET,
    SC_WAKE_CLOSE
};
