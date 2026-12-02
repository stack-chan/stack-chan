#pragma once
#include <stdint.h>
#define SC_ARTWORK_START 446u
#define SC_ARTWORK_POLL 447u
#define SC_ARTWORK_ATTACH 448u
#define SC_ARTWORK_CANCEL 449u
struct sc_artwork_state {
    uint32_t id, state;
};
#define SC_ARTWORK_LOADING 0u
#define SC_ARTWORK_READY 1u
#define SC_ARTWORK_FAILED 2u
struct sc_artwork_attach {
    uint32_t id, session;
    uint16_t node, reserved;
};
