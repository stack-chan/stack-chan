#pragma once
#include <stdint.h>
#ifdef __cplusplus
enum : uint16_t {
#else
enum {
#endif
    SC_WIFI_OPEN = 390,
    SC_WIFI_READ,
    SC_WIFI_SCAN,
    SC_WIFI_ROW,
    SC_WIFI_CONNECT,
    SC_WIFI_CANCEL,
    SC_WIFI_OFFLINE,
    SC_WIFI_CLOSE
};
#ifdef __cplusplus
enum : uint8_t {
#else
enum {
#endif
    SC_WIFI_IDLE,
    SC_WIFI_SCANNING,
    SC_WIFI_LIST,
    SC_WIFI_CONNECTING,
    SC_WIFI_ONLINE,
    SC_WIFI_FAILED
};
struct sc_wifi_status {
    uint32_t handle, revision, state, count, connected;
};
struct sc_wifi_row {
    uint32_t handle, revision, index;
    int32_t signal;
    char name[33];
    uint8_t secured;
};
struct sc_wifi_connect {
    uint32_t handle, revision, index, screen;
    uint16_t keyboard, reserved;
};
