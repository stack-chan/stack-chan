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
