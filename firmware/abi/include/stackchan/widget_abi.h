#pragma once
#include "shapoui.h"
enum {
    SC_UI_REQUEST = 370,
    SC_WIDGET_SCHEDULE = 372,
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
    SC_WIDGET_STENCIL = 14,
    SC_WIDGET_SEEK = 15,
    SC_WIDGET_SEEK_DISABLED = 16,
    SC_WIDGET_FLAT_BUTTON = 17,
    SC_WIDGET_PARAGRAPH = 18,
    SC_WIDGET_IMAGE64 = 19,
    SC_WIDGET_BRAND_TEXT = 20,
    SC_WIDGET_STYLED_BOX = 21,
    SC_WIDGET_STYLED_BUTTON = 22,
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
           kind == SC_WIDGET_LEVEL_ROW || kind == SC_WIDGET_FLAT_BUTTON || kind == SC_WIDGET_STYLED_BUTTON;
}
struct sc_widget_box_style {
    uint16_t foreground, border, pressed;
    uint8_t border_width, opacity, left_aligned, inset;
};
struct sc_widget_box_caption {
    struct sc_widget_box_style style;
    char caption[54];
};
static inline int sc_widget_is_slider(uint16_t kind) {
    return kind == SC_WIDGET_SLIDER || kind == SC_WIDGET_SEEK;
}
static inline int sc_widget_is_label(uint16_t kind) {
    return kind == SC_WIDGET_TEXT || kind == SC_WIDGET_LEFT_TEXT || kind == SC_WIDGET_PARAGRAPH || kind == SC_WIDGET_BRAND_TEXT;
}
typedef sui_rect sc_widget_rect;
typedef sui_node sc_widget;
static inline uint8_t sc_component(uint16_t kind) {
    if (sc_widget_is_button(kind)) return SUI_BUTTON;
    if (sc_widget_is_label(kind)) return SUI_LABEL;
    if (sc_widget_is_slider(kind) || kind == SC_WIDGET_SEEK_DISABLED) return SUI_SLIDER;
    if (kind == SC_WIDGET_CONTAINER) return SUI_CONTAINER;
    if (kind == SC_WIDGET_SCROLL_REGION) return SUI_SCROLL;
    return SUI_EXTENSION;
}
struct sc_widget_span {
    uint8_t x, y, width, height;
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

// The host event loop transports one uint32_t per notification.
static inline uint32_t sc_slider_event(sui_event event) {
    return SC_WIDGET_SLIDE_BASE + ((uint32_t)event.target << 8) +
           (event.final_value ? 128u : 0u) + (uint32_t)event.value;
}
