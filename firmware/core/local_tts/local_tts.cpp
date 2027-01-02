#include "local_tts.h"
#include "kome_tts.h"
#include "mame_tts.h"
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <new>

static_assert(KOME_TTS_SAMPLE_RATE == SC_LOCAL_TTS_SAMPLE_RATE);
static_assert(MAME_TTS_SAMPLE_RATE == SC_LOCAL_TTS_SAMPLE_RATE);

struct sc_local_tts {
    sc_local_tts_kind kind;
    kome_tts_t *kome{};
    mame_tts_t *mame{};
    enum State { idle, active, cancelled }; std::atomic<State> state{idle};
};

static sc_local_tts_status map(kome_tts_err_t error) {
    switch (error) {
    case KOME_TTS_OK: return SC_LOCAL_TTS_OK;
    case KOME_TTS_ERR_ARG: return SC_LOCAL_TTS_INVALID;
    case KOME_TTS_ERR_MEMORY: return SC_LOCAL_TTS_MEMORY;
    case KOME_TTS_ERR_MODEL: return SC_LOCAL_TTS_MODEL;
    case KOME_TTS_ERR_TEXT: return SC_LOCAL_TTS_TEXT;
    case KOME_TTS_ERR_EMPTY: return SC_LOCAL_TTS_EMPTY;
    case KOME_TTS_ERR_BUSY: return SC_LOCAL_TTS_BUSY;
    case KOME_TTS_CANCELLED: return SC_LOCAL_TTS_CANCELLED;
    }
    return SC_LOCAL_TTS_FAILED;
}

static sc_local_tts_status map(mame_tts_err_t error) {
    switch (error) {
    case MAME_TTS_OK: return SC_LOCAL_TTS_OK;
    case MAME_TTS_ERR_ARG: return SC_LOCAL_TTS_INVALID;
    case MAME_TTS_ERR_MEMORY: return SC_LOCAL_TTS_MEMORY;
    case MAME_TTS_ERR_MODEL: return SC_LOCAL_TTS_MODEL;
    case MAME_TTS_ERR_TEXT: return SC_LOCAL_TTS_TEXT;
    case MAME_TTS_ERR_EMPTY: return SC_LOCAL_TTS_EMPTY;
    case MAME_TTS_ERR_BUSY: return SC_LOCAL_TTS_BUSY;
    case MAME_TTS_CANCELLED: return SC_LOCAL_TTS_CANCELLED;
    }
    return SC_LOCAL_TTS_FAILED;
}

static bool valid(sc_local_tts_blob blob) {
    return (!!blob.data) == (!!blob.size);
}

sc_local_tts_status sc_local_tts_create(const sc_local_tts_config *c, sc_local_tts **out) {
    if (!out) return SC_LOCAL_TTS_INVALID;
    *out = nullptr;
    if (!c || !valid(c->voice) || !valid(c->reading) || !valid(c->english) ||
        !c->voice.size || !c->reading.size ||
        (c->kind != SC_LOCAL_KOME && c->kind != SC_LOCAL_MAME))
        return SC_LOCAL_TTS_INVALID;
    auto *engine = new (std::nothrow) sc_local_tts{c->kind};
    if (!engine) return SC_LOCAL_TTS_MEMORY;
    sc_local_tts_status result;
    if (c->kind == SC_LOCAL_KOME) {
        kome_tts_config_t config{
            {c->voice.data, c->voice.size}, {c->reading.data, c->reading.size},
            {c->english.data, c->english.size}, c->internal_ram_only, c->models_in_flash,
            c->low_memory, c->memory_limit
        };
        result = map(kome_tts_create(&config, &engine->kome));
    } else {
        mame_tts_config_t config{
            {c->voice.data, c->voice.size}, {c->reading.data, c->reading.size},
            {c->english.data, c->english.size}, c->internal_ram_only, c->models_in_flash,
            c->low_memory, c->memory_limit
        };
        result = map(mame_tts_create(&config, &engine->mame));
    }
    if (result != SC_LOCAL_TTS_OK) {
        sc_local_tts_destroy(engine);
        return result;
    }
    *out = engine;
    return result;
}

struct PcmSink {
    sc_local_tts *engine;
    sc_local_tts_write write;
    void *user;
    bool invalid{false};
};
static bool onPcm(void *user, const int16_t *pcm, size_t count) {
    auto *sink = static_cast<PcmSink *>(user);
    if (!pcm || count == 0 || count > 128) {
        sink->invalid = true;
        return false;
    }
    if (sink->engine->state.load() == sc_local_tts::cancelled) return false;
    if (!sink->write(sink->user, pcm, count)) {
        sink->engine->state.store(sc_local_tts::cancelled);
        return false;
    }
    return true;
}

static bool validText(const char *text, size_t bytes) {
    for (size_t i = 0; i < bytes;) {
        auto c = static_cast<uint8_t>(text[i++]);
        if (c < 0x80) {
            if ((c < 0x20 && c != '\n' && c != '\r' && c != '\t') || c == 0x7f) return false;
            continue;
        }
        size_t tail;
        uint32_t value, minimum;
        if (c >= 0xc2 && c <= 0xdf) { tail = 1; value = c & 0x1f; minimum = 0x80; }
        else if (c >= 0xe0 && c <= 0xef) { tail = 2; value = c & 0x0f; minimum = 0x800; }
        else if (c >= 0xf0 && c <= 0xf4) { tail = 3; value = c & 7; minimum = 0x10000; }
        else return false;
        if (tail > bytes - i) return false;
        for (size_t n = 0; n < tail; ++n) {
            c = static_cast<uint8_t>(text[i++]);
            if ((c & 0xc0) != 0x80) return false;
            value = (value << 6) | (c & 0x3f);
        }
        if (value < minimum || value > 0x10ffff || (value >= 0xd800 && value <= 0xdfff)) return false;
    }
    return true;
}
sc_local_tts_status sc_local_tts_speak(sc_local_tts *engine, const char *text, size_t bytes,
                                      sc_local_tts_options options, sc_local_tts_write write,
                                      void *user, sc_local_tts_stats *stats) {
    if (stats) *stats = {};
    if (!engine || !text || !bytes || bytes > SC_LOCAL_TTS_MAX_TEXT_BYTES || !write ||
        !validText(text, bytes) || !(options.speed >= 0.25f && options.speed <= 4.0f) ||
        !(options.volume >= 0.0f && options.volume <= 1.0f) ||
        options.voice < 0 || options.voice > (engine->kind == SC_LOCAL_KOME ? 0 : 3))
        return SC_LOCAL_TTS_INVALID;
    auto expected = sc_local_tts::idle;
    if (!engine->state.compare_exchange_strong(expected, sc_local_tts::active)) return SC_LOCAL_TTS_BUSY;
    auto *terminated = static_cast<char *>(std::malloc(bytes + 1));
    if (!terminated) {
        engine->state.store(sc_local_tts::idle);
        return SC_LOCAL_TTS_MEMORY;
    }
    std::memcpy(terminated, text, bytes);
    terminated[bytes] = '\0';
    PcmSink sink{engine, write, user};
    sc_local_tts_status result;
    if (engine->kind == SC_LOCAL_KOME) {
        kome_tts_options_t opts = KOME_TTS_OPTIONS_DEFAULT();
        opts.speed = options.speed;
        opts.volume = options.volume;
        opts.seed = options.seed;
        result = map(kome_tts_speak(engine->kome, terminated, &opts, onPcm, &sink));
        if (stats) {
            kome_tts_stats_t s{};
            kome_tts_get_stats(engine->kome, &s);
            *stats = {s.samples, s.first_audio_us, s.total_us, s.memory_peak};
        }
    } else {
        mame_tts_options_t opts = MAME_TTS_OPTIONS_DEFAULT();
        opts.voice = options.voice;
        opts.speed = options.speed;
        opts.volume = options.volume;
        opts.seed = options.seed;
        result = map(mame_tts_speak(engine->mame, terminated, &opts, onPcm, &sink));
        if (stats) {
            mame_tts_stats_t s{};
            mame_tts_get_stats(engine->mame, &s);
            *stats = {s.samples, s.first_audio_us, s.total_us, s.memory_peak};
        }
    }
    std::free(terminated);
    if (sink.invalid) result = SC_LOCAL_TTS_FAILED;
    if (engine->state.exchange(sc_local_tts::idle) == sc_local_tts::cancelled && !sink.invalid)
        result = SC_LOCAL_TTS_CANCELLED;
    return result;
}

void sc_local_tts_stop(sc_local_tts *engine) {
    if (!engine) return;
    auto expected = sc_local_tts::active;
    if (!engine->state.compare_exchange_strong(expected, sc_local_tts::cancelled)) return;
    if (engine->kome) kome_tts_stop(engine->kome);
    if (engine->mame) mame_tts_stop(engine->mame);
}

void sc_local_tts_destroy(sc_local_tts *engine) {
    if (!engine) return;
    if (engine->kome) kome_tts_destroy(engine->kome);
    if (engine->mame) mame_tts_destroy(engine->mame);
    delete engine;
}
