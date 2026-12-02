#pragma once
#include <stdint.h>

#define SC_SCS_CALIBRATION 215u
enum sc_scs_action
#ifdef __cplusplus
    : uint8_t
#endif
{
    SC_SCS_ZERO,
    SC_SCS_CAPTURE,
    SC_SCS_CENTER,
    SC_SCS_RELEASE,
    SC_SCS_POLL,
    SC_SCS_CLOCK
};
struct sc_scs_request {
    uint32_t action, axis;
    uint64_t now_ms;
};
