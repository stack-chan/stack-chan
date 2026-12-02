#pragma once
#include <stdint.h>
#ifdef __cplusplus
enum : uint16_t {
#else
enum {
#endif
    SC_TIMELINE_CREATE = 380,
    SC_TIMELINE_PLAY,
    SC_TIMELINE_SAMPLE,
    SC_TIMELINE_CLOSE,
    SC_TIMELINE_BIND,
    SC_TIMELINE_LINEAR = 0,
    SC_TIMELINE_QUAD_OUT,
    SC_TIMELINE_LANES = 4,
    SC_TIMELINE_STEPS = 8,
    SC_TIMELINE_MAX_MS = 30000,
    SC_TIMELINE_X = 0,
    SC_TIMELINE_Y
};
struct sc_timeline_step {
    uint16_t lane, offset_ms, duration_ms, curve;
    int32_t target;
};
struct sc_timeline_create {
    uint32_t scope, handle;
    int32_t initial;
};
struct sc_timeline_plan {
    uint32_t handle, count;
    struct sc_timeline_step steps[SC_TIMELINE_STEPS];
};
struct sc_timeline_starts {
    uint32_t mask;
    int32_t values[SC_TIMELINE_STEPS];
};
struct sc_timeline_sample {
    int32_t value;
    uint32_t running;
};
struct sc_timeline_read {
    uint32_t handle, lane;
    struct sc_timeline_sample sample;
};
struct sc_timeline_binding {
    uint32_t handle, session;
    uint16_t lane, node, axis, reserved;
};
