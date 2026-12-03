#include "xs.h"
#include "xsmc.h"
#include "gestures.h"
#include <string.h>

void xs_sc_panel_state_size(xsMachine* the) {
    xsResult = xsInteger((xsIntegerValue)sizeof(struct sc_panel_state));
}

void xs_sc_panel_event_size(xsMachine* the) {
    xsResult = xsInteger((xsIntegerValue)sizeof(struct sc_panel_event));
}

void xs_sc_panel_init(xsMachine* the) {
    void* bytes;
    xsUnsignedValue size;
    struct sc_panel_state state;
    struct sc_panel_gesture_config cfg;
    const struct sc_panel_gesture_config* cfg_ptr = NULL;

    xsmcGetBufferWritable(xsArg(0), &bytes, &size);
    if (size != sizeof(struct sc_panel_state))
        xsRangeError("panel state");

    if (xsmcArgc >= 5) {
        cfg.touch_threshold = (int32_t)xsmcToInteger(xsArg(1));
        cfg.swipe_threshold = (int32_t)xsmcToInteger(xsArg(2));
        cfg.tap_max_duration_ms = (uint32_t)xsmcToUnsigned(xsArg(3));
        cfg.tap_max_movement = (int32_t)xsmcToInteger(xsArg(4));
        cfg_ptr = &cfg;
    }

    sc_panel_init(&state, cfg_ptr);
    memcpy(bytes, &state, sizeof(state));
}

void xs_sc_panel_reset(xsMachine* the) {
    void* bytes;
    xsUnsignedValue size;
    struct sc_panel_state state;

    xsmcGetBufferWritable(xsArg(0), &bytes, &size);
    if (size != sizeof(struct sc_panel_state))
        xsRangeError("panel state");

    memcpy(&state, bytes, sizeof(state));
    sc_panel_reset(&state);
    memcpy(bytes, &state, sizeof(state));
}

void xs_sc_panel_update(xsMachine* the) {
    void* state_bytes;
    xsUnsignedValue state_size;
    void* event_bytes;
    xsUnsignedValue event_size;
    struct sc_panel_state state;
    struct sc_panel_event ev;
    int32_t ch0 = (int32_t)xsmcToInteger(xsArg(2));
    int32_t ch1 = (int32_t)xsmcToInteger(xsArg(3));
    int32_t ch2 = (int32_t)xsmcToInteger(xsArg(4));
    uint32_t ticks_ms = (uint32_t)xsmcToUnsigned(xsArg(5));

    xsmcGetBufferWritable(xsArg(0), &state_bytes, &state_size);
    if (state_size != sizeof(struct sc_panel_state))
        xsRangeError("panel state");

    xsmcGetBufferWritable(xsArg(1), &event_bytes, &event_size);
    if (event_size != sizeof(struct sc_panel_event))
        xsRangeError("panel event");

    memcpy(&state, state_bytes, sizeof(state));
    ev = sc_panel_update(&state, ch0, ch1, ch2, ticks_ms);
    memcpy(state_bytes, &state, sizeof(state));
    memcpy(event_bytes, &ev, sizeof(ev));
    xsResult = xsInteger((xsIntegerValue)ev.code);
}

void xs_sc_imu_state_size(xsMachine* the) {
    xsResult = xsInteger((xsIntegerValue)sizeof(struct sc_imu_state));
}

void xs_sc_imu_init(xsMachine* the) {
    void* bytes;
    xsUnsignedValue size;
    struct sc_imu_state state;
    struct sc_imu_config cfg;
    const struct sc_imu_config* cfg_ptr = NULL;

    xsmcGetBufferWritable(xsArg(0), &bytes, &size);
    if (size != sizeof(struct sc_imu_state))
        xsRangeError("imu state");

    if (xsmcArgc >= 8) {
        cfg.accel_delta_threshold = (float)xsmcToNumber(xsArg(1));
        cfg.gyro_threshold = (float)xsmcToNumber(xsArg(2));
        cfg.detect_gyro_shake = (uint32_t)xsmcToUnsigned(xsArg(3));
        cfg.consecutive_samples = (uint32_t)xsmcToUnsigned(xsArg(4));
        cfg.refractory_ms = (uint32_t)xsmcToUnsigned(xsArg(5));
        cfg.posture_threshold = (float)xsmcToNumber(xsArg(6));
        cfg.posture_consecutive_samples = (uint32_t)xsmcToUnsigned(xsArg(7));
        cfg_ptr = &cfg;
    }

    sc_imu_init(&state, cfg_ptr);
    memcpy(bytes, &state, sizeof(state));
}

void xs_sc_imu_reset(xsMachine* the) {
    void* bytes;
    xsUnsignedValue size;
    struct sc_imu_state state;

    xsmcGetBufferWritable(xsArg(0), &bytes, &size);
    if (size != sizeof(struct sc_imu_state))
        xsRangeError("imu state");

    memcpy(&state, bytes, sizeof(state));
    sc_imu_reset(&state);
    memcpy(bytes, &state, sizeof(state));
}

void xs_sc_imu_update(xsMachine* the) {
    void* bytes;
    xsUnsignedValue size;
    struct sc_imu_state state;
    int has_accel = xsmcToInteger(xsArg(1));
    float ax = (float)xsmcToNumber(xsArg(2));
    float ay = (float)xsmcToNumber(xsArg(3));
    float az = (float)xsmcToNumber(xsArg(4));
    int has_gyro = xsmcToInteger(xsArg(5));
    float gx = (float)xsmcToNumber(xsArg(6));
    float gy = (float)xsmcToNumber(xsArg(7));
    float gz = (float)xsmcToNumber(xsArg(8));
    uint32_t ticks_ms = (uint32_t)xsmcToUnsigned(xsArg(9));
    uint32_t code;

    xsmcGetBufferWritable(xsArg(0), &bytes, &size);
    if (size != sizeof(struct sc_imu_state))
        xsRangeError("imu state");

    memcpy(&state, bytes, sizeof(state));
    code = sc_imu_update(&state, has_accel, ax, ay, az, has_gyro, gx, gy, gz, ticks_ms);
    memcpy(bytes, &state, sizeof(state));
    xsResult = xsInteger((xsIntegerValue)code);
}
