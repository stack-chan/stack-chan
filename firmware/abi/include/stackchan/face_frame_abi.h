#pragma once
#include "mod_abi.h"
#include "scene_abi.h"

// A display sample, never a reference into the audio, camera or input services.
enum { SC_FACE_FRAME_READ = 649 };
struct sc_face_hand {
    uint32_t visible, shape;
    float x, y, rotation;
};
struct sc_face_frame {
    uint32_t token, now_ms, revision, speaking;
    struct sc_face_motion_pose pose;
    int32_t scene, reaction, effect;
    uint32_t effect_start_ms, turn, contacts;
    int32_t x, y, x2, y2;
    struct sc_face_hand hands[2];
    uint32_t animated, hands_mask;
    struct sc_visual_key visual;
};
