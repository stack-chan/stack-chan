#pragma once
#include <stdint.h>
#define SC_REMOTE_ACTIVATE 480u
#define SC_REMOTE_START 481u
#define SC_REMOTE_STOP 482u
#define SC_REMOTE_STATUS 483u
#define SC_REMOTE_DEACTIVATE 484u
struct sc_remote_status {
    uint32_t state, transport;
    char request_id[40], error[256];
};
