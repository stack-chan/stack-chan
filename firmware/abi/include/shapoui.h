#pragma once
#define SHAPOUI_ABI_VERSION 1
#include <stdint.h>

// v1. Tree numbers are generations supplied by the owner. IDs are never reused
// within a tree. No pointers, C++ types or enum-sized fields cross the boundary.
enum {
    SUI_VERSION = SHAPOUI_ABI_VERSION,
    SUI_CREATE = 1, SUI_SET = 2,
    SUI_TEXT = 1, SUI_VALUE = 2, SUI_COLOR = 3, SUI_TOP = 4,
    SUI_ABSOLUTE = 0, SUI_ROW = 1, SUI_COLUMN = 2, SUI_STACK = 3,
    SUI_CONTAINER = 1, SUI_LABEL, SUI_BUTTON, SUI_SLIDER, SUI_SCROLL, SUI_EXTENSION,
    SUI_PRESS = 1, SUI_CHANGE = 2
};

typedef struct sui_rect {
    int16_t x, y, width, height;
} sui_rect;

typedef struct sui_node {
    uint32_t session;
    uint16_t id, parent;
    uint16_t kind;  // renderer-specific variant, zero selects the component default
    uint16_t color;
    sui_rect bounds;
    char text[64];  // inline caption or variant payload
    uint8_t component, layout, gap, padding;
} sui_node;

typedef struct sui_request {
    uint16_t version;
    uint8_t operation, property;
    sui_node node;
} sui_request;

typedef struct sui_event {
    uint32_t session;
    uint16_t target;
    uint8_t type, final_value;
    int32_t value;
} sui_event;

#ifdef __cplusplus
static_assert(sizeof(sui_node) == 88 && sizeof(sui_request) == 92 && sizeof(sui_event) == 12);
#endif
