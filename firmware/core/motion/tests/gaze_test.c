#include "../gaze.h"
#include <assert.h>
#include <math.h>

static int near_eq(double a, double b, double eps) {
    return fabs(a - b) <= eps;
}

static void test_angle_and_relative(void) {
    const struct sc_gaze_point forward = {1.0, 0.0, 0.0};
    const struct sc_gaze_point diag = {0.8, 0.8, 0.0};
    const struct sc_gaze_point up = {1.0, 0.0, 1.0};
    const struct sc_gaze_rotation zero = {0.0, 0.0, 0.0};
    const struct sc_gaze_rotation r_fwd = sc_gaze_angle(forward);
    const struct sc_gaze_rotation r_diag = sc_gaze_angle(diag);
    const struct sc_gaze_rotation r_up = sc_gaze_angle(up);
    struct sc_gaze_point rel;

    assert(near_eq(r_fwd.y, 0.0, 1e-12));
    assert(near_eq(r_fwd.p, 0.0, 1e-12));
    assert(near_eq(r_fwd.r, 0.0, 1e-12));

    assert(near_eq(r_diag.y, atan2(1.0, 1.0), 1e-12));
    assert(near_eq(r_diag.p, 0.0, 1e-12));
    assert(near_eq(r_diag.r, 0.0, 1e-12));

    assert(near_eq(r_up.y, 0.0, 1e-12));
    assert(near_eq(r_up.p, -atan2(1.0, 1.0), 1e-12));

    rel = sc_gaze_relative(diag, r_diag);
    assert(near_eq(rel.x, hypot(0.8, 0.8), 1e-12));
    assert(near_eq(rel.y, 0.0, 1e-12));
    assert(near_eq(rel.z, 0.0, 1e-12));

    rel = sc_gaze_relative(up, zero);
    assert(near_eq(rel.x, 1.0, 1e-12));
    assert(near_eq(rel.y, 0.0, 1e-12));
    assert(near_eq(rel.z, 1.0, 1e-12));
}

static void test_non_finite_rejection(void) {
    struct sc_gaze_state s;
    const struct sc_gaze_point nan_x = {(double)NAN, 0.0, 0.0};
    const struct sc_gaze_point inf_y = {1.0, (double)INFINITY, 0.0};
    const struct sc_gaze_point ninf_z = {1.0, 0.0, -(double)INFINITY};
    const struct sc_gaze_point valid = {0.8, 0.0, 0.0};

    sc_gaze_init(&s);
    assert(!sc_gaze_set_target(&s, nan_x));
    assert(!sc_gaze_set_target(&s, inf_y));
    assert(!sc_gaze_set_target(&s, ninf_z));
    assert(s.has_target == 0u);
    assert(sc_gaze_set_target(&s, valid));
    assert(s.has_target == 1u);
}

static void test_auto_gaze_move_and_release(void) {
    struct sc_gaze_state s;
    struct sc_gaze_step_out out;
    const struct sc_gaze_rotation zero = {0.0, 0.0, 0.0};
    const struct sc_gaze_point center = {0.8, 0.0, 0.0};
    const struct sc_gaze_point wide = {0.8, 0.8, 0.0};

    sc_gaze_init(&s);
    assert(sc_gaze_set_target(&s, center));
    sc_gaze_step(&s, 0, 1, zero, 500u, &out);
    assert(out.update_eyes == 1u);
    assert(out.request_move == 0u);
    assert(out.release_torque == 0u);
    assert(out.left_eye_x > 0.99 && out.right_eye_x > 0.99);
    assert(near_eq(out.left_eye_y, 1.0, 1e-12));
    assert(out.next_delay_ms == 100);

    /* Move triggered past PI/6, travel_ms clamped 500..1000 */
    assert(sc_gaze_set_target(&s, wide));
    sc_gaze_step(&s, 100, 1, zero, 700u, &out);
    assert(out.update_eyes == 1u);
    assert(out.request_move == 1u);
    assert(out.move_duration_ms == 700u);
    assert(near_eq(out.move_target.y, atan2(1.0, 1.0), 1e-12));
    assert(s.release_at_ms == 850);
    assert(sc_gaze_effective_torque(&s, 0) == 1);
    assert(out.next_delay_ms == 100);

    /* Clear target; release_at_ms still drives delay and torque release at 850 */
    sc_gaze_clear_target(&s);
    sc_gaze_step(&s, 200, 0, zero, 500u, &out);
    assert(out.update_eyes == 0u);
    assert(out.release_torque == 0u);
    assert(out.next_delay_ms == 650);

    sc_gaze_step(&s, 850, 0, zero, 500u, &out);
    assert(out.release_torque == 1u);
    assert(out.next_delay_ms == -1);
    assert(sc_gaze_effective_torque(&s, 0) == 0);

    /* Clamping bounds: <500 -> 500, >1000 -> 1000 */
    assert(sc_gaze_set_target(&s, wide));
    sc_gaze_step(&s, 1000, 1, zero, 120u, &out);
    assert(out.request_move == 1u);
    assert(out.move_duration_ms == 500u);
    assert(s.release_at_ms == 1550);
    sc_gaze_step(&s, 1550, 1, zero, 2500u, &out);
    assert(out.release_torque == 1u);
    assert(out.request_move == 1u);
    assert(out.move_duration_ms == 1000u);
    assert(s.release_at_ms == 2600);
}

static void test_explicit_torque_protection(void) {
    struct sc_gaze_state s;
    struct sc_gaze_step_out out;
    const struct sc_gaze_rotation zero = {0.0, 0.0, 0.0};
    const struct sc_gaze_point wide = {0.8, -0.8, 0.0};

    sc_gaze_init(&s);
    sc_gaze_set_explicit_torque(&s, 1);
    assert(sc_gaze_set_target(&s, wide));
    sc_gaze_step(&s, 900, 1, zero, 500u, &out);
    assert(out.request_move == 1u);
    assert(s.release_at_ms == 1450);

    sc_gaze_clear_target(&s);
    sc_gaze_step(&s, 1450, 0, zero, 500u, &out);
    assert(out.release_torque == 0u);
    assert(s.release_at_ms == 0);
    assert(out.next_delay_ms == -1);
    assert(sc_gaze_effective_torque(&s, 0) == 0);
    assert(sc_gaze_effective_torque(&s, 1) == 1);
}

static void test_temporary_preemption_and_cancel_and_reset(void) {
    struct sc_gaze_state s;
    struct sc_gaze_step_out out;
    const struct sc_gaze_rotation zero = {0.0, 0.0, 0.0};
    const struct sc_gaze_point wide = {0.8, 0.8, 0.0};

    sc_gaze_init(&s);
    assert(sc_gaze_can_begin_temporary(&s) == 1);
    sc_gaze_begin_temporary(&s);
    assert(sc_gaze_can_begin_temporary(&s) == 0);
    assert(sc_gaze_effective_torque(&s, 0) == 1);

    /* Temporary active suppresses auto-gaze move while still updating eyes */
    assert(sc_gaze_set_target(&s, wide));
    sc_gaze_step(&s, 100, 1, zero, 500u, &out);
    assert(out.update_eyes == 1u);
    assert(out.request_move == 0u);
    assert(s.release_at_ms == 0);

    sc_gaze_supersede_temporary(&s);
    assert(s.temporary_superseded == 1u);
    sc_gaze_end_temporary(&s);
    assert(s.temporary_active == 0u);
    assert(s.temporary_superseded == 0u);
    assert(sc_gaze_effective_torque(&s, 0) == 0);

    /* Cancel move returns 1 when explicit_torque is off, 0 when on */
    sc_gaze_step(&s, 200, 1, zero, 500u, &out);
    assert(out.request_move == 1u);
    assert(sc_gaze_can_begin_temporary(&s) == 0);
    assert(sc_gaze_cancel_move(&s) == 1);
    assert(s.release_at_ms == 0);
    assert(sc_gaze_can_begin_temporary(&s) == 1);

    sc_gaze_set_explicit_torque(&s, 1);
    sc_gaze_step(&s, 300, 1, zero, 500u, &out);
    assert(out.request_move == 1u);
    assert(sc_gaze_cancel_move(&s) == 0);
    assert(s.release_at_ms == 0);

    /* Reset clears all state */
    sc_gaze_begin_temporary(&s);
    sc_gaze_reset(&s);
    assert(s.has_target == 0u);
    assert(s.explicit_torque == 0u);
    assert(s.temporary_active == 0u);
    assert(s.temporary_superseded == 0u);
    assert(s.release_at_ms == 0);
    assert(s.sample_at_ms == 0);
    sc_gaze_step(&s, 400, 0, zero, 500u, &out);
    assert(out.next_delay_ms == -1);
}

int main(void) {
    test_angle_and_relative();
    test_non_finite_rejection();
    test_auto_gaze_move_and_release();
    test_explicit_torque_protection();
    test_temporary_preemption_and_cancel_and_reset();
    return 0;
}
