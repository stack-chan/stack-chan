#pragma once
#include <stdint.h>

// READ: positive sample count, SC_BUSY if not ready, zero only when drained.
enum { SC_LOCAL_SPEECH_START = 105, SC_LOCAL_SPEECH_READ, SC_LOCAL_SPEECH_CLOSE };
enum { SC_LOCAL_SPEECH_KOME_MIN = 0, SC_LOCAL_SPEECH_KOME_STANDARD = 1, SC_LOCAL_SPEECH_MAME = 2 };
enum { SC_LOCAL_SPEECH_MAX_TEXT = 2048, SC_LOCAL_SPEECH_CHUNK = 512, SC_LOCAL_SPEECH_RATE = 24000 };
struct sc_local_speech_options {
    uint8_t preset, voice;
    uint16_t speedPercent, volumePermille, reserved;
};
