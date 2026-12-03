#include "xs.h"
#include "xsmc.h"
#include "gaze.h"
#include <string.h>

static void* gaze_buffer(xsMachine* the, int arg_index, size_t expected, const char* label) {
    void* bytes;
    xsUnsignedValue size;
    xsmcGetBufferWritable(xsArg(arg_index), &bytes, &size);
    if (size != expected)
        xsRangeError("%s", label);
    return bytes;
}

void xs_sc_gaze_state_size(xsMachine* the) {
    xsResult = xsInteger((xsIntegerValue)sizeof(struct sc_gaze_state));
}

void xs_sc_gaze_step_out_size(xsMachine* the) {
    xsResult = xsInteger((xsIntegerValue)sizeof(struct sc_gaze_step_out));
}

void xs_sc_gaze_init(xsMachine* the) {
    void* bytes = gaze_buffer(the, 0, sizeof(struct sc_gaze_state), "gaze state");
    struct sc_gaze_state state;
    sc_gaze_init(&state);
    memcpy(bytes, &state, sizeof(state));
}

void xs_sc_gaze_reset(xsMachine* the) {
    void* bytes = gaze_buffer(the, 0, sizeof(struct sc_gaze_state), "gaze state");
    struct sc_gaze_state state;
    memcpy(&state, bytes, sizeof(state));
    sc_gaze_reset(&state);
    memcpy(bytes, &state, sizeof(state));
}

void xs_sc_gaze_set_target(xsMachine* the) {
    void* bytes = gaze_buffer(the, 0, sizeof(struct sc_gaze_state), "gaze state");
    struct sc_gaze_state state;
    struct sc_gaze_point p;
    int ok;

    p.x = xsmcToNumber(xsArg(1));
    p.y = xsmcToNumber(xsArg(2));
    p.z = xsmcToNumber(xsArg(3));

    memcpy(&state, bytes, sizeof(state));
    ok = sc_gaze_set_target(&state, p);
    memcpy(bytes, &state, sizeof(state));
    xsResult = xsInteger(ok);
}

void xs_sc_gaze_clear_target(xsMachine* the) {
    void* bytes = gaze_buffer(the, 0, sizeof(struct sc_gaze_state), "gaze state");
    struct sc_gaze_state state;
    memcpy(&state, bytes, sizeof(state));
    sc_gaze_clear_target(&state);
    memcpy(bytes, &state, sizeof(state));
}

void xs_sc_gaze_effective_torque(xsMachine* the) {
    void* bytes = gaze_buffer(the, 0, sizeof(struct sc_gaze_state), "gaze state");
    struct sc_gaze_state state;
    int requested = xsmcToInteger(xsArg(1));
    memcpy(&state, bytes, sizeof(state));
    xsResult = xsInteger(sc_gaze_effective_torque(&state, requested));
}

void xs_sc_gaze_set_explicit_torque(xsMachine* the) {
    void* bytes = gaze_buffer(the, 0, sizeof(struct sc_gaze_state), "gaze state");
    struct sc_gaze_state state;
    int enable = xsmcToInteger(xsArg(1));
    memcpy(&state, bytes, sizeof(state));
    sc_gaze_set_explicit_torque(&state, enable);
    memcpy(bytes, &state, sizeof(state));
}

void xs_sc_gaze_can_begin_temporary(xsMachine* the) {
    void* bytes = gaze_buffer(the, 0, sizeof(struct sc_gaze_state), "gaze state");
    struct sc_gaze_state state;
    memcpy(&state, bytes, sizeof(state));
    xsResult = xsInteger(sc_gaze_can_begin_temporary(&state));
}

void xs_sc_gaze_begin_temporary(xsMachine* the) {
    void* bytes = gaze_buffer(the, 0, sizeof(struct sc_gaze_state), "gaze state");
    struct sc_gaze_state state;
    memcpy(&state, bytes, sizeof(state));
    sc_gaze_begin_temporary(&state);
    memcpy(bytes, &state, sizeof(state));
}

void xs_sc_gaze_supersede_temporary(xsMachine* the) {
    void* bytes = gaze_buffer(the, 0, sizeof(struct sc_gaze_state), "gaze state");
    struct sc_gaze_state state;
    memcpy(&state, bytes, sizeof(state));
    sc_gaze_supersede_temporary(&state);
    memcpy(bytes, &state, sizeof(state));
}

void xs_sc_gaze_end_temporary(xsMachine* the) {
    void* bytes = gaze_buffer(the, 0, sizeof(struct sc_gaze_state), "gaze state");
    struct sc_gaze_state state;
    memcpy(&state, bytes, sizeof(state));
    sc_gaze_end_temporary(&state);
    memcpy(bytes, &state, sizeof(state));
}

void xs_sc_gaze_cancel_move(xsMachine* the) {
    void* bytes = gaze_buffer(the, 0, sizeof(struct sc_gaze_state), "gaze state");
    struct sc_gaze_state state;
    int should_release;
    memcpy(&state, bytes, sizeof(state));
    should_release = sc_gaze_cancel_move(&state);
    memcpy(bytes, &state, sizeof(state));
    xsResult = xsInteger(should_release);
}

void xs_sc_gaze_step(xsMachine* the) {
    void* state_bytes = gaze_buffer(the, 0, sizeof(struct sc_gaze_state), "gaze state");
    void* out_bytes = gaze_buffer(the, 1, sizeof(struct sc_gaze_step_out), "gaze step out");
    struct sc_gaze_state state;
    struct sc_gaze_step_out out;
    int64_t now_ms = (int64_t)xsmcToNumber(xsArg(2));
    int has_body_pose = xsmcToInteger(xsArg(3));
    struct sc_gaze_rotation body_pose;
    uint32_t travel_ms = (uint32_t)xsmcToUnsigned(xsArg(7));

    body_pose.y = xsmcToNumber(xsArg(4));
    body_pose.p = xsmcToNumber(xsArg(5));
    body_pose.r = xsmcToNumber(xsArg(6));

    memcpy(&state, state_bytes, sizeof(state));
    sc_gaze_step(&state, now_ms, has_body_pose, body_pose, travel_ms, &out);
    memcpy(state_bytes, &state, sizeof(state));
    memcpy(out_bytes, &out, sizeof(out));
    xsResult = xsInteger((xsIntegerValue)out.next_delay_ms);
}

void xs_sc_gaze_out_flags(xsMachine* the) {
    void* bytes = gaze_buffer(the, 0, sizeof(struct sc_gaze_step_out), "gaze step out");
    struct sc_gaze_step_out out;
    int flags;
    memcpy(&out, bytes, sizeof(out));
    flags = (out.update_eyes ? 1 : 0) | (out.release_torque ? 2 : 0) | (out.request_move ? 4 : 0);
    xsResult = xsInteger(flags);
}

void xs_sc_gaze_out_move_duration_ms(xsMachine* the) {
    void* bytes = gaze_buffer(the, 0, sizeof(struct sc_gaze_step_out), "gaze step out");
    struct sc_gaze_step_out out;
    memcpy(&out, bytes, sizeof(out));
    xsResult = xsInteger((xsIntegerValue)out.move_duration_ms);
}

void xs_sc_gaze_out_move_yaw(xsMachine* the) {
    void* bytes = gaze_buffer(the, 0, sizeof(struct sc_gaze_step_out), "gaze step out");
    struct sc_gaze_step_out out;
    memcpy(&out, bytes, sizeof(out));
    xsResult = xsNumber(out.move_target.y);
}

void xs_sc_gaze_out_move_pitch(xsMachine* the) {
    void* bytes = gaze_buffer(the, 0, sizeof(struct sc_gaze_step_out), "gaze step out");
    struct sc_gaze_step_out out;
    memcpy(&out, bytes, sizeof(out));
    xsResult = xsNumber(out.move_target.p);
}

void xs_sc_gaze_out_left_eye_x(xsMachine* the) {
    void* bytes = gaze_buffer(the, 0, sizeof(struct sc_gaze_step_out), "gaze step out");
    struct sc_gaze_step_out out;
    memcpy(&out, bytes, sizeof(out));
    xsResult = xsNumber(out.left_eye_x);
}

void xs_sc_gaze_out_left_eye_y(xsMachine* the) {
    void* bytes = gaze_buffer(the, 0, sizeof(struct sc_gaze_step_out), "gaze step out");
    struct sc_gaze_step_out out;
    memcpy(&out, bytes, sizeof(out));
    xsResult = xsNumber(out.left_eye_y);
}

void xs_sc_gaze_out_right_eye_x(xsMachine* the) {
    void* bytes = gaze_buffer(the, 0, sizeof(struct sc_gaze_step_out), "gaze step out");
    struct sc_gaze_step_out out;
    memcpy(&out, bytes, sizeof(out));
    xsResult = xsNumber(out.right_eye_x);
}

void xs_sc_gaze_out_right_eye_y(xsMachine* the) {
    void* bytes = gaze_buffer(the, 0, sizeof(struct sc_gaze_step_out), "gaze step out");
    struct sc_gaze_step_out out;
    memcpy(&out, bytes, sizeof(out));
    xsResult = xsNumber(out.right_eye_y);
}
