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
    if (!sc_local_tts_valid_request((unsigned)preset, (unsigned)voice, (unsigned)speed, 1000))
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
    const sc_local_tts_poll_result result = sc_local_tts_stream_poll(r->stream, buffer, bytes / 2);
    switch (result.kind) {
    case SC_LOCAL_TTS_PENDING: xsmcSetInteger(xsResult, 0); break;
    case SC_LOCAL_TTS_END: xsmcSetInteger(xsResult, -1); break;
    case SC_LOCAL_TTS_SAMPLES: xsmcSetInteger(xsResult, (int)result.samples); break;
    case SC_LOCAL_TTS_ERROR: xsUnknownError("local TTS render failed (%d)", result.status); break;
    }
}
void xs_local_tts_close(xsMachine *the) {
    LocalTtsRecord *r = xsmcGetHostDataValidate(xsThis, xs_local_tts_destructor);
    if (!r) return;
    xsmcSetHostData(xsThis, NULL);
    xs_local_tts_destructor(r);
}
