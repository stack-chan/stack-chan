#pragma once
#include <stdint.h>
enum {
    SC_WIDGET_CREATE = 370,
    SC_WIDGET_LABEL,
    SC_WIDGET_SCHEDULE,
    SC_WIDGET_SLIDER_VALUE,
    SC_WIDGET_BUTTON_COLOR = 375,
    SC_WIDGET_SCROLL_CHILD_TOP = 376,
    SC_WIDGET_CONTAINER = 1,
    SC_WIDGET_TEXT,
    SC_WIDGET_BUTTON,
    SC_WIDGET_SLIDER,
    SC_WIDGET_SCROLL_REGION = 5,
    SC_WIDGET_SCROLL_PIXELS = 38,
    SC_WIDGET_PASSWORD = 6,
    SC_WIDGET_ACTION_BUTTON = 7,
    SC_WIDGET_ROW_BUTTON = 8,
    SC_WIDGET_PLAIN_BUTTON = 9,
    SC_WIDGET_LEFT_TEXT = 11,
    SC_WIDGET_ICON = 12,
    SC_WIDGET_LEVEL_ROW = 13,
    SC_WIDGET_SCREEN_BACKGROUND = 10,
    SC_WIDGET_LIMIT = 16,
    SC_WIDGET_TAP_BASE = 0x73000000,
    SC_WIDGET_TAP_END = SC_WIDGET_TAP_BASE + 16,
    SC_WIDGET_TIMEOUT = 0x73010000,
    SC_WIDGET_SLIDE_BASE = 0x73020000,
    SC_WIDGET_SLIDE_END = SC_WIDGET_SLIDE_BASE + (SC_WIDGET_LIMIT + 1) * 256 - 1,
    SC_WIDGET_SCROLL_ZERO = 0x73030010,
    SC_WIDGET_PIXEL_SCROLL_ZERO = 0x73040200
};
static inline int sc_widget_is_button(uint16_t kind) {
    return kind == SC_WIDGET_BUTTON || (kind >= SC_WIDGET_ACTION_BUTTON && kind <= SC_WIDGET_PLAIN_BUTTON) ||
           kind == SC_WIDGET_LEVEL_ROW;
}
static inline int sc_widget_is_label(uint16_t kind) {
    return kind == SC_WIDGET_TEXT || kind == SC_WIDGET_LEFT_TEXT;
}
struct sc_widget_rect {
    int16_t x, y, width, height;
};
struct sc_widget {
    uint32_t session;
    uint16_t id, parent, kind, color;
    sc_widget_rect bounds;
    char text[64];
};
struct sc_widget_delay {
    uint32_t session, ms;
};
struct sc_widget_button_color {
    uint32_t session;
    uint16_t id, color;
};
struct sc_widget_child_top {
    uint32_t session;
    uint16_t id;
    int16_t top;
};
