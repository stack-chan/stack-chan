#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct sc_gaze_point {
    double x;
    double y;
    double z;
};

struct sc_gaze_rotation {
    double y;
    double p;
    double r;
};

struct sc_gaze_state {
    struct sc_gaze_point target;
    struct sc_gaze_rotation body;
    int64_t release_at_ms;
    int64_t sample_at_ms;
    uint8_t has_target;
    uint8_t explicit_torque;
    uint8_t temporary_active;
    uint8_t temporary_superseded;
};

struct sc_gaze_step_out {
    uint8_t update_eyes;
    uint8_t release_torque;
    uint8_t request_move;
    double left_eye_x;
    double left_eye_y;
    double right_eye_x;
    double right_eye_y;
    struct sc_gaze_rotation move_target;
    uint32_t move_duration_ms;
    int32_t next_delay_ms;
};

struct sc_gaze_rotation sc_gaze_angle(struct sc_gaze_point p);
struct sc_gaze_point sc_gaze_relative(struct sc_gaze_point p, struct sc_gaze_rotation r);

void sc_gaze_init(struct sc_gaze_state* s);
void sc_gaze_reset(struct sc_gaze_state* s);
int sc_gaze_set_target(struct sc_gaze_state* s, struct sc_gaze_point p);
void sc_gaze_clear_target(struct sc_gaze_state* s);

int sc_gaze_effective_torque(const struct sc_gaze_state* s, int requested_enable);
void sc_gaze_set_explicit_torque(struct sc_gaze_state* s, int enable);

int sc_gaze_can_begin_temporary(const struct sc_gaze_state* s);
void sc_gaze_begin_temporary(struct sc_gaze_state* s);
void sc_gaze_supersede_temporary(struct sc_gaze_state* s);
void sc_gaze_end_temporary(struct sc_gaze_state* s);

void sc_gaze_step(
    struct sc_gaze_state* s,
    int64_t now_ms,
    int has_body_pose,
    struct sc_gaze_rotation body_pose,
    uint32_t travel_ms,
    struct sc_gaze_step_out* out);

int sc_gaze_cancel_move(struct sc_gaze_state* s);

#ifdef __cplusplus
}
#endif
