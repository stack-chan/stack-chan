#pragma once
#include "local_tts_stream.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef enum { SC_KOME_MIN = 0, SC_KOME_STANDARD = 1, SC_MAME = 2 } sc_local_tts_preset;
// Both language adapters validate the same bounded request before starting a worker.
static inline bool sc_local_tts_valid_request(unsigned preset, unsigned voice, unsigned speed, unsigned volume) {
    return preset <= SC_MAME && voice <= (preset == SC_MAME ? 3u : 0u)
        && speed >= 25 && speed <= 400 && volume <= 1000;
}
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
#include <optional>
#include <string_view>
namespace stackchan::local_tts {
constexpr std::optional<sc_local_tts_preset> selectedPreset(std::string_view type) {
    if (type == "kome-min") return SC_KOME_MIN;
    if (type == "kome") return SC_KOME_STANDARD;
    if (type == "mame") return SC_MAME;
    return std::nullopt;
}
static_assert(!selectedPreset("") && !selectedPreset("formant") && !selectedPreset("unknown"));
static_assert(selectedPreset("kome-min") == SC_KOME_MIN && selectedPreset("kome") == SC_KOME_STANDARD
    && selectedPreset("mame") == SC_MAME);
}
#endif
