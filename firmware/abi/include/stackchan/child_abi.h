#pragma once
#include <stdint.h>

enum {
    SC_CHILD_OPEN = 700, SC_CHILD_FRAME, SC_CHILD_CLOSE,
    SC_CHILD_CANVAS = 1,
    SC_CHILD_SCENE3D = 2,
    SC_CHILD_RETAINED = 4,
    SC_CHILD_RETAINED_VERTICES = 256,
    SC_CHILD_RETAINED_TRIANGLES = 128,
    SC_CHILD_RETAINED_CALLS = 12,
    SC_CHILD_MAX_TRIANGLES = 64,
    SC_CHILD_MAX_BYTES = 65536,
    SC_CHILD_MAX_DRAW = 64,
};
struct sc_child_open {
    uint32_t session, permission;
    uint8_t sha256[32];
};
// SC_CHILD_OPEN: header followed by raw wasm; SC_CHILD_FRAME and CLOSE: no payload.
