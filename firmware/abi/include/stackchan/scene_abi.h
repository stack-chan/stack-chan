#pragma once
#include <stdint.h>
enum { SC_SCENE_PLAY = 560, SC_SCENE_POLL, SC_SCENE_STOP, SC_SCENE_CUES = 8 };
struct sc_cue {
    uint32_t offset_ms, action;
};
struct sc_cue_plan {
    uint32_t duration_ms, count;
    struct sc_cue cues[SC_SCENE_CUES];
};
struct sc_cue_batch {
    int32_t next_ms;
    uint32_t count, actions[SC_SCENE_CUES];
};

enum { SC_SCENE_ANIMATE = 563 };
struct sc_visual_hand {
    float x, y, yaw, pitch, roll, curl[4];
};
struct sc_visual_key {
    uint32_t ms;
    float x, y, z, yaw, pitch, roll, scale;
    struct sc_visual_hand hands[2];
};
struct sc_animation {
    struct sc_cue_plan plan;
    uint32_t count, hands_mask;
    struct sc_visual_key keys[SC_SCENE_CUES];
};
