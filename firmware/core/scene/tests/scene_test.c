#include "../../include/stackchan/c_zero.h"
#include "../scene.h"
#include <assert.h>
#include <math.h>

static const float PI_F = 3.14159265358979323846f;

static int near_f(float a, float b, float eps) {
    return fabsf(a - b) <= eps;
}

static struct sc_scene_desc make_desc(uint32_t owner_id, uint32_t resource_mask, uint32_t duration_ms,
                                      uint8_t lane, uint8_t policy) {
    struct sc_scene_desc d = SC_ZERO_INIT;
    d.owner_id = owner_id;
    d.resource_mask = resource_mask;
    d.duration_ms = duration_ms;
    d.lane = lane;
    d.policy = policy;
    return d;
}

static void add_seg(struct sc_scene_desc* d, uint16_t track_id, uint32_t offset_ms, uint32_t duration_ms,
                    uint8_t mode, uint8_t curve, float value) {
    struct sc_track_segment* s = &d->segments[d->segment_count++];
    s->track_id = track_id;
    s->offset_ms = offset_ms;
    s->duration_ms = duration_ms;
    s->mode = mode;
    s->curve = curve;
    s->value = value;
}

static void add_event(struct sc_scene_desc* d, uint32_t offset_ms, uint16_t kind, int32_t payload) {
    struct sc_scene_event* e = &d->events[d->event_count++];
    e->offset_ms = offset_ms;
    e->kind = kind;
    e->payload = payload;
}

static void add_light(struct sc_scene_desc* d, uint32_t offset_ms, uint32_t duration_ms, uint32_t period_ms,
                      uint8_t pattern, uint8_t curve, uint8_t hue_mode, float hue_deg, float sat, float val) {
    struct sc_light_step* l = &d->light_steps[d->light_step_count++];
    l->offset_ms = offset_ms;
    l->duration_ms = duration_ms;
    l->period_ms = period_ms;
    l->pattern = pattern;
    l->curve = curve;
    l->hue_mode = hue_mode;
    l->hue_deg = hue_deg;
    l->sat = sat;
    l->val = val;
}

static void test_validation(void) {
    struct sc_scene_engine eng;
    struct sc_scene_desc d;
    int i;

    sc_scene_init(&eng);

    assert(sc_scene_validate(NULL) == 0);

    /* Invalid lane */
    d = make_desc(1u, SC_RES_NECK, 500u, 99u, SC_POLICY_REPLACE);
    assert(sc_scene_validate(&d) == 0);
    assert(sc_scene_start(&eng, &d, 0) == 0u);

    /* Invalid policy */
    d = make_desc(1u, SC_RES_NECK, 500u, SC_LANE_IDLE, 99u);
    assert(sc_scene_start(&eng, &d, 0) == 0u);

    /* Invalid segment_count / event_count */
    d = make_desc(1u, SC_RES_NECK, 500u, SC_LANE_IDLE, SC_POLICY_REPLACE);
    d.segment_count = SC_SCENE_MAX_SEGMENTS + 1u;
    assert(sc_scene_start(&eng, &d, 0) == 0u);

    d = make_desc(1u, SC_RES_NECK, 500u, SC_LANE_IDLE, SC_POLICY_REPLACE);
    d.event_count = SC_SCENE_MAX_EVENTS + 1u;
    assert(sc_scene_start(&eng, &d, 0) == 0u);

    /* Loop with duration_ms == 0 rejected */
    d = make_desc(1u, SC_RES_NECK, 0u, SC_LANE_IDLE, SC_POLICY_REPLACE);
    d.loop = 1u;
    assert(sc_scene_start(&eng, &d, 0) == 0u);

    /* Invalid track_id */
    d = make_desc(1u, SC_RES_NECK, 500u, SC_LANE_IDLE, SC_POLICY_REPLACE);
    add_seg(&d, SC_SCENE_MAX_TRACKS, 0u, 500u, SC_TRACK_POS_ABS, SC_CURVE_LINEAR, 1.0f);
    assert(sc_scene_start(&eng, &d, 0) == 0u);

    /* Non-finite value rejected */
    d = make_desc(1u, SC_RES_NECK, 500u, SC_LANE_IDLE, SC_POLICY_REPLACE);
    add_seg(&d, 0u, 0u, 500u, SC_TRACK_POS_ABS, SC_CURVE_LINEAR, (float)NAN);
    assert(sc_scene_start(&eng, &d, 0) == 0u);

    /* Overlapping segments on same track rejected */
    d = make_desc(1u, SC_RES_NECK, 1000u, SC_LANE_IDLE, SC_POLICY_REPLACE);
    add_seg(&d, 0u, 0u, 500u, SC_TRACK_POS_ABS, SC_CURVE_LINEAR, 1.0f);
    add_seg(&d, 0u, 400u, 500u, SC_TRACK_POS_ABS, SC_CURVE_LINEAR, 0.0f);
    assert(sc_scene_start(&eng, &d, 0) == 0u);

    /* Non-monotonic segments on same track rejected */
    d = make_desc(1u, SC_RES_NECK, 1000u, SC_LANE_IDLE, SC_POLICY_REPLACE);
    add_seg(&d, 0u, 500u, 200u, SC_TRACK_POS_ABS, SC_CURVE_LINEAR, 1.0f);
    add_seg(&d, 0u, 100u, 200u, SC_TRACK_POS_ABS, SC_CURVE_LINEAR, 0.0f);
    assert(sc_scene_start(&eng, &d, 0) == 0u);

    /* Segment after infinite velocity segment on same track rejected */
    d = make_desc(1u, SC_RES_NECK, 0u, SC_LANE_IDLE, SC_POLICY_REPLACE);
    add_seg(&d, 0u, 0u, 0u, SC_TRACK_VELOCITY, SC_CURVE_LINEAR, 1.0f);
    add_seg(&d, 0u, 500u, 200u, SC_TRACK_POS_ABS, SC_CURVE_LINEAR, 0.0f);
    assert(sc_scene_start(&eng, &d, 0) == 0u);

    /* Light step validation */
    d = make_desc(1u, SC_RES_LIGHT, 1000u, SC_LANE_IDLE, SC_POLICY_REPLACE);
    d.light_step_count = SC_SCENE_MAX_LIGHT_STEPS + 1u;
    assert(sc_scene_start(&eng, &d, 0) == 0u);

    d = make_desc(1u, SC_RES_LIGHT, 1000u, SC_LANE_IDLE, SC_POLICY_REPLACE);
    add_light(&d, 0u, 0u, 0u, 99u, SC_CURVE_LINEAR, SC_HUE_SHORTEST, 0.0f, 1.0f, 1.0f);
    assert(sc_scene_start(&eng, &d, 0) == 0u);

    d = make_desc(1u, SC_RES_LIGHT, 1000u, SC_LANE_IDLE, SC_POLICY_REPLACE);
    add_light(&d, 0u, 0u, 0u, SC_LIGHT_SOLID, 99u, SC_HUE_SHORTEST, 0.0f, 1.0f, 1.0f);
    assert(sc_scene_start(&eng, &d, 0) == 0u);

    d = make_desc(1u, SC_RES_LIGHT, 1000u, SC_LANE_IDLE, SC_POLICY_REPLACE);
    add_light(&d, 0u, 0u, 0u, SC_LIGHT_FADE, SC_CURVE_LINEAR, 99u, 0.0f, 1.0f, 1.0f);
    assert(sc_scene_start(&eng, &d, 0) == 0u);

    d = make_desc(1u, SC_RES_LIGHT, 1000u, SC_LANE_IDLE, SC_POLICY_REPLACE);
    add_light(&d, 0u, 0u, 0u, SC_LIGHT_SOLID, SC_CURVE_LINEAR, SC_HUE_SHORTEST, (float)NAN, 1.0f, 1.0f);
    assert(sc_scene_start(&eng, &d, 0) == 0u);

    d = make_desc(1u, SC_RES_LIGHT, 1000u, SC_LANE_IDLE, SC_POLICY_REPLACE);
    add_light(&d, 500u, 0u, 0u, SC_LIGHT_SOLID, SC_CURVE_LINEAR, SC_HUE_SHORTEST, 0.0f, 1.0f, 1.0f);
    add_light(&d, 100u, 0u, 0u, SC_LIGHT_SOLID, SC_CURVE_LINEAR, SC_HUE_SHORTEST, 120.0f, 1.0f, 1.0f);
    assert(sc_scene_start(&eng, &d, 0) == 0u);

    d = make_desc(1u, SC_RES_LIGHT, 1000u, SC_LANE_IDLE, SC_POLICY_REPLACE);
    add_light(&d, 0u, 0u, 0u, SC_LIGHT_BLINK, SC_CURVE_LINEAR, SC_HUE_SHORTEST, 0.0f, 1.0f, 1.0f);
    assert(sc_scene_start(&eng, &d, 0) == 0u);

    d = make_desc(1u, SC_RES_LIGHT, 1000u, SC_LANE_IDLE, SC_POLICY_REPLACE);
    add_light(&d, 0u, 0u, 0u, SC_LIGHT_BREATH, SC_CURVE_LINEAR, SC_HUE_SHORTEST, 0.0f, 1.0f, 1.0f);
    assert(sc_scene_start(&eng, &d, 0) == 0u);

    d = make_desc(1u, SC_RES_LIGHT, 1000u, SC_LANE_IDLE, SC_POLICY_REPLACE);
    add_light(&d, 0u, 0u, 0u, SC_LIGHT_RAINBOW, SC_CURVE_LINEAR, SC_HUE_SHORTEST, 0.0f, 1.0f, 1.0f);
    assert(sc_scene_start(&eng, &d, 0) == 0u);

    /* Capacity full returns 0 */
    for (i = 0; i < SC_SCENE_MAX_ACTIVE; ++i) {
        d = make_desc(1u, 0u, 1000u, SC_LANE_IDLE, SC_POLICY_REPLACE);
        assert(sc_scene_start(&eng, &d, 0) != 0u);
    }
    d = make_desc(1u, 0u, 1000u, SC_LANE_IDLE, SC_POLICY_REPLACE);
    assert(sc_scene_start(&eng, &d, 0) == 0u);
}

static void test_lanes_partial_override_and_restoration(void) {
    struct sc_scene_engine eng;
    struct sc_scene_step_out out;
    struct sc_scene_desc idle_d;
    struct sc_scene_desc act_d;
    struct sc_scene_desc react_d;
    struct sc_scene_desc excl_d;
    uint32_t idle_id;
    uint32_t act_id;
    uint32_t react_id;
    uint32_t excl_id;

    sc_scene_init(&eng);

    /* IDLE owns NECK (track 0) and EXPRESSION (track 2) for 2000ms */
    idle_d = make_desc(1u, SC_RES_NECK | SC_RES_EXPRESSION, 2000u, SC_LANE_IDLE, SC_POLICY_REPLACE);
    add_seg(&idle_d, 0u, 0u, 2000u, SC_TRACK_POS_ABS, SC_CURVE_LINEAR, 2.0f);
    add_seg(&idle_d, 2u, 0u, 2000u, SC_TRACK_POS_ABS, SC_CURVE_LINEAR, 0.2f);
    idle_id = sc_scene_start(&eng, &idle_d, 0);
    assert(idle_id == 1u);

    /* ACTIVITY owns NECK (track 0) for 1000ms */
    act_d = make_desc(2u, SC_RES_NECK, 1000u, SC_LANE_ACTIVITY, SC_POLICY_REPLACE);
    add_seg(&act_d, 0u, 0u, 1000u, SC_TRACK_POS_ABS, SC_CURVE_LINEAR, 1.0f);
    act_id = sc_scene_start(&eng, &act_d, 0);
    assert(act_id == 2u);

    /* REACTION owns ONLY EXPRESSION (track 2) for 300ms */
    react_d = make_desc(3u, SC_RES_EXPRESSION, 300u, SC_LANE_REACTION, SC_POLICY_REPLACE);
    add_seg(&react_d, 2u, 0u, 300u, SC_TRACK_POS_ABS, SC_CURVE_STEP, 0.9f);
    react_id = sc_scene_start(&eng, &react_d, 0);
    assert(react_id == 3u);

    /* At t=0: ACTIVITY wins track 0 (NECK), REACTION wins track 2 (EXPRESSION) */
    sc_scene_step(&eng, 0, &out);
    assert(out.active_resources == (SC_RES_NECK | SC_RES_EXPRESSION));
    assert(out.exclusive_active == 0u);
    assert(out.samples[0].active == 1u && out.samples[0].scene_id == act_id);
    assert(out.samples[2].active == 1u && out.samples[2].scene_id == react_id);
    assert(near_f(out.samples[2].value, 0.9f, 1e-5f));
    assert(out.cmd_count == 2u);
    assert(out.next_delay_ms == 300);

    /* At t=300: REACTION expires -> IDLE automatically resumes track 2 with remaining_ms=1700 */
    sc_scene_step(&eng, 300, &out);
    assert(out.samples[0].scene_id == act_id);
    assert(out.samples[2].scene_id == idle_id);
    assert(out.cmd_count == 1u);
    assert(out.cmds[0].track_id == 2u);
    assert(out.cmds[0].scene_id == idle_id);
    assert(out.cmds[0].remaining_ms == 1700u);
    assert(near_f(out.cmds[0].value, 0.2f, 1e-5f));

    /* EXCLUSIVE preempts track 0 at t=400 for 200ms */
    excl_d = make_desc(4u, SC_RES_NECK, 200u, SC_LANE_EXCLUSIVE, SC_POLICY_REPLACE);
    add_seg(&excl_d, 0u, 0u, 200u, SC_TRACK_POS_ABS, SC_CURVE_LINEAR, -1.0f);
    excl_id = sc_scene_start(&eng, &excl_d, 400);
    assert(excl_id == 4u);

    sc_scene_step(&eng, 400, &out);
    assert(out.exclusive_active == 1u);
    assert(out.samples[0].scene_id == excl_id);
    assert(out.cmd_count == 1u);
    assert(out.cmds[0].track_id == 0u && out.cmds[0].scene_id == excl_id);
    assert(out.cmds[0].remaining_ms == 200u);

    /* At t=600: EXCLUSIVE expires -> ACTIVITY resumes track 0 with remaining_ms=400 */
    sc_scene_step(&eng, 600, &out);
    assert(out.exclusive_active == 0u);
    assert(out.samples[0].scene_id == act_id);
    assert(out.cmd_count == 1u);
    assert(out.cmds[0].track_id == 0u);
    assert(out.cmds[0].scene_id == act_id);
    assert(out.cmds[0].remaining_ms == 400u);
}

static void test_policy_replace_vs_reject_and_cancel(void) {
    struct sc_scene_engine eng;
    struct sc_scene_step_out out;
    struct sc_scene_desc d1;
    struct sc_scene_desc d2;
    struct sc_scene_desc d3;
    uint32_t id1;
    uint32_t id2;
    uint32_t id3;

    sc_scene_init(&eng);

    d1 = make_desc(10u, SC_RES_NECK, 1000u, SC_LANE_ACTIVITY, SC_POLICY_REPLACE);
    add_seg(&d1, 0u, 0u, 1000u, SC_TRACK_POS_ABS, SC_CURVE_LINEAR, 1.0f);
    id1 = sc_scene_start(&eng, &d1, 0);
    assert(id1 == 1u);

    /* Same lane + overlapping resource with REJECT -> rejected (returns 0) */
    d2 = make_desc(11u, SC_RES_NECK, 500u, SC_LANE_ACTIVITY, SC_POLICY_REJECT);
    assert(sc_scene_start(&eng, &d2, 100) == 0u);

    /* Same lane + disjoint resource with REJECT -> allowed */
    d2 = make_desc(11u, SC_RES_LIGHT, 500u, SC_LANE_ACTIVITY, SC_POLICY_REJECT);
    id2 = sc_scene_start(&eng, &d2, 100);
    assert(id2 == 2u);

    /* Same lane + overlapping resource with REPLACE -> evicts id1 */
    d3 = make_desc(10u, SC_RES_NECK, 800u, SC_LANE_ACTIVITY, SC_POLICY_REPLACE);
    add_seg(&d3, 0u, 0u, 800u, SC_TRACK_POS_ABS, SC_CURVE_LINEAR, -0.5f);
    id3 = sc_scene_start(&eng, &d3, 200);
    assert(id3 == 3u);

    sc_scene_step(&eng, 200, &out);
    assert(out.samples[0].scene_id == id3);
    assert(out.active_resources == (SC_RES_NECK | SC_RES_LIGHT));

    /* cancel_owner removes all scenes of owner 10 (id3), leaves owner 11 (id2) */
    assert(sc_scene_cancel_owner(&eng, 10u) == 1u);
    sc_scene_step(&eng, 250, &out);
    assert(out.samples[0].active == 0u);
    assert(out.active_resources == SC_RES_LIGHT);

    /* cancel specific scene_id */
    assert(sc_scene_cancel(&eng, id2) == 1);
    assert(sc_scene_cancel(&eng, id2) == 0);
    sc_scene_step(&eng, 300, &out);
    assert(out.active_resources == 0u);
    assert(out.next_delay_ms == -1);

    /* reset clears state */
    assert(sc_scene_start(&eng, &d1, 300) != 0u);
    sc_scene_reset(&eng);
    sc_scene_step(&eng, 350, &out);
    assert(out.active_resources == 0u);
    assert(out.next_delay_ms == -1);
}

static void test_curves_and_remaining_ms_zero_drift(void) {
    struct sc_scene_engine eng;
    struct sc_scene_step_out out;
    struct sc_scene_desc d;

    sc_scene_init(&eng);

    d = make_desc(1u, SC_RES_NECK, 500u, SC_LANE_ACTIVITY, SC_POLICY_REPLACE);
    add_seg(&d, 0u, 0u, 500u, SC_TRACK_POS_ABS, SC_CURVE_LINEAR, 1.0f);
    add_seg(&d, 1u, 0u, 500u, SC_TRACK_POS_ABS, SC_CURVE_COSINE_IN_OUT, 1.0f);
    add_seg(&d, 2u, 0u, 500u, SC_TRACK_POS_ABS, SC_CURVE_QUAD_OUT, 1.0f);
    add_seg(&d, 3u, 0u, 500u, SC_TRACK_POS_ABS, SC_CURVE_STEP, 1.0f);
    add_seg(&d, 4u, 0u, 500u, SC_TRACK_POS_ABS, SC_CURVE_NATIVE, 1.0f);
    assert(sc_scene_start(&eng, &d, 0) == 1u);

    /* First step at t=12ms: zero-drift remaining_ms = 500 - 12 = 488 */
    sc_scene_step(&eng, 12, &out);
    assert(out.cmd_count == 5u);
    assert(out.cmds[0].remaining_ms == 488u);
    assert(out.cmds[4].curve == SC_CURVE_NATIVE);
    assert(out.cmds[4].remaining_ms == 488u);
    assert(out.next_delay_ms == 488);

    /* At t=125ms (u = 0.25): linear=0.25, cosine~0.1464, quad_out=0.4375, step=1.0, native=0.25 */
    sc_scene_step(&eng, 125, &out);
    assert(out.cmd_count == 0u);
    assert(near_f(out.samples[0].value, 0.25f, 1e-5f));
    assert(near_f(out.samples[1].value, 0.1464466f, 1e-4f));
    assert(near_f(out.samples[2].value, 0.4375f, 1e-5f));
    assert(near_f(out.samples[3].value, 1.0f, 1e-5f));
    assert(near_f(out.samples[4].value, 0.25f, 1e-5f));
    assert(out.next_delay_ms == 375);
}

static void test_multiturn_pos_rel_and_pos_abs(void) {
    struct sc_scene_engine eng;
    struct sc_scene_step_out out;
    struct sc_scene_desc d;

    sc_scene_init(&eng);

    /* POS_REL +4*PI over 1000ms must interpolate continuously without wrapping */
    d = make_desc(1u, SC_RES_NECK, 1000u, SC_LANE_ACTIVITY, SC_POLICY_REPLACE);
    add_seg(&d, 0u, 0u, 1000u, SC_TRACK_POS_REL, SC_CURVE_LINEAR, 4.0f * PI_F);
    assert(sc_scene_start(&eng, &d, 0) == 1u);

    sc_scene_step(&eng, 0, &out);
    assert(out.cmd_count == 1u);
    assert(near_f(out.cmds[0].value, 4.0f * PI_F, 1e-4f));
    assert(near_f(out.samples[0].value, 0.0f, 1e-5f));

    sc_scene_step(&eng, 500, &out);
    assert(near_f(out.samples[0].value, 2.0f * PI_F, 1e-4f));

    sc_scene_step(&eng, 750, &out);
    assert(near_f(out.samples[0].value, 3.0f * PI_F, 1e-4f));

    sc_scene_step(&eng, 1000, &out);
    assert(out.samples[0].active == 0u);

    /* Next POS_REL +2*PI continues from 4*PI -> 6*PI without wrapping */
    d = make_desc(1u, SC_RES_NECK, 1000u, SC_LANE_ACTIVITY, SC_POLICY_REPLACE);
    add_seg(&d, 0u, 0u, 1000u, SC_TRACK_POS_REL, SC_CURVE_LINEAR, 2.0f * PI_F);
    assert(sc_scene_start(&eng, &d, 1000) == 2u);

    sc_scene_step(&eng, 1500, &out);
    assert(near_f(out.samples[0].value, 5.0f * PI_F, 1e-4f));
}

static void test_velocity_infinite_and_anti_unwinding(void) {
    struct sc_scene_engine eng;
    struct sc_scene_step_out out;
    struct sc_scene_desc vel_d;
    struct sc_scene_desc abs_d;
    uint32_t vel_id;

    sc_scene_init(&eng);

    /* Infinite rotation at 2*PI rad/s (1 turn/sec) */
    vel_d = make_desc(1u, SC_RES_NECK, 0u, SC_LANE_ACTIVITY, SC_POLICY_REPLACE);
    add_seg(&vel_d, 0u, 0u, 0u, SC_TRACK_VELOCITY, SC_CURVE_LINEAR, 2.0f * PI_F);
    vel_id = sc_scene_start(&eng, &vel_d, 0);
    assert(vel_id == 1u);

    sc_scene_step(&eng, 0, &out);
    assert(out.samples[0].active == 1u);
    assert(out.samples[0].mode == SC_TRACK_VELOCITY);
    assert(near_f(out.samples[0].value, 2.0f * PI_F, 1e-5f));
    assert(out.cmd_count == 1u);
    assert(out.cmds[0].mode == SC_TRACK_VELOCITY);
    assert(out.cmds[0].remaining_ms == 0u);
    assert(out.next_delay_ms == -1);

    /* Spin for 2.25 seconds -> accumulated 4.5*PI rad (2.25 full turns) */
    sc_scene_step(&eng, 2250, &out);
    assert(near_f(out.samples[0].value, 2.0f * PI_F, 1e-5f));

    /* Replace with POS_ABS(0.0) over 500ms: must wrap start_pos to +0.5*PI, NOT unwind 4.5*PI! */
    abs_d = make_desc(1u, SC_RES_NECK, 500u, SC_LANE_ACTIVITY, SC_POLICY_REPLACE);
    add_seg(&abs_d, 0u, 0u, 500u, SC_TRACK_POS_ABS, SC_CURVE_LINEAR, 0.0f);
    assert(sc_scene_start(&eng, &abs_d, 2250) == 2u);

    sc_scene_step(&eng, 2250, &out);
    assert(out.samples[0].mode == SC_TRACK_POS_ABS);
    assert(near_f(out.samples[0].value, 0.5f * PI_F, 1e-4f));

    /* Halfway through 500ms: +0.25*PI (total travel is 0.5*PI <= PI) */
    sc_scene_step(&eng, 2500, &out);
    assert(near_f(out.samples[0].value, 0.25f * PI_F, 1e-4f));
    assert(fabsf(out.samples[0].value) <= PI_F);

    /* Spin again for 3.75 seconds -> 7.5*PI -> wraps to -0.5*PI (shortest path to 0.0) */
    sc_scene_step(&eng, 2750, &out);
    vel_id = sc_scene_start(&eng, &vel_d, 2750);
    assert(vel_id == 3u);
    sc_scene_step(&eng, 2750, &out);
    sc_scene_step(&eng, 6500, &out);
    assert(sc_scene_cancel(&eng, vel_id) == 1);
    sc_scene_step(&eng, 6500, &out);
    assert(out.samples[0].active == 0u);

    /* Even after an idle gap, transitioning to POS_ABS(0.0) wraps to -0.5*PI */
    assert(sc_scene_start(&eng, &abs_d, 6600) == 4u);
    sc_scene_step(&eng, 6600, &out);
    assert(near_f(out.samples[0].value, -0.5f * PI_F, 1e-4f));
    sc_scene_step(&eng, 6850, &out);
    assert(near_f(out.samples[0].value, -0.25f * PI_F, 1e-4f));
}

static void test_events_and_looping(void) {
    struct sc_scene_engine eng;
    struct sc_scene_step_out out;
    struct sc_scene_desc d;

    sc_scene_init(&eng);

    d = make_desc(1u, SC_RES_EFFECT, 400u, SC_LANE_ACTIVITY, SC_POLICY_REPLACE);
    d.loop = 1u;
    add_seg(&d, 5u, 0u, 200u, SC_TRACK_POS_ABS, SC_CURVE_LINEAR, 1.0f);
    add_seg(&d, 5u, 200u, 200u, SC_TRACK_POS_ABS, SC_CURVE_LINEAR, 0.0f);
    add_event(&d, 0u, 100u, 1);
    add_event(&d, 200u, 101u, 2);
    assert(sc_scene_start(&eng, &d, 0) == 1u);

    /* Cycle 0, t=0: event 0 fires, seg 0 emitted, next_delay=200 */
    sc_scene_step(&eng, 0, &out);
    assert(out.event_count == 1u && out.events[0].kind == 100u && out.events[0].payload == 1);
    assert(out.cmd_count == 1u && out.cmds[0].remaining_ms == 200u);
    assert(out.next_delay_ms == 200);

    /* Cycle 0, t=200: event 1 fires, seg 1 emitted, next_delay=200 */
    sc_scene_step(&eng, 200, &out);
    assert(out.event_count == 1u && out.events[0].kind == 101u && out.events[0].payload == 2);
    assert(out.cmd_count == 1u && out.cmds[0].remaining_ms == 200u);
    assert(near_f(out.cmds[0].value, 0.0f, 1e-5f));
    assert(out.next_delay_ms == 200);

    /* Cycle 1, t=400: loops cleanly! event 0 fires again, seg 0 emitted again */
    sc_scene_step(&eng, 400, &out);
    assert(out.event_count == 1u && out.events[0].kind == 100u);
    assert(out.cmd_count == 1u && out.cmds[0].remaining_ms == 200u);
    assert(near_f(out.cmds[0].value, 1.0f, 1e-5f));
    assert(out.next_delay_ms == 200);
}

static void assert_end(const struct sc_scene_step_out* out, uint8_t index, uint32_t id, uint8_t reason) {
    assert(index < out->ended_count);
    assert(out->ended[index].scene_id == id);
    assert(out->ended[index].reason == reason);
}

static void test_end_reasons_and_markers(void) {
    struct sc_scene_engine eng;
    struct sc_scene_step_out out;
    struct sc_scene_desc ongoing = make_desc(1u, SC_RES_AUDIO, 0u, SC_LANE_ACTIVITY, SC_POLICY_REPLACE);
    struct sc_scene_desc ending = make_desc(2u, SC_RES_AUDIO, 10u, SC_LANE_REACTION, SC_POLICY_REPLACE);

    sc_scene_init(&eng);
    add_event(&ongoing, 10u, 2u, 7);
    add_event(&ending, 10u, 2u, -5);
    assert(sc_scene_validate(&ending) == 1);
    uint32_t replaced = sc_scene_start(&eng, &ongoing, 0);
    uint32_t completed = sc_scene_start(&eng, &ending, 0);
    uint32_t cancelled = sc_scene_start(&eng, &ongoing, 0);

    assert(replaced != 0u && completed != 0u && cancelled != 0u);
    assert(sc_scene_cancel(&eng, replaced) == 0);
    assert(sc_scene_cancel_owner(&eng, 1u) == 1u);
    assert(sc_scene_cancel_owner(&eng, 1u) == 0u);
    sc_scene_step(&eng, 10, &out);

    assert(out.event_count == 1u);
    assert(out.events[0].scene_id == completed && out.events[0].offset_ms == 10u);
    assert(out.events[0].kind == 2u && out.events[0].payload == -5);
    assert(out.ended_count == 3u);
    assert_end(&out, 0u, replaced, SC_SCENE_END_REPLACED);
    assert_end(&out, 1u, cancelled, SC_SCENE_END_CANCELLED);
    assert_end(&out, 2u, completed, SC_SCENE_END_COMPLETED);
    assert(sc_scene_cancel(&eng, completed) == 0);
    sc_scene_step(&eng, 10, &out);
    assert(out.event_count == 0u && out.ended_count == 0u);
}

static void test_terminal_capacity_limits_admission_not_cancellation(void) {
    struct sc_scene_engine eng;
    struct sc_scene_step_out out;
    struct sc_scene_desc d = make_desc(1u, SC_RES_AUDIO, 100u, SC_LANE_ACTIVITY, SC_POLICY_REPLACE);
    uint32_t ids[SC_SCENE_MAX_ACTIVE];

    sc_scene_init(&eng);
    for (int i = 0; i < SC_SCENE_MAX_ACTIVE; ++i) {
        ids[i] = sc_scene_start(&eng, &d, i);
        assert(ids[i] != 0u);
    }
    assert(sc_scene_start(&eng, &d, SC_SCENE_MAX_ACTIVE) == 0u);
    assert(sc_scene_cancel(&eng, ids[SC_SCENE_MAX_ACTIVE - 1]) == 1);
    assert(sc_scene_start(&eng, &d, SC_SCENE_MAX_ACTIVE) == 0u);
    sc_scene_step(&eng, SC_SCENE_MAX_ACTIVE, &out);
    assert(out.ended_count == SC_SCENE_MAX_ACTIVE);
    for (uint8_t i = 0u; i < SC_SCENE_MAX_ACTIVE - 1; ++i)
        assert_end(&out, i, ids[i], SC_SCENE_END_REPLACED);
    assert_end(&out, SC_SCENE_MAX_ACTIVE - 1, ids[SC_SCENE_MAX_ACTIVE - 1], SC_SCENE_END_CANCELLED);

    for (int i = 0; i < SC_SCENE_MAX_ACTIVE; ++i) {
        d.resource_mask = 1u << i;
        ids[i] = sc_scene_start(&eng, &d, 10);
        assert(ids[i] != 0u);
    }
    assert(sc_scene_start(&eng, &d, 10) == 0u);
    assert(sc_scene_cancel_owner(&eng, 1u) == SC_SCENE_MAX_ACTIVE);
    sc_scene_step(&eng, 10, &out);
    assert(out.ended_count == SC_SCENE_MAX_ACTIVE);
    for (uint8_t i = 0u; i < SC_SCENE_MAX_ACTIVE; ++i)
        assert_end(&out, i, ids[i], SC_SCENE_END_CANCELLED);
    sc_scene_step(&eng, 10, &out);
    assert(out.ended_count == 0u);
}

static void test_concurrent_loop_marker_batches(void) {
    struct sc_scene_engine eng;
    struct sc_scene_step_out out;
    struct sc_scene_desc d = make_desc(1u, 0u, 10u, SC_LANE_ACTIVITY, SC_POLICY_REPLACE);
    uint32_t ids[SC_SCENE_MAX_ACTIVE];

    sc_scene_init(&eng);
    d.loop = 1u;
    for (uint8_t i = 0u; i < SC_SCENE_MAX_EVENTS; ++i)
        add_event(&d, i + 1u, i, -((int32_t)i));
    for (int i = 0; i < SC_SCENE_MAX_ACTIVE; ++i) {
        ids[i] = sc_scene_start(&eng, &d, 0);
        assert(ids[i] != 0u);
    }
    sc_scene_step(&eng, 0, &out);
    assert(out.event_count == 0u);
    sc_scene_step(&eng, 19, &out);
    assert(out.event_count == 2 * SC_SCENE_MAX_ACTIVE * SC_SCENE_MAX_EVENTS);
    assert(out.ended_count == 0u);
    for (int i = 0; i < SC_SCENE_MAX_ACTIVE; ++i) {
        for (int j = 0; j < 2 * SC_SCENE_MAX_EVENTS; ++j) {
            const struct sc_scene_event_fired* fired = &out.events[i * 2 * SC_SCENE_MAX_EVENTS + j];
            assert(fired->scene_id == ids[i]);
            assert(fired->offset_ms == (uint32_t)(j % SC_SCENE_MAX_EVENTS) + 1u);
            assert(fired->kind == j % SC_SCENE_MAX_EVENTS);
            assert(fired->payload == -(j % SC_SCENE_MAX_EVENTS));
        }
    }
    sc_scene_step(&eng, 19, &out);
    assert(out.event_count == 0u);
}

static void test_wrapped_ids_keep_recency_and_pending_notifications_distinct(void) {
    struct sc_scene_engine eng;
    struct sc_scene_step_out out;
    struct sc_scene_desc d = make_desc(1u, SC_RES_NECK, 0u, SC_LANE_ACTIVITY, SC_POLICY_REPLACE);

    sc_scene_init(&eng);
    add_seg(&d, 0u, 0u, 0u, SC_TRACK_POS_ABS, SC_CURVE_STEP, 0.0f);
    assert(sc_scene_start(&eng, &d, 0) == 1u);
    d.resource_mask = SC_RES_EFFECT;
    uint32_t cancelled = sc_scene_start(&eng, &d, 0);
    assert(cancelled == 2u && sc_scene_cancel(&eng, cancelled) == 1);

    eng.next_scene_id = UINT32_MAX - 1u;
    d.resource_mask = SC_RES_HANDS;
    assert(sc_scene_start(&eng, &d, 0) == UINT32_MAX);
    d.resource_mask = SC_RES_EXPRESSION;
    d.segments[0].value = 1.0f;
    uint32_t newest = sc_scene_start(&eng, &d, 0);
    assert(newest == 3u);

    sc_scene_step(&eng, 0, &out);
    assert(out.ended_count == 1u);
    assert_end(&out, 0u, cancelled, SC_SCENE_END_CANCELLED);
    assert(out.samples[0].scene_id == newest);
    assert(near_f(out.samples[0].value, 1.0f, 1e-5f));
}

static void test_hsv_to_rgb(void) {
    uint8_t r = 0u;
    uint8_t g = 0u;
    uint8_t b = 0u;

    sc_hsv_to_rgb(0.0f, 1.0f, 1.0f, &r, &g, &b);
    assert(r == 255u && g == 0u && b == 0u);

    sc_hsv_to_rgb(120.0f, 1.0f, 1.0f, &r, &g, &b);
    assert(r == 0u && g == 255u && b == 0u);

    sc_hsv_to_rgb(240.0f, 1.0f, 1.0f, &r, &g, &b);
    assert(r == 0u && g == 0u && b == 255u);

    sc_hsv_to_rgb(360.0f, 1.0f, 1.0f, &r, &g, &b);
    assert(r == 255u && g == 0u && b == 0u);

    sc_hsv_to_rgb(720.0f, 1.0f, 1.0f, &r, &g, &b);
    assert(r == 255u && g == 0u && b == 0u);

    sc_hsv_to_rgb(-120.0f, 1.0f, 1.0f, &r, &g, &b);
    assert(r == 0u && g == 0u && b == 255u);

    sc_hsv_to_rgb(180.0f, 0.0f, 1.0f, &r, &g, &b);
    assert(r == 255u && g == 255u && b == 255u);

    sc_hsv_to_rgb(180.0f, 2.0f, -0.5f, &r, &g, &b);
    assert(r == 0u && g == 0u && b == 0u);
}

static void test_light_fade_hue_circle(void) {
    struct sc_scene_engine eng;
    struct sc_scene_step_out out;
    struct sc_scene_desc d;

    sc_scene_init(&eng);

    /* Fade in from OFF -> hue stays at target 240 without flashing through wrong hues */
    d = make_desc(1u, SC_RES_LIGHT, 1000u, SC_LANE_ACTIVITY, SC_POLICY_REPLACE);
    add_light(&d, 0u, 400u, 0u, SC_LIGHT_FADE, SC_CURVE_LINEAR, SC_HUE_SHORTEST, 240.0f, 1.0f, 1.0f);
    assert(sc_scene_start(&eng, &d, 0) == 1u);

    sc_scene_step(&eng, 200, &out);
    assert(out.light.active == 1u && out.light.changed == 1u);
    assert(near_f(out.light.hue_deg, 240.0f, 1e-3f));
    assert(near_f(out.light.val, 0.5f, 1e-3f));
    assert(out.light.r == 0u && out.light.g == 0u && out.light.b == 128u);

    /* SC_HUE_SHORTEST: 350 -> 10 passes through 0 (red) at 50% */
    sc_scene_reset(&eng);
    d = make_desc(1u, SC_RES_LIGHT, 1000u, SC_LANE_ACTIVITY, SC_POLICY_REPLACE);
    add_light(&d, 0u, 0u, 0u, SC_LIGHT_SOLID, SC_CURVE_STEP, SC_HUE_SHORTEST, 350.0f, 1.0f, 1.0f);
    add_light(&d, 100u, 400u, 0u, SC_LIGHT_FADE, SC_CURVE_LINEAR, SC_HUE_SHORTEST, 10.0f, 1.0f, 1.0f);
    assert(sc_scene_start(&eng, &d, 0) == 1u);

    sc_scene_step(&eng, 0, &out);
    assert(out.light.changed == 1u);
    assert(near_f(out.light.hue_deg, 350.0f, 1e-3f));
    /* next_delay_ms wakes on upcoming light step offset_ms=100 */
    assert(out.next_delay_ms == 100);

    sc_scene_step(&eng, 100, &out);
    assert(out.light.changed == 1u);
    assert(out.light.pattern == SC_LIGHT_FADE);
    assert(out.light.remaining_ms == 400u);
    /* next_delay_ms wakes on fade end time (100 + 400 = 500 -> delay 400) */
    assert(out.next_delay_ms == 400);

    /* 50% of 400ms fade = t=300: hue=0 (red) */
    sc_scene_step(&eng, 300, &out);
    assert(out.light.changed == 0u);
    assert(near_f(out.light.hue_deg, 0.0f, 1e-3f));
    assert(out.light.r == 255u && out.light.g == 0u && out.light.b == 0u);

    /* SC_HUE_DIRECT: 0 -> 720 sweeps two full hue circles (180 cyan at 25%, 0 red at 50%) */
    sc_scene_reset(&eng);
    d = make_desc(1u, SC_RES_LIGHT, 1200u, SC_LANE_ACTIVITY, SC_POLICY_REPLACE);
    add_light(&d, 0u, 0u, 0u, SC_LIGHT_SOLID, SC_CURVE_STEP, SC_HUE_DIRECT, 0.0f, 1.0f, 1.0f);
    add_light(&d, 100u, 800u, 0u, SC_LIGHT_FADE, SC_CURVE_LINEAR, SC_HUE_DIRECT, 720.0f, 1.0f, 1.0f);
    assert(sc_scene_start(&eng, &d, 0) == 1u);

    sc_scene_step(&eng, 0, &out);
    sc_scene_step(&eng, 100, &out);
    assert(out.light.changed == 1u);

    /* 25% of 800ms = t=300 -> hue 180 (cyan) */
    sc_scene_step(&eng, 300, &out);
    assert(near_f(out.light.hue_deg, 180.0f, 1e-3f));
    assert(out.light.r == 0u && out.light.g == 255u && out.light.b == 255u);

    /* 50% of 800ms = t=500 -> hue 360 wrapped to 0 (red) */
    sc_scene_step(&eng, 500, &out);
    assert(near_f(out.light.hue_deg, 0.0f, 1e-3f));
    assert(out.light.r == 255u && out.light.g == 0u && out.light.b == 0u);
}

static void test_light_patterns(void) {
    struct sc_scene_engine eng;
    struct sc_scene_step_out out;
    struct sc_scene_desc d;

    sc_scene_init(&eng);

    /* BLINK: ON for [0, 200), OFF for [200, 400) */
    d = make_desc(1u, SC_RES_LIGHT, 1000u, SC_LANE_ACTIVITY, SC_POLICY_REPLACE);
    add_light(&d, 0u, 0u, 400u, SC_LIGHT_BLINK, SC_CURVE_STEP, SC_HUE_SHORTEST, 60.0f, 1.0f, 1.0f);
    assert(sc_scene_start(&eng, &d, 0) == 1u);

    sc_scene_step(&eng, 0, &out);
    assert(out.light.r == 255u && out.light.g == 255u && out.light.b == 0u);
    sc_scene_step(&eng, 199, &out);
    assert(out.light.r == 255u && out.light.g == 255u && out.light.b == 0u);
    sc_scene_step(&eng, 200, &out);
    assert(out.light.r == 0u && out.light.g == 0u && out.light.b == 0u);
    sc_scene_step(&eng, 400, &out);
    assert(out.light.r == 255u && out.light.g == 255u && out.light.b == 0u);

    /* BREATH: 0 at phase=0, 0.5 at phase=0.25, 1.0 at phase=0.5 */
    sc_scene_reset(&eng);
    d = make_desc(1u, SC_RES_LIGHT, 2000u, SC_LANE_ACTIVITY, SC_POLICY_REPLACE);
    add_light(&d, 0u, 0u, 1000u, SC_LIGHT_BREATH, SC_CURVE_LINEAR, SC_HUE_SHORTEST, 120.0f, 1.0f, 1.0f);
    assert(sc_scene_start(&eng, &d, 0) == 1u);

    sc_scene_step(&eng, 0, &out);
    assert(near_f(out.light.val, 0.0f, 1e-4f));
    sc_scene_step(&eng, 250, &out);
    assert(near_f(out.light.val, 0.5f, 1e-4f));
    sc_scene_step(&eng, 500, &out);
    assert(near_f(out.light.val, 1.0f, 1e-4f) && out.light.g == 255u);

    /* RAINBOW: hue rotates 360 deg per period_ms */
    sc_scene_reset(&eng);
    d = make_desc(1u, SC_RES_LIGHT, 2000u, SC_LANE_ACTIVITY, SC_POLICY_REPLACE);
    add_light(&d, 0u, 0u, 1200u, SC_LIGHT_RAINBOW, SC_CURVE_LINEAR, SC_HUE_SHORTEST, 0.0f, 1.0f, 1.0f);
    assert(sc_scene_start(&eng, &d, 0) == 1u);

    sc_scene_step(&eng, 400, &out);
    assert(near_f(out.light.hue_deg, 120.0f, 1e-3f));
    assert(out.light.r == 0u && out.light.g == 255u && out.light.b == 0u);

    sc_scene_step(&eng, 800, &out);
    assert(near_f(out.light.hue_deg, 240.0f, 1e-3f));
    assert(out.light.r == 0u && out.light.g == 0u && out.light.b == 255u);
}

static void test_light_preemption_and_restoration(void) {
    struct sc_scene_engine eng;
    struct sc_scene_step_out out;
    struct sc_scene_desc act_d;
    struct sc_scene_desc react_d;
    uint32_t act_id;
    uint32_t react_id;

    sc_scene_init(&eng);

    /* ACTIVITY: solid blue for 1000ms */
    act_d = make_desc(1u, SC_RES_LIGHT, 1000u, SC_LANE_ACTIVITY, SC_POLICY_REPLACE);
    add_light(&act_d, 0u, 0u, 0u, SC_LIGHT_SOLID, SC_CURVE_STEP, SC_HUE_SHORTEST, 240.0f, 1.0f, 1.0f);
    act_id = sc_scene_start(&eng, &act_d, 0);
    assert(act_id == 1u);

    sc_scene_step(&eng, 0, &out);
    assert(out.light.active == 1u && out.light.changed == 1u);
    assert(out.light.scene_id == act_id && out.light.pattern == SC_LIGHT_SOLID);
    assert(out.light.r == 0u && out.light.g == 0u && out.light.b == 255u);

    /* Steady step in same scene/step -> changed == 0 */
    sc_scene_step(&eng, 100, &out);
    assert(out.light.active == 1u && out.light.changed == 0u);
    assert(out.light.scene_id == act_id);

    /* REACTION: yellow blink for 300ms starting at t=200 */
    react_d = make_desc(2u, SC_RES_LIGHT, 300u, SC_LANE_REACTION, SC_POLICY_REPLACE);
    add_light(&react_d, 0u, 0u, 200u, SC_LIGHT_BLINK, SC_CURVE_STEP, SC_HUE_SHORTEST, 60.0f, 1.0f, 1.0f);
    react_id = sc_scene_start(&eng, &react_d, 200);
    assert(react_id == 2u);

    sc_scene_step(&eng, 200, &out);
    assert(out.light.active == 1u && out.light.changed == 1u);
    assert(out.light.scene_id == react_id && out.light.pattern == SC_LIGHT_BLINK);
    assert(out.light.r == 255u && out.light.g == 255u && out.light.b == 0u);

    /* Steady during reaction blink -> changed == 0, OFF half at elapsed=100 */
    sc_scene_step(&eng, 300, &out);
    assert(out.light.active == 1u && out.light.changed == 0u);
    assert(out.light.scene_id == react_id);
    assert(out.light.r == 0u && out.light.g == 0u && out.light.b == 0u);

    /* At t=500: REACTION expires -> auto-restores ACTIVITY solid blue with changed == 1 */
    sc_scene_step(&eng, 500, &out);
    assert(out.light.active == 1u && out.light.changed == 1u);
    assert(out.light.scene_id == act_id && out.light.pattern == SC_LIGHT_SOLID);
    assert(out.light.r == 0u && out.light.g == 0u && out.light.b == 255u);

    /* At t=1000: ACTIVITY expires -> inactive with changed == 1 */
    sc_scene_step(&eng, 1000, &out);
    assert(out.light.active == 0u && out.light.changed == 1u);

    /* Subsequent idle step -> inactive with changed == 0 */
    sc_scene_step(&eng, 1100, &out);
    assert(out.light.active == 0u && out.light.changed == 0u);
}

static void test_position_boundary_is_independent_of_sampling(void) {
    const int schedules[] = {0, 500, 999};
    for (unsigned i = 0; i < sizeof(schedules) / sizeof(schedules[0]); ++i) {
        struct sc_scene_engine eng;
        struct sc_scene_step_out out;
        struct sc_scene_desc d = make_desc(1u, SC_RES_NECK, 2500u, SC_LANE_IDLE, SC_POLICY_REPLACE);
        sc_scene_init(&eng);
        add_seg(&d, 0u, 0u, 1000u, SC_TRACK_POS_ABS, SC_CURVE_LINEAR, 1.0f);
        add_seg(&d, 0u, 1000u, 1000u, SC_TRACK_POS_REL, SC_CURVE_LINEAR, 1.0f);
        assert(sc_scene_start(&eng, &d, 0) != 0u);
        sc_scene_step(&eng, 0, &out);
        if (schedules[i] != 0)
            sc_scene_step(&eng, schedules[i], &out);
        sc_scene_step(&eng, 1250, &out);
        assert(out.cmd_count == 1u && out.cmds[0].remaining_ms == 750u);
        assert(near_f(out.cmds[0].value, 2.0f, .0001f));
        assert(near_f(out.samples[0].value, 1.25f, .0001f));
    }
}

static void test_velocity_stops_at_scene_or_segment_end(void) {
    const uint32_t durations[] = {0u, 2000u, 700u};
    const float end_positions[] = {1.0f, 1.0f, .7f};
    for (unsigned i = 0; i < sizeof(durations) / sizeof(durations[0]); ++i) {
        struct sc_scene_engine eng;
        struct sc_scene_step_out out;
        struct sc_scene_desc move = make_desc(1u, SC_RES_NECK, 1000u, SC_LANE_IDLE, SC_POLICY_REPLACE);
        struct sc_scene_desc probe = make_desc(2u, SC_RES_NECK, 1000u, SC_LANE_IDLE, SC_POLICY_REPLACE);
        sc_scene_init(&eng);
        add_seg(&move, 0u, 0u, durations[i], SC_TRACK_VELOCITY, SC_CURVE_LINEAR, 1.0f);
        assert(sc_scene_start(&eng, &move, 0) != 0u);
        sc_scene_step(&eng, 0, &out);
        sc_scene_step(&eng, 1500, &out);
        assert(out.samples[0].active == 0u);
        add_seg(&probe, 0u, 0u, 500u, SC_TRACK_POS_REL, SC_CURVE_LINEAR, .5f);
        assert(sc_scene_start(&eng, &probe, 1500) != 0u);
        sc_scene_step(&eng, 1500, &out);
        assert(out.cmd_count == 1u);
        assert(near_f(out.samples[0].value, end_positions[i], .0001f));
        assert(near_f(out.cmds[0].value, end_positions[i] + .5f, .0001f));
    }
}

static void test_admission_multi_replace_and_reset(void) {
    struct sc_scene_engine eng;
    struct sc_scene_step_out out;
    struct sc_scene_desc a = make_desc(1u, SC_RES_NECK, 100u, SC_LANE_ACTIVITY, SC_POLICY_REPLACE);
    struct sc_scene_desc b = make_desc(1u, SC_RES_LIGHT, 100u, SC_LANE_ACTIVITY, SC_POLICY_REPLACE);
    struct sc_scene_desc both =
        make_desc(1u, SC_RES_NECK | SC_RES_LIGHT, 100u, SC_LANE_ACTIVITY, SC_POLICY_REJECT);
    sc_scene_init(&eng);
    assert(sc_scene_can_start(&eng, &a));
    uint32_t ai = sc_scene_start(&eng, &a, 0);
    uint32_t bi = sc_scene_start(&eng, &b, 0);
    assert(ai && bi && !sc_scene_can_start(&eng, &both));
    both.policy = SC_POLICY_REPLACE;
    assert(sc_scene_can_start(&eng, &both));
    assert(sc_scene_start(&eng, &both, 0));
    sc_scene_step(&eng, 0, &out);
    assert(out.ended_count == 2);
    assert(out.ended[0].scene_id == ai && out.ended[0].reason == SC_SCENE_END_REPLACED);
    assert(out.ended[1].scene_id == bi && out.ended[1].reason == SC_SCENE_END_REPLACED);
    assert(sc_scene_cancel_owner(&eng, 1u) == 1u);
    sc_scene_reset(&eng);
    sc_scene_step(&eng, 0, &out);
    assert(out.ended_count == 0 && sc_scene_can_start(&eng, &both));
}

int main(void) {
    test_admission_multi_replace_and_reset();
    test_position_boundary_is_independent_of_sampling();
    test_velocity_stops_at_scene_or_segment_end();
    test_validation();
    test_lanes_partial_override_and_restoration();
    test_policy_replace_vs_reject_and_cancel();
    test_curves_and_remaining_ms_zero_drift();
    test_multiturn_pos_rel_and_pos_abs();
    test_velocity_infinite_and_anti_unwinding();
    test_events_and_looping();
    test_end_reasons_and_markers();
    test_terminal_capacity_limits_admission_not_cancellation();
    test_concurrent_loop_marker_batches();
    test_wrapped_ids_keep_recency_and_pending_notifications_distinct();
    test_hsv_to_rgb();
    test_light_fade_hue_circle();
    test_light_patterns();
    test_light_preemption_and_restoration();
    return 0;
}
