#include "xs.h"
#include "xsmc.h"
#include "stackchan_local_tts_trial.h"
#include <stdlib.h>
#include <string.h>

typedef struct { sc_local_tts_stream *stream; } LocalTtsRecord;
void xs_local_tts_destructor(void *data) {
    LocalTtsRecord *r = data;
    if (!r) return;
    sc_local_tts_stream_detach(r->stream);
    free(r);
}
static LocalTtsRecord *getRecord(xsMachine *the) {
    LocalTtsRecord *r = xsmcGetHostDataValidate(xsThis, xs_local_tts_destructor);
    if (!r) xsUnknownError("local TTS closed");
    return r;
}
void xs_local_tts_constructor(xsMachine *the) {
    LocalTtsRecord *r = calloc(1, sizeof(*r));
    if (!r) xsUnknownError("local TTS memory");
    xsmcSetHostData(xsThis, r);
}
void xs_local_tts_start(xsMachine *the) {
    if (xsmcArgc != 4 || xsmcTypeOf(xsArg(0)) != xsStringType ||
        xsmcTypeOf(xsArg(1)) != xsIntegerType || xsmcTypeOf(xsArg(2)) != xsIntegerType || xsmcTypeOf(xsArg(3)) != xsIntegerType)
        xsTypeError("local TTS expects text, preset, voice and speed");
    const int preset = xsmcToInteger(xsArg(1));
    const int voice = xsmcToInteger(xsArg(2));
    const int speed = xsmcToInteger(xsArg(3));
    if (preset < SC_KOME_MIN || preset > SC_MAME || voice < 0 || voice > (preset == SC_MAME ? 3 : 0) || speed < 25 || speed > 400)
        xsRangeError("local TTS preset");
    LocalTtsRecord *r = getRecord(the);
    if (r->stream) xsUnknownError("local TTS started");
    const char *text = xsmcToString(xsArg(0));
    const size_t bytes = strlen(text);
    if (!bytes || bytes > SC_LOCAL_TTS_MAX_TEXT_BYTES) xsRangeError("local TTS text bytes");
    const sc_local_tts_options options = {voice, speed / 100.0f, 1, 42};
    sc_local_tts_status status = sc_local_tts_start_preset(&sc_local_tts_esp_platform,
        (sc_local_tts_preset)preset, text, bytes, options, &r->stream);
    xsmcSetInteger(xsResult, status);
}
void xs_local_tts_read(xsMachine *the) {
    void *buffer;
    xsUnsignedValue bytes;
    xsmcGetBufferWritable(xsArg(0), &buffer, &bytes);
    if (!bytes || (bytes & 1) || ((uintptr_t)buffer & 1) || bytes > 2048)
        xsRangeError("local TTS PCM buffer");
    LocalTtsRecord *r = getRecord(the);
    if (!r->stream) xsUnknownError("local TTS not started");
    size_t count = 0;
    bool done = false;
    const sc_local_tts_status status = sc_local_tts_stream_read(r->stream, buffer, bytes / 2, &count, &done);
    if (status != SC_LOCAL_TTS_OK) xsUnknownError("local TTS render failed (%d)", status);
    xsmcSetInteger(xsResult, done ? -1 : (int)count);
}
void xs_local_tts_close(xsMachine *the) {
    LocalTtsRecord *r = xsmcGetHostDataValidate(xsThis, xs_local_tts_destructor);
    if (!r) return;
    xsmcSetHostData(xsThis, NULL);
    xs_local_tts_destructor(r);
}
