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

enum {
    SC_SCENE_START = 550,
    SC_SCENE_CLOSE,
    SC_SCENE_EVENT_READ,
    SC_SCENE_START_VISUAL,
    SC_SCENE_EVENT_BASE = 0x76000000
};

enum {
    SC_SCENE_WIRE_SEGMENTS = 16,
    SC_SCENE_WIRE_MARKERS = 8,
    SC_SCENE_WIRE_LIGHTS = 8,
    SC_SCENE_ASSET_KEY = 40,
    SC_SCENE_WIRE_NECK = 1u << 0,
    SC_SCENE_WIRE_EXPRESSION = 1u << 1,
    SC_SCENE_WIRE_HANDS = 1u << 2,
    SC_SCENE_WIRE_EFFECT = 1u << 3,
    SC_SCENE_WIRE_LIGHT = 1u << 4,
    SC_SCENE_WIRE_AUDIO = 1u << 5,
    SC_SCENE_WIRE_RESOURCES = (1u << 6) - 1u
};

enum sc_scene_wire_kind {
    SC_SCENE_MARKER = 0,
    SC_SCENE_COMPLETED = 1,
    SC_SCENE_CANCELLED = 2,
    SC_SCENE_REPLACED = 3,
    SC_SCENE_EXPRESSION = 16,
    SC_SCENE_HAND = 17,
    SC_SCENE_EFFECT = 18,
    SC_SCENE_SFX = 19,
    SC_SCENE_PROP = 20
};

enum { SC_SCENE_YAW = 0, SC_SCENE_PITCH = 1, SC_SCENE_ROLL = 2 };

struct sc_scene_wire_segment {
    uint32_t offset_ms, duration_ms;
    float value;
    uint16_t track;
    uint8_t mode, curve;
};

struct sc_scene_wire_marker {
    uint32_t offset_ms;
    int32_t tag;
    uint16_t kind, reserved;
    char key[SC_SCENE_ASSET_KEY];
};

struct sc_scene_wire_light {
    uint32_t offset_ms, duration_ms, period_ms;
    float hue_deg, sat, val;
    uint8_t pattern, curve, hue_mode, reserved;
};

struct sc_scene_start {
    uint32_t id, resource_mask, duration_ms;
    uint8_t lane, policy, loop, segment_count, event_count, light_count;
    uint16_t reserved;
    struct sc_scene_wire_segment segments[SC_SCENE_WIRE_SEGMENTS];
    struct sc_scene_wire_marker events[SC_SCENE_WIRE_MARKERS];
    struct sc_scene_wire_light lights[SC_SCENE_WIRE_LIGHTS];
};

// A single admission controls the callback schedule and optional 3D track.
// The legacy 560..563 packets and the plain 550 packet keep their layouts.
struct sc_scene_visual {
    uint32_t count, hands_mask;
    struct sc_visual_key keys[SC_SCENE_CUES];
};
struct sc_scene_start_visual {
    struct sc_scene_start scene;
    struct sc_scene_visual visual;
};

struct sc_scene_notice {
    uint32_t id, offset_ms;
    int32_t tag;
    uint16_t kind, reserved;
};

// Rules shared by the guest builder and host ABI decoder. No allocation or I/O.
static inline uint32_t sc_scene_wire_cue_resource(uint16_t kind) {
    switch (kind) {
    case SC_SCENE_EXPRESSION:
        return SC_SCENE_WIRE_EXPRESSION;
    case SC_SCENE_HAND:
    case SC_SCENE_PROP:
        return SC_SCENE_WIRE_HANDS;
    case SC_SCENE_EFFECT:
        return SC_SCENE_WIRE_EFFECT;
    case SC_SCENE_SFX:
        return SC_SCENE_WIRE_AUDIO;
    default:
        return 0;
    }
}

static inline int sc_scene_wire_cue_named(uint16_t kind) {
    return kind == SC_SCENE_HAND || kind == SC_SCENE_PROP || kind == SC_SCENE_EFFECT;
}

static inline int sc_scene_wire_offset_valid(const struct sc_scene_start* scene, uint32_t offset) {
    return !scene->duration_ms || offset < scene->duration_ms ||
           (!scene->loop && offset == scene->duration_ms);
}

// prefix_count excludes candidate and is bounded by SC_SCENE_WIRE_SEGMENTS.
static inline int sc_scene_wire_segment_ordered(const struct sc_scene_start* scene, unsigned prefix_count,
                                                uint16_t track, uint32_t offset) {
    for (unsigned i = prefix_count; i != 0; --i) {
        const struct sc_scene_wire_segment* prev = &scene->segments[i - 1];
        if (prev->track != track)
            continue;
        const uint64_t end = (uint64_t)prev->offset_ms + prev->duration_ms;
        return offset > end || (offset == end && prev->duration_ms);
    }
    return 1;
}

static inline int sc_scene_wire_light_ordered(const struct sc_scene_start* scene, unsigned prefix_count,
                                              uint32_t offset) {
    return !prefix_count || offset >= scene->lights[prefix_count - 1].offset_ms;
}

// Counts must already be bounded by the packet array sizes.
static inline uint32_t sc_scene_wire_usage(const struct sc_scene_start* scene) {
    uint32_t used = 0;
    if (scene->segment_count)
        used |= SC_SCENE_WIRE_NECK;
    if (scene->light_count)
        used |= SC_SCENE_WIRE_LIGHT;
    for (unsigned i = 0; i < scene->event_count; ++i)
        used |= sc_scene_wire_cue_resource(scene->events[i].kind);
    return used;
}
