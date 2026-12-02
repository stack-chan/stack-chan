#pragma once
#include <stdint.h>
#define SC_OPUS_OPEN 510u
#define SC_OPUS_ENCODE 511u
#define SC_OPUS_DECODE 512u
#define SC_OPUS_CLOSE 513u
#define SC_OPUS_PACKET_BYTES 1275u
#define SC_OPUS_CAPTURE_SAMPLES 960u
#define SC_OPUS_RENDER_SAMPLES 2880u
struct sc_opus_format {
    uint32_t sample_rate, frame_ms;
};
struct sc_opus_encode {
    int16_t pcm[SC_OPUS_CAPTURE_SAMPLES];
    uint8_t packet[SC_OPUS_PACKET_BYTES];
};
struct sc_opus_decode {
    uint32_t length;
    uint8_t packet[SC_OPUS_PACKET_BYTES];
    uint8_t padding;
    int16_t pcm[SC_OPUS_RENDER_SAMPLES];
};
