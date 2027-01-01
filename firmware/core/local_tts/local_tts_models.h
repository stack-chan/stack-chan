#pragma once
#include "local_tts_stream.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef enum { SC_KOME_MIN, SC_KOME_STANDARD, SC_MAME } sc_local_tts_preset;
// External model sources must have static lifetime and be registered before use.
void sc_local_tts_register_external_models(const sc_local_tts_model_source* source);
sc_local_tts_status sc_local_tts_start_preset(const sc_local_tts_platform *platform,
    sc_local_tts_preset preset, const char *text, size_t bytes, sc_local_tts_options options,
    sc_local_tts_stream **out);
sc_local_tts_status sc_local_tts_start_preset_buffered(const sc_local_tts_platform *platform,
    sc_local_tts_preset preset, const char *text, size_t bytes, sc_local_tts_options options,
    sc_local_tts_stream **out);
#ifdef __cplusplus
}
#endif
