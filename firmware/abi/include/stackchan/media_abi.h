#pragma once
#include <stdint.h>

enum { SC_MP3_OPEN = 160, SC_MP3_FEED, SC_MP3_PUMP, SC_MP3_CLOSE };
enum { SC_MEDIA_NEED_INPUT, SC_MEDIA_FRAME, SC_MEDIA_ENDED, SC_MEDIA_SKIPPED };
enum { SC_MEDIA_CHUNK = 1024 };
struct sc_media_frame {
    uint32_t state, sample_rate, frames;
    uint32_t discard;  // Input: discard this frame (seek).
};
