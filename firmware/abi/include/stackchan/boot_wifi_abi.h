#pragma once
#include <stdint.h>
#ifdef __cplusplus
enum : uint16_t {
#else
enum {
#endif
    SC_BOOT_WIFI_OPEN = 540,
    SC_BOOT_WIFI_READ,
    SC_BOOT_WIFI_RETRY,
    SC_BOOT_WIFI_OFFLINE,
    SC_BOOT_WIFI_CLOSE,
    SC_STARTUP_RESTART,
    SC_HOST_STARTUP,
    SC_BOOT_WIFI_CONNECTING = 0,
    SC_BOOT_WIFI_CHOICE,
    SC_BOOT_WIFI_ONLINE,
    SC_BOOT_WIFI_SKIPPED,
    SC_BOOT_WIFI_CONNECTION_ERROR = 0,
    SC_BOOT_WIFI_NOT_FOUND,
    SC_BOOT_WIFI_CLOCK_ERROR
};
struct sc_boot_wifi_status {
    uint32_t handle, state, attempt, reason, observed_ms;
    char server[254];
};
