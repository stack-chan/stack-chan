#pragma once
#include <stdint.h>

#ifdef __cplusplus
enum : uint16_t {
#else
enum {
#endif
    SC_LIVE_STATUS = 450,
    SC_LIVE_OPEN = 451,
    SC_LIVE_MUTE = 452,
    SC_LIVE_CLOSE = 453,
    SC_LIVE_OPEN_SUBSCRIBED = 454,
    SC_LIVE_NEXT_EVENT = 455,
    SC_LIVE_CONFIGURED = 457,
    SC_LIVE_IDLE = 0,
    SC_LIVE_CONNECTING,
    SC_LIVE_CONNECTED,
    SC_LIVE_CLOSING,
    SC_LIVE_CONFIGURATION,
    SC_LIVE_FAILED,
};
struct sc_live_status {
    uint32_t state, reference_level, muted, pending_mute;
};
struct sc_live_options {
    char model[64], backend_model[64], voice[32], instructions[512];
    uint32_t volume_percent;
};
struct sc_live_field {
    char path[96], match_key[16], match_value[32], second_key[16], second_value[32], result_key[24];
};
struct sc_live_subscription {
    char triggers[2048];
    char types[4][48];
    struct sc_live_field fields[12];
};
struct sc_live_subscribed_options {
    struct sc_live_options session;
    struct sc_live_subscription subscription;
};
struct sc_live_event {
    uint16_t present, bytes;
    uint32_t reserved;
    struct sc_live_scalar {
        uint16_t kind, offset, length, utf16_units;
        uint32_t fingerprint, reserved;
        double number;
    } values[12];
    char text[3072];
};
#ifdef __cplusplus
enum : uint8_t {
#else
enum {
#endif
    SC_LIVE_MISSING,
    SC_LIVE_NULL,
    SC_LIVE_BOOLEAN,
    SC_LIVE_NUMBER,
    SC_LIVE_STRING
};
