#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SC_LOCAL_TTS_SAMPLE_RATE 24000
#define SC_LOCAL_TTS_MAX_TEXT_BYTES 2048

typedef enum { SC_LOCAL_KOME, SC_LOCAL_MAME } sc_local_tts_kind;
typedef enum {
    SC_LOCAL_TTS_OK,
    SC_LOCAL_TTS_INVALID,
    SC_LOCAL_TTS_MEMORY,
    SC_LOCAL_TTS_MODEL,
    SC_LOCAL_TTS_TEXT,
    SC_LOCAL_TTS_EMPTY,
    SC_LOCAL_TTS_BUSY,
    SC_LOCAL_TTS_CANCELLED,
    SC_LOCAL_TTS_FAILED,
    SC_LOCAL_TTS_UNAVAILABLE,
    SC_LOCAL_TTS_OUTPUT_LIMIT
} sc_local_tts_status;

typedef struct sc_local_tts sc_local_tts;
typedef struct { const void *data; size_t size; } sc_local_tts_blob;
typedef struct {
    sc_local_tts_kind kind;
    sc_local_tts_blob voice;
    sc_local_tts_blob reading;
    sc_local_tts_blob english;
    bool internal_ram_only;
    bool models_in_flash;
    bool low_memory;
    size_t memory_limit;
} sc_local_tts_config;

typedef struct {
    int voice;
    float speed;
    float volume;
    uint32_t seed;
} sc_local_tts_options;
typedef struct {
    uint32_t samples;
    int64_t first_audio_us;
    int64_t total_us;
    size_t memory_peak;
} sc_local_tts_stats;

typedef bool (*sc_local_tts_write)(void *user, const int16_t *samples, size_t count);

/* モデルblobはdestroy完了まで有効であること。読みモデルは漢字対応に必須 */
sc_local_tts_status sc_local_tts_create(const sc_local_tts_config *config, sc_local_tts **out);
/* 同一engineのspeakはworker上で直列実行する。callbackのPCMは呼び出し中だけ有効 */
sc_local_tts_status sc_local_tts_speak(sc_local_tts *engine, const char *text, size_t bytes,
                                      sc_local_tts_options options, sc_local_tts_write write,
                                      void *user, sc_local_tts_stats *stats);
/* speak実行中に別タスクから呼び出せる。destroyはspeakとstopの完了を待ってから呼び出す */
void sc_local_tts_stop(sc_local_tts *engine);
void sc_local_tts_destroy(sc_local_tts *engine);

#ifdef __cplusplus
}
#endif
