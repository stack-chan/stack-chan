#include "../local_tts.h"
#include "kome_tts.h"
#include "mame_tts.h"
#include <cassert>
#include <cstring>
#include <cstdio>
#include <initializer_list>

struct kome_tts {};
struct mame_tts {};
static kome_tts k;
static mame_tts m;
static int creates, destroys, stops;
static bool fail_create, bad_pcm;
static const int16_t pcm[] = {1, -2, 3};
static kome_tts_stats_t ks;
static mame_tts_stats_t ms;

kome_tts_err_t kome_tts_create(const kome_tts_config_t *c, kome_tts_t **out) {
    assert(c->voice.size == 2 && c->yomi.size == 3 && c->words.size == 5);
    assert(c->low_memory && c->models_in_flash && c->memory_limit == 12345);
    ++creates;
    *out = fail_create ? nullptr : &k;
    return fail_create ? KOME_TTS_ERR_MODEL : KOME_TTS_OK;
}
mame_tts_err_t mame_tts_create(const mame_tts_config_t *c, mame_tts_t **out) {
    assert(c->voice.size == 2 && c->yomi.size == 3 && c->english.size == 5);
    assert(c->low_memory && c->models_in_flash && c->memory_limit == 12345);
    ++creates;
    *out = fail_create ? nullptr : &m;
    return fail_create ? MAME_TTS_ERR_MODEL : MAME_TTS_OK;
}
void kome_tts_destroy(kome_tts_t *e) { assert(e == &k); ++destroys; }
void mame_tts_destroy(mame_tts_t *e) { assert(e == &m); ++destroys; }
void kome_tts_stop(kome_tts_t *e) { assert(e == &k); ++stops; }
void mame_tts_stop(mame_tts_t *e) { assert(e == &m); ++stops; }

kome_tts_err_t kome_tts_speak(kome_tts_t *e, const char *text, const kome_tts_options_t *o,
                              kome_tts_write_t write, void *user) {
    assert(e == &k && std::strcmp(text, "abc") == 0);
    assert(o->speed == 1 && o->volume == 0.5 && o->seed == 42);
    ks = {};
    ks.first_audio_us = 100;
    ks.total_us = 200;
    ks.memory_peak = 300;
    if (!write(user, pcm, bad_pcm ? 129 : 3)) return KOME_TTS_CANCELLED;
    ks.samples = 3;
    return write(user, pcm, 3) ? (ks.samples += 3, KOME_TTS_OK) : KOME_TTS_CANCELLED;
}
mame_tts_err_t mame_tts_speak(mame_tts_t *e, const char *text, const mame_tts_options_t *o,
                              mame_tts_write_t write, void *user) {
    assert(e == &m && std::strcmp(text, "abc") == 0);
    assert(o->speed == 1 && o->volume == 0.5 && o->seed == 42 && o->voice == 3);
    ms = {};
    ms.first_audio_us = 400;
    ms.total_us = 500;
    ms.memory_peak = 600;
    if (!write(user, pcm, bad_pcm ? 129 : 3)) return MAME_TTS_CANCELLED;
    ms.samples = 3;
    return write(user, pcm, 3) ? (ms.samples += 3, MAME_TTS_OK) : MAME_TTS_CANCELLED;
}
void kome_tts_get_stats(const kome_tts_t *, kome_tts_stats_t *s) { *s = ks; }
void mame_tts_get_stats(const mame_tts_t *, mame_tts_stats_t *s) { *s = ms; }

struct Sink { sc_local_tts *engine; int callbacks; bool stop; bool abort; sc_local_tts_options options; };
static bool write(void *u, const int16_t *data, size_t count) {
    auto *s = static_cast<Sink *>(u);
    assert(count == 3 && std::memcmp(data, pcm, sizeof pcm) == 0);
    ++s->callbacks;
    assert(sc_local_tts_speak(s->engine, "abc", 3, s->options, write, s, nullptr) == SC_LOCAL_TTS_BUSY);
    if (s->stop) sc_local_tts_stop(s->engine);
    return !s->abort;
}
int main() {
    char a[2]{}, b[3]{}, c[5]{};
    for (auto kind : {SC_LOCAL_KOME, SC_LOCAL_MAME}) {
        sc_local_tts_config config{kind, {a, 2}, {b, 3}, {c, 5}, false, true, true, 12345};
        sc_local_tts *e = nullptr;
        fail_create = true;
        assert(sc_local_tts_create(&config, &e) == SC_LOCAL_TTS_MODEL && !e);
        fail_create = false;
        assert(sc_local_tts_create(&config, &e) == SC_LOCAL_TTS_OK && e);
        Sink sink{e, 0, false, false, {kind == SC_LOCAL_KOME ? 0 : 3, 1, 0.5, 42}};
        sc_local_tts_stats stats;
        assert(sc_local_tts_speak(e, "abc", 3, sink.options, write, &sink, &stats) == SC_LOCAL_TTS_OK);
        assert(sink.callbacks == 2 && stats.samples == 6);
        assert(stats.first_audio_us == (kind == SC_LOCAL_KOME ? 100 : 400));
        assert(sc_local_tts_speak(e, "a\0b", 3, sink.options, write, &sink, &stats) == SC_LOCAL_TTS_INVALID);
        assert(sc_local_tts_speak(e, "\xc0\xaf", 2, sink.options, write, &sink, &stats) == SC_LOCAL_TTS_INVALID);
        sink.stop = true;
        sink.callbacks = 0;
        assert(sc_local_tts_speak(e, "abc", 3, sink.options, write, &sink, &stats) == SC_LOCAL_TTS_CANCELLED);
        assert(sink.callbacks == 1);
        sink.stop = false;
        sink.abort = true;
        assert(sc_local_tts_speak(e, "abc", 3, sink.options, write, &sink, &stats) == SC_LOCAL_TTS_CANCELLED);
        sink.abort = false;
        bad_pcm = true;
        assert(sc_local_tts_speak(e, "abc", 3, sink.options, write, &sink, &stats) == SC_LOCAL_TTS_FAILED);
        bad_pcm = false;
        assert(sc_local_tts_speak(e, "abc", 3, sink.options, write, &sink, &stats) == SC_LOCAL_TTS_OK);
        sc_local_tts_destroy(e);
    }
    assert(creates == 4 && destroys == 2 && stops == 2);
    puts("local_tts: 2 engines, error/cancel/busy/reopen/PCM/stats passed");
}
