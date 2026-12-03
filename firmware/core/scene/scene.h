#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    SC_SCENE_MAX_TRACKS = 8,
    SC_SCENE_MAX_ACTIVE = 6,
    SC_SCENE_MAX_SEGMENTS = 16,
    SC_SCENE_MAX_EVENTS = 8
};

enum sc_resource_bit {
    SC_RES_NECK = 1u << 0,
    SC_RES_EXPRESSION = 1u << 1,
    SC_RES_HANDS = 1u << 2,
    SC_RES_EFFECT = 1u << 3,
    SC_RES_LIGHT = 1u << 4
};

enum sc_scene_lane {
    SC_LANE_IDLE = 0,
    SC_LANE_ACTIVITY = 1,
    SC_LANE_REACTION = 2,
    SC_LANE_EXCLUSIVE = 3
};

enum sc_scene_policy {
    SC_POLICY_REPLACE = 0,
    SC_POLICY_REJECT = 1
};

enum sc_track_mode {
    SC_TRACK_POS_ABS = 0,
    SC_TRACK_POS_REL = 1,
    SC_TRACK_VELOCITY = 2
};

enum sc_curve {
    SC_CURVE_STEP = 0,
    SC_CURVE_LINEAR = 1,
    SC_CURVE_QUAD_OUT = 2,
    SC_CURVE_COSINE_IN_OUT = 3,
    SC_CURVE_NATIVE = 4
};

struct sc_track_segment {
    uint16_t track_id;
    uint32_t offset_ms;
    uint32_t duration_ms;
    uint8_t mode;
    uint8_t curve;
    float value;
};

struct sc_scene_event {
    uint32_t offset_ms;
    uint16_t kind;
    int32_t payload;
};

struct sc_scene_desc {
    uint32_t owner_id;
    uint32_t resource_mask;
    uint32_t duration_ms;
    uint8_t lane;
    uint8_t policy;
    uint8_t loop;
    uint8_t segment_count;
    uint8_t event_count;
    struct sc_track_segment segments[SC_SCENE_MAX_SEGMENTS];
    struct sc_scene_event events[SC_SCENE_MAX_EVENTS];
};

struct sc_track_sample {
    uint8_t active;
    uint8_t mode;
    uint32_t scene_id;
    float value;
};

struct sc_track_cmd {
    uint16_t track_id;
    uint8_t mode;
    uint8_t curve;
    uint32_t scene_id;
    uint32_t remaining_ms;
    float value;
};

struct sc_scene_step_out {
    struct sc_track_sample samples[SC_SCENE_MAX_TRACKS];
    uint8_t cmd_count;
    struct sc_track_cmd cmds[SC_SCENE_MAX_TRACKS];
    uint8_t event_count;
    struct sc_scene_event events[SC_SCENE_MAX_EVENTS];
    uint32_t active_resources;
    uint8_t exclusive_active;
    int32_t next_delay_ms;
};

struct sc_scene_slot {
    uint8_t active;
    uint8_t has_stepped;
    uint32_t scene_id;
    uint32_t track_mask;
    int64_t start_ms;
    int64_t prev_elapsed_ms;
    uint32_t prev_cycle;
    struct sc_scene_desc desc;
};

struct sc_track_state {
    float pos;
    float vel;
    float seg_start_pos;
    float seg_target_pos;
    int64_t vel_last_ms;
    int64_t vel_end_ms;
    uint32_t owner_scene_id;
    uint32_t owner_cycle;
    int16_t owner_seg_idx;
    uint8_t vel_active;
    uint8_t was_velocity;
};

struct sc_scene_engine {
    uint32_t next_scene_id;
    struct sc_scene_slot slots[SC_SCENE_MAX_ACTIVE];
    struct sc_track_state tracks[SC_SCENE_MAX_TRACKS];
};

void sc_scene_init(struct sc_scene_engine* engine);
void sc_scene_reset(struct sc_scene_engine* engine);

uint32_t sc_scene_start(
    struct sc_scene_engine* engine,
    const struct sc_scene_desc* desc,
    int64_t now_ms);

int sc_scene_cancel(struct sc_scene_engine* engine, uint32_t scene_id);
uint32_t sc_scene_cancel_owner(struct sc_scene_engine* engine, uint32_t owner_id);

void sc_scene_step(
    struct sc_scene_engine* engine,
    int64_t now_ms,
    struct sc_scene_step_out* out);

#ifdef __cplusplus
}
#endif
