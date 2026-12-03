#include "gestures.h"
#include "../include/stackchan/c_zero.h"
#include <math.h>

void sc_panel_config_default(struct sc_panel_gesture_config* config) {
    config->touch_threshold = 1;
    config->swipe_threshold = 60;
    config->tap_max_duration_ms = 300;
    config->tap_max_movement = 15;
}

void sc_panel_init(struct sc_panel_state* state, const struct sc_panel_gesture_config* config) {
    if (config != NULL) {
        state->config = *config;
    } else {
        sc_panel_config_default(&state->config);
    }
    sc_panel_reset(state);
}

void sc_panel_reset(struct sc_panel_state* state) {
    state->phase = SC_PANEL_IDLE;
    state->began_ms = 0;
    state->initial_position = 0;
    state->max_movement = 0;
}

struct sc_panel_event sc_panel_update(struct sc_panel_state* state, int32_t ch0, int32_t ch1, int32_t ch2,
                                      uint32_t ticks_ms) {
    struct sc_panel_event ev = SC_ZERO_INIT;
    int32_t total = ch0 + ch1 + ch2;
    int32_t position = total > 0 ? (ch0 * -100 + ch2 * 100) / total : 0;
    int32_t peak = ch0;
    int touched;

    if (ch1 > peak)
        peak = ch1;
    if (ch2 > peak)
        peak = ch2;
    touched = (peak >= state->config.touch_threshold && total > 0);

    ev.position = position;
    ev.intensity = peak > 0 ? (uint32_t)peak : 0u;

    switch (state->phase) {
    case SC_PANEL_IDLE:
        if (touched) {
            state->phase = SC_PANEL_TOUCHED;
            state->began_ms = ticks_ms;
            state->initial_position = position;
            state->max_movement = 0;
            ev.code = SC_PANEL_EVENT_PRESS;
        }
        break;

    case SC_PANEL_TOUCHED:
        if (!touched) {
            uint32_t duration = ticks_ms - state->began_ms;
            state->phase = SC_PANEL_IDLE;
            ev.code = SC_PANEL_EVENT_RELEASE;
            if (duration <= state->config.tap_max_duration_ms &&
                state->max_movement <= state->config.tap_max_movement) {
                ev.is_tap = 1;
                ev.tap_duration_ms = duration;
                ev.tap_max_movement = (uint32_t)state->max_movement;
                ev.tap_position = state->initial_position;
            }
        } else {
            int32_t delta = position - state->initial_position;
            int32_t abs_delta = delta < 0 ? -delta : delta;
            if (abs_delta > state->max_movement) {
                state->max_movement = abs_delta;
            }
            if (abs_delta > state->config.swipe_threshold) {
                state->phase = SC_PANEL_SWIPING;
                ev.code = delta > 0 ? SC_PANEL_EVENT_FORWARD_SWIPE : SC_PANEL_EVENT_BACKWARD_SWIPE;
            }
        }
        break;

    case SC_PANEL_SWIPING:
        if (!touched) {
            state->phase = SC_PANEL_IDLE;
            ev.code = SC_PANEL_EVENT_RELEASE;
        }
        break;

    default:
        state->phase = SC_PANEL_IDLE;
        break;
    }

    return ev;
}

void sc_imu_config_default(struct sc_imu_config* config) {
    config->accel_delta_threshold = 1.2f;
    config->gyro_threshold = 3.0f;
    config->detect_gyro_shake = 0;
    config->consecutive_samples = 10;
    config->refractory_ms = 1500;
    config->posture_threshold = 0.75f;
    config->posture_consecutive_samples = 3;
}

void sc_imu_init(struct sc_imu_state* state, const struct sc_imu_config* config) {
    if (config != NULL) {
        state->config = *config;
    } else {
        sc_imu_config_default(&state->config);
    }
    sc_imu_reset(state);
}

void sc_imu_reset(struct sc_imu_state* state) {
    state->previous_accel_magnitude = 0.0f;
    state->has_previous_accel = 0;
    state->motion_sample_count = 0;
    state->has_last_shake = 0;
    state->last_shake_ms = 0;
    state->current_posture = SC_IMU_POSTURE_UNKNOWN;
    state->candidate_posture = SC_IMU_POSTURE_UNKNOWN;
    state->posture_sample_count = 0;
}

uint32_t sc_imu_update(struct sc_imu_state* state, int has_accel, float ax, float ay, float az, int has_gyro,
                       float gx, float gy, float gz, uint32_t ticks_ms) {
    float accel_mag = 0.0f;
    float accel_delta = 0.0f;
    int gyro_moving = 0;
    int is_moving;
    uint32_t posture = SC_IMU_POSTURE_UNKNOWN;

    if (has_accel) {
        accel_mag = sqrtf(ax * ax + ay * ay + az * az);
        if (state->has_previous_accel) {
            accel_delta = fabsf(accel_mag - state->previous_accel_magnitude);
        }
        state->has_previous_accel = 1;
        state->previous_accel_magnitude = accel_mag;
    }

    if (state->config.detect_gyro_shake && has_gyro) {
        float gyro_mag = sqrtf(gx * gx + gy * gy + gz * gz);
        gyro_moving = (gyro_mag >= state->config.gyro_threshold);
    }

    is_moving = (has_accel && accel_delta >= state->config.accel_delta_threshold) || gyro_moving;
    if (is_moving) {
        if (state->motion_sample_count < state->config.consecutive_samples) {
            state->motion_sample_count += 1;
        }
    } else {
        state->motion_sample_count = 0;
    }

    if (is_moving && state->motion_sample_count >= state->config.consecutive_samples) {
        if (!state->has_last_shake ||
            (uint32_t)(ticks_ms - state->last_shake_ms) >= state->config.refractory_ms) {
            state->has_last_shake = 1;
            state->last_shake_ms = ticks_ms;
            state->motion_sample_count = 0;
            return SC_IMU_EVENT_SHAKE;
        }
    }

    if (!has_accel) {
        return SC_IMU_EVENT_NONE;
    }

    if (accel_mag > 0.0f) {
        float threshold = accel_mag * state->config.posture_threshold;
        float abs_x = fabsf(ax);
        float abs_z = fabsf(az);
        if (ay >= threshold) {
            posture = SC_IMU_POSTURE_UPRIGHT;
        } else if (ay <= -threshold) {
            posture = SC_IMU_POSTURE_UPSIDE_DOWN;
        } else if (abs_x >= abs_z && abs_x >= threshold) {
            posture = (ax >= 0.0f) ? SC_IMU_POSTURE_FALLEN_LEFT : SC_IMU_POSTURE_FALLEN_RIGHT;
        } else if (abs_z >= threshold) {
            posture = (az < 0.0f) ? SC_IMU_POSTURE_FALLEN_FORWARD : SC_IMU_POSTURE_FALLEN_BACKWARD;
        }
    }

    if (state->candidate_posture != posture) {
        state->candidate_posture = posture;
        state->posture_sample_count = 0;
    }
    if (state->posture_sample_count < state->config.posture_consecutive_samples) {
        state->posture_sample_count += 1;
    }
    if (state->posture_sample_count < state->config.posture_consecutive_samples) {
        return SC_IMU_EVENT_NONE;
    }
    if (state->current_posture == posture) {
        return SC_IMU_EVENT_NONE;
    }

    state->current_posture = posture;
    switch (posture) {
    case SC_IMU_POSTURE_FALLEN_FORWARD:
        return SC_IMU_EVENT_FALLEN_FORWARD;
    case SC_IMU_POSTURE_FALLEN_BACKWARD:
        return SC_IMU_EVENT_FALLEN_BACKWARD;
    case SC_IMU_POSTURE_FALLEN_LEFT:
        return SC_IMU_EVENT_FALLEN_LEFT;
    case SC_IMU_POSTURE_FALLEN_RIGHT:
        return SC_IMU_EVENT_FALLEN_RIGHT;
    case SC_IMU_POSTURE_UPSIDE_DOWN:
        return SC_IMU_EVENT_UPSIDE_DOWN;
    default:
        return SC_IMU_EVENT_NONE;
    }
}
