#include "local_speech_host.h"
#include "local_tts_esp.h"
#include "local_tts_models.h"
#include "stackchan/local_speech_abi.h"
#include "stackchan/mod_abi.h"
#include <cstring>

static_assert(int(SC_LOCAL_SPEECH_KOME_MIN) == int(SC_KOME_MIN));
static_assert(int(SC_LOCAL_SPEECH_KOME_STANDARD) == int(SC_KOME_STANDARD));
static_assert(int(SC_LOCAL_SPEECH_MAME) == int(SC_MAME));
static_assert(SC_LOCAL_SPEECH_RATE == SC_LOCAL_TTS_SAMPLE_RATE);
static_assert(SC_LOCAL_SPEECH_MAX_TEXT == SC_LOCAL_TTS_MAX_TEXT_BYTES);

namespace {
sc_local_tts_stream *stream{};
int32_t status(sc_local_tts_status s) {
    switch (s) {
    case SC_LOCAL_TTS_OK: return SC_OK;
    case SC_LOCAL_TTS_BUSY: return SC_BUSY;
    case SC_LOCAL_TTS_MEMORY: case SC_LOCAL_TTS_OUTPUT_LIMIT: return SC_LIMIT;
    case SC_LOCAL_TTS_INVALID: return SC_INVALID;
    case SC_LOCAL_TTS_UNAVAILABLE: return SC_UNAVAILABLE;
    default: return SC_IO;
    }
}
}
int32_t sc_local_speech_host_call(uint32_t op, uint8_t *data, uint32_t size) {
    switch (op) {
    case SC_LOCAL_SPEECH_CLOSE:
        if (size) return SC_INVALID;
        sc_local_tts_stream_detach(stream);
        stream = nullptr;
        return SC_OK;
    case SC_LOCAL_SPEECH_START: {
        if (stream) return SC_BUSY;
        if (!data || size <= sizeof(sc_local_speech_options) ||
            size > sizeof(sc_local_speech_options) + SC_LOCAL_SPEECH_MAX_TEXT) return SC_INVALID;
        sc_local_speech_options opts{};
        std::memcpy(&opts, data, sizeof(opts));
        if (opts.reserved || !sc_local_tts_valid_request(opts.preset, opts.voice, opts.speedPercent, opts.volumePermille)) return SC_INVALID;
        return status(sc_local_tts_start_preset(&sc_local_tts_esp_platform,
            static_cast<sc_local_tts_preset>(opts.preset),
            reinterpret_cast<const char *>(data + sizeof(opts)), size - sizeof(opts),
            {opts.voice, float(opts.speedPercent) / 100, float(opts.volumePermille) / 1000, 42},
            &stream));
    }
    case SC_LOCAL_SPEECH_READ: {
        if (!stream) return SC_UNAVAILABLE;
        if (!data || !size || (size & 1) || size > 2 * SC_LOCAL_SPEECH_CHUNK) return SC_INVALID;
        int16_t pcm[SC_LOCAL_SPEECH_CHUNK];
        const auto result = sc_local_tts_stream_poll(stream, pcm, size / sizeof(int16_t));
        switch (result.kind) {
        case SC_LOCAL_TTS_PENDING: return SC_BUSY;
        case SC_LOCAL_TTS_END: return 0;
        case SC_LOCAL_TTS_ERROR: return status(result.status);
        case SC_LOCAL_TTS_SAMPLES:
            std::memcpy(data, pcm, result.samples * sizeof(int16_t));
            return result.samples;
        }
        return SC_IO;
    }
    default: return SC_UNAVAILABLE;
    }
}
