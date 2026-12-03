#include "gaze.h"
#include "../include/stackchan/c_zero.h"
#include <math.h>

struct sc_gaze_rotation sc_gaze_angle(struct sc_gaze_point p) {
    struct sc_gaze_rotation r;
    r.y = atan2(p.y, p.x);
    r.p = -atan2(p.z, hypot(p.x, p.y));
    r.r = 0.0;
    return r;
}

struct sc_gaze_point sc_gaze_relative(struct sc_gaze_point p, struct sc_gaze_rotation r) {
    const double c = cos(-r.y);
    const double s = sin(-r.y);
    const double cp = cos(-r.p);
    const double sp = sin(-r.p);
    const double forward = p.x * c - p.y * s;
    struct sc_gaze_point out;
    out.x = forward * cp - p.z * sp;
    out.y = p.x * s + p.y * c;
    out.z = forward * sp + p.z * cp;
    return out;
}

void sc_gaze_init(struct sc_gaze_state* s) {
    if (!s)
        return;
    const struct sc_gaze_state empty = SC_ZERO_INIT;
    *s = empty;
}

void sc_gaze_reset(struct sc_gaze_state* s) {
    if (!s)
        return;
    const struct sc_gaze_state empty = SC_ZERO_INIT;
    *s = empty;
}

int sc_gaze_set_target(struct sc_gaze_state* s, struct sc_gaze_point p) {
    if (!s || !isfinite(p.x) || !isfinite(p.y) || !isfinite(p.z))
        return 0;
    if (!s->has_target)
        s->sample_at_ms = 0;
    s->target = p;
    s->has_target = 1u;
    return 1;
}

void sc_gaze_clear_target(struct sc_gaze_state* s) {
    if (!s)
        return;
    s->has_target = 0u;
}

int sc_gaze_effective_torque(const struct sc_gaze_state* s, int requested_enable) {
    if (!s)
        return requested_enable ? 1 : 0;
    return (requested_enable || s->release_at_ms != 0 || s->temporary_active) ? 1 : 0;
}

void sc_gaze_set_explicit_torque(struct sc_gaze_state* s, int enable) {
    if (!s)
        return;
    s->explicit_torque = enable ? 1u : 0u;
}

int sc_gaze_can_begin_temporary(const struct sc_gaze_state* s) {
    if (!s)
        return 0;
    return (!s->temporary_active && s->release_at_ms == 0) ? 1 : 0;
}

void sc_gaze_begin_temporary(struct sc_gaze_state* s) {
    if (!s)
        return;
    s->temporary_active = 1u;
    s->temporary_superseded = 0u;
}

void sc_gaze_supersede_temporary(struct sc_gaze_state* s) {
    if (!s)
        return;
    s->temporary_superseded = s->temporary_active;
}

void sc_gaze_end_temporary(struct sc_gaze_state* s) {
    if (!s)
        return;
    s->temporary_active = 0u;
    s->temporary_superseded = 0u;
}

void sc_gaze_step(struct sc_gaze_state* s, int64_t now_ms, int has_body_pose,
                  struct sc_gaze_rotation body_pose, uint32_t travel_ms, struct sc_gaze_step_out* out) {
    const double threshold = 3.14159265358979323846 / 6.0;
    int64_t next_at;
    int64_t delay;

    if (!out)
        return;
    const struct sc_gaze_step_out empty = SC_ZERO_INIT;
    *out = empty;
    out->next_delay_ms = -1;
    if (!s)
        return;

    if (s->release_at_ms != 0 && now_ms >= s->release_at_ms) {
        if (!s->explicit_torque)
            out->release_torque = 1u;
        s->release_at_ms = 0;
    }

    if (!s->has_target) {
        if (s->release_at_ms != 0)
            out->next_delay_ms = (int32_t)(s->release_at_ms - now_ms);
        else
            out->next_delay_ms = -1;
        return;
    }

    if (now_ms >= s->sample_at_ms) {
        struct sc_gaze_point local;
        struct sc_gaze_point eye_p;
        struct sc_gaze_rotation r_left;
        struct sc_gaze_rotation r_right;
        struct sc_gaze_rotation r_local;

        s->sample_at_ms = now_ms + 100;
        if (has_body_pose)
            s->body = body_pose;

        local = sc_gaze_relative(s->target, s->body);

        eye_p.x = local.x - 0.03;
        eye_p.y = local.y - 0.009;
        eye_p.z = local.z;
        r_left = sc_gaze_angle(eye_p);
        out->left_eye_x = cos(r_left.y);
        out->left_eye_y = cos(r_left.p);

        eye_p.x = local.x - 0.03;
        eye_p.y = local.y + 0.009;
        eye_p.z = local.z;
        r_right = sc_gaze_angle(eye_p);
        out->right_eye_x = cos(r_right.y);
        out->right_eye_y = cos(r_right.p);
        out->update_eyes = 1u;

        r_local = sc_gaze_angle(local);
        if (!s->temporary_active && s->release_at_ms == 0 &&
            (fabs(r_local.y) > threshold || fabs(r_local.p) > threshold)) {
            uint32_t ms = travel_ms;
            if (ms < 500u)
                ms = 500u;
            else if (ms > 1000u)
                ms = 1000u;
            s->release_at_ms = now_ms + (int64_t)ms + 50;
            out->request_move = 1u;
            out->move_target = sc_gaze_angle(s->target);
            out->move_duration_ms = ms;
        }
    }

    next_at = s->sample_at_ms;
    if (s->release_at_ms != 0 && s->release_at_ms < next_at)
        next_at = s->release_at_ms;
    delay = next_at - now_ms;
    if (delay < 1)
        delay = 1;
    out->next_delay_ms = (int32_t)delay;
}

int sc_gaze_cancel_move(struct sc_gaze_state* s) {
    int should_release;
    if (!s)
        return 0;
    should_release = (s->release_at_ms != 0 && !s->explicit_torque) ? 1 : 0;
    s->release_at_ms = 0;
    return should_release;
}
