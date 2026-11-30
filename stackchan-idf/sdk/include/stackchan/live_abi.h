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
