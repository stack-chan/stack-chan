#pragma once
#include <stdint.h>

enum { SC_SCENE_START = 550, SC_SCENE_CLOSE, SC_SCENE_EVENT_READ, SC_SCENE_EVENT_BASE = 0x76000000 };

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
    SC_SCENE_WIRE_AUDIO = 1u << 5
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

struct sc_scene_notice {
    uint32_t id, offset_ms;
    int32_t tag;
    uint16_t kind, reserved;
};
