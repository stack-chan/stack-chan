#pragma once
#include <stdint.h>

enum { SC_BALLOON_MAX_TEXT = 1024, SC_BALLOON_MAX_ROWS = 8, SC_BALLOON_AUTO = -32768 };
enum sc_balloon_tail { SC_BALLOON_AUTO_TAIL, SC_BALLOON_TOP_LEFT, SC_BALLOON_TOP_RIGHT,
                       SC_BALLOON_BOTTOM_LEFT, SC_BALLOON_BOTTOM_RIGHT };
struct sc_balloon_options { int16_t left, right, top, bottom, width, height; uint8_t tail, reserved; };
// Each explicit row has a byte length. The UTF-8 payload follows the header without terminators.
struct sc_balloon_header {
    struct sc_balloon_options options;
    uint16_t rows;
    uint16_t row_bytes[SC_BALLOON_MAX_ROWS];
};
