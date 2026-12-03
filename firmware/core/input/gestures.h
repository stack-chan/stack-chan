#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    SC_PANEL_IDLE = 0,
    SC_PANEL_TOUCHED = 1,
    SC_PANEL_SWIPING = 2
};

enum {
    SC_PANEL_EVENT_NONE = 0,
    SC_PANEL_EVENT_PRESS = 1,
    SC_PANEL_EVENT_RELEASE = 2,
    SC_PANEL_EVENT_FORWARD_SWIPE = 3,
    SC_PANEL_EVENT_BACKWARD_SWIPE = 4
};

struct sc_panel_gesture_config {
    int32_t touch_threshold;
    int32_t swipe_threshold;
    uint32_t tap_max_duration_ms;
    int32_t tap_max_movement;
};

struct sc_panel_state {
    struct sc_panel_gesture_config config;
    uint32_t phase;
    uint32_t began_ms;
    int32_t initial_position;
    int32_t max_movement;
};

struct sc_panel_event {
    uint32_t code;
    int32_t position;
    uint32_t intensity;
    uint32_t is_tap;
    uint32_t tap_duration_ms;
    uint32_t tap_max_movement;
    int32_t tap_position;
};

void sc_panel_config_default(struct sc_panel_gesture_config* config);
void sc_panel_init(struct sc_panel_state* state, const struct sc_panel_gesture_config* config);
void sc_panel_reset(struct sc_panel_state* state);
struct sc_panel_event sc_panel_update(
    struct sc_panel_state* state,
    int32_t ch0,
    int32_t ch1,
    int32_t ch2,
    uint32_t ticks_ms);

enum {
    SC_IMU_EVENT_NONE = 0,
    SC_IMU_EVENT_SHAKE = 1,
    SC_IMU_EVENT_FALLEN_FORWARD = 2,
    SC_IMU_EVENT_FALLEN_BACKWARD = 3,
    SC_IMU_EVENT_FALLEN_LEFT = 4,
    SC_IMU_EVENT_FALLEN_RIGHT = 5,
    SC_IMU_EVENT_UPSIDE_DOWN = 6
};

enum {
    SC_IMU_POSTURE_UNKNOWN = 0,
    SC_IMU_POSTURE_UPRIGHT = 1,
    SC_IMU_POSTURE_FALLEN_FORWARD = 2,
    SC_IMU_POSTURE_FALLEN_BACKWARD = 3,
    SC_IMU_POSTURE_FALLEN_LEFT = 4,
    SC_IMU_POSTURE_FALLEN_RIGHT = 5,
    SC_IMU_POSTURE_UPSIDE_DOWN = 6
};

struct sc_imu_config {
    float accel_delta_threshold;
    float gyro_threshold;
    uint32_t detect_gyro_shake;
    uint32_t consecutive_samples;
    uint32_t refractory_ms;
    float posture_threshold;
    uint32_t posture_consecutive_samples;
};

struct sc_imu_state {
    struct sc_imu_config config;
    float previous_accel_magnitude;
    uint32_t has_previous_accel;
    uint32_t motion_sample_count;
    uint32_t has_last_shake;
    uint32_t last_shake_ms;
    uint32_t current_posture;
    uint32_t candidate_posture;
    uint32_t posture_sample_count;
};

void sc_imu_config_default(struct sc_imu_config* config);
void sc_imu_init(struct sc_imu_state* state, const struct sc_imu_config* config);
void sc_imu_reset(struct sc_imu_state* state);
uint32_t sc_imu_update(
    struct sc_imu_state* state,
    int has_accel,
    float ax,
    float ay,
    float az,
    int has_gyro,
    float gx,
    float gy,
    float gz,
    uint32_t ticks_ms);

#ifdef __cplusplus
}
#endif
