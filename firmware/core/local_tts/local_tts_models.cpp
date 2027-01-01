#include "local_tts_models.h"
#ifdef STACKCHAN_LOCAL_TTS_EXTERNAL_MODELS
#include <atomic>
namespace {
std::atomic<const sc_local_tts_model_source*> externalSource{};
}
#else
#include "kome_tts.h"
#include "mame_tts.h"
#endif

void sc_local_tts_register_external_models(const sc_local_tts_model_source* source) {
#ifdef STACKCHAN_LOCAL_TTS_EXTERNAL_MODELS
    externalSource.store(source, std::memory_order_release);
#else
    (void)source;
#endif
}

static sc_local_tts_status startPreset(const sc_local_tts_platform *platform,
    sc_local_tts_preset preset, const char *text, size_t bytes, sc_local_tts_options options,
    sc_local_tts_stream **out, bool buffered) {
    if (!out) return SC_LOCAL_TTS_INVALID;
    *out = nullptr;
    if (preset < SC_KOME_MIN || preset > SC_MAME) return SC_LOCAL_TTS_INVALID;
#ifdef STACKCHAN_LOCAL_TTS_EXTERNAL_MODELS
    const auto* registered = externalSource.load(std::memory_order_acquire);
    if (!registered) return SC_LOCAL_TTS_UNAVAILABLE;
    const sc_local_tts_model_source source{static_cast<unsigned>(preset), registered->load, registered->release};
    return buffered ? sc_local_tts_stream_start_buffered(platform, nullptr, &source, text, bytes, options, out)
                    : sc_local_tts_stream_start_source(platform, &source, text, bytes, options, out);
#else
    sc_local_tts_config config{};
    config.low_memory = true;
    config.models_in_flash = true;
    // 固定revisionで両者の読みモデルのSHA256が同じ。フラッシュに一度だけ配置する
    const auto yomi = kome_tts_model_yomi();
    config.reading = {yomi.data, yomi.size};
    if (preset == SC_MAME) {
        config.kind = SC_LOCAL_MAME;
        const auto voice = mame_tts_model_voice();
        const auto english = mame_tts_model_english();
        config.voice = {voice.data, voice.size};
        config.english = {english.data, english.size};
    } else if (preset == SC_KOME_MIN || preset == SC_KOME_STANDARD) {
        config.kind = SC_LOCAL_KOME;
        const auto voice = preset == SC_KOME_MIN ? kome_tts_model_voice_min() : kome_tts_model_voice();
        const auto words = kome_tts_model_words();
        config.voice = {voice.data, voice.size};
        config.english = {words.data, words.size};
    } else return SC_LOCAL_TTS_INVALID;
    return buffered ? sc_local_tts_stream_start_buffered(platform, &config, nullptr, text, bytes, options, out)
                    : sc_local_tts_stream_start(platform, &config, text, bytes, options, out);
#endif
}

sc_local_tts_status sc_local_tts_start_preset(const sc_local_tts_platform *platform,
    sc_local_tts_preset preset, const char *text, size_t bytes, sc_local_tts_options options,
    sc_local_tts_stream **out) {
    return startPreset(platform, preset, text, bytes, options, out, false);
}

sc_local_tts_status sc_local_tts_start_preset_buffered(const sc_local_tts_platform *platform,
    sc_local_tts_preset preset, const char *text, size_t bytes, sc_local_tts_options options,
    sc_local_tts_stream **out) {
    return startPreset(platform, preset, text, bytes, options, out, true);
}
