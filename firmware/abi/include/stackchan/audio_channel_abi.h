#pragma once
#include <stdint.h>

enum sc_audio_channel { SC_AUDIO_MEDIA, SC_AUDIO_SPEECH, SC_AUDIO_SFX };
enum {
    SC_AUDIO_LEASE_OPEN = 600,
    SC_AUDIO_LEASE_CLOSE,
    SC_AUDIO_LEASE_ABORT,
    SC_AUDIO_START_SAY,
    SC_AUDIO_PLAY_SFX,
    SC_AUDIO_MEDIA_START,
    SC_AUDIO_MEDIA_STATE,
    SC_AUDIO_MEDIA_GAIN,
    SC_AUDIO_END_READ
};
enum { SC_AUDIO_ENDED = 0x1200000 };
enum sc_audio_media_state { SC_AUDIO_MEDIA_PLAYING, SC_AUDIO_MEDIA_PAUSED };
enum sc_audio_end_reason { SC_AUDIO_COMPLETED, SC_AUDIO_CANCELLED, SC_AUDIO_FAILED };
enum { SC_AUDIO_SAY_MAX_BYTES = 4096, SC_AUDIO_SFX_MAX_MS = 250 };

struct sc_audio_lease {
    uint32_t channel, id;
};
struct sc_audio_media_start {
    uint32_t id, milliseconds, bytes;
};
struct sc_audio_media_state_read {
    uint32_t id, state;
};
struct sc_audio_media_gain {
    uint32_t id;
    float gain;
};
// START_SAY begins with a lease ID followed by UTF-8 bytes, without a NUL.
// On success START_SAY and PLAY_SFX overwrite the first word with the playback ID.
struct sc_audio_sfx {
    uint32_t id, frequency_hz, duration_ms;
};
struct sc_audio_end {
    uint32_t id, reason;
    int32_t status;
};
