#pragma once
#include "local_tts.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SC_LOCAL_TTS_RING_SAMPLES 8192
#define SC_LOCAL_TTS_MAX_UTTERANCE_BYTES 4096
/* Per-stream output bound, independent of input bytes and ring capacity. */
#define SC_LOCAL_TTS_MAX_STREAM_SAMPLES (60u * SC_LOCAL_TTS_SAMPLE_RATE)
typedef struct sc_local_tts_stream sc_local_tts_stream;
typedef struct {
    // UINT32_MAX indicates a caller-supplied model configuration.
    uint32_t preset, kind, samples, yields;
    sc_local_tts_status result;
    // Relative worker time to first callback; synthesis excludes load/create/destroy.
    uint64_t first_pcm_us, synthesis_us, worker_us, max_callback_gap_us;
    uint64_t backpressure_us, progress_backpressure_us, cooperative_us;
} sc_local_tts_stream_metrics;
typedef struct {
    bool (*spawn)(void (*run)(void *), void *arg);
    void (*sleep_ms)(uint32_t);
    uint64_t (*now_us)(void);
    void *(*alloc_pcm)(size_t);
    void (*free_pcm)(void *);
    // Optional synchronous terminal report; do not retain the metrics pointer.
    void (*report)(const sc_local_tts_stream_metrics *);
} sc_local_tts_platform;

typedef bool (*sc_local_tts_cancel_check)(void *user);
typedef struct {
    unsigned preset;
    sc_local_tts_status (*load)(unsigned preset, sc_local_tts_cancel_check, void *cancel_user,
                                sc_local_tts_config *config, void **model_owner);
    void (*release)(void *model_owner);
} sc_local_tts_model_source;

/* モデルとplatformはworker終了まで有効。所有者操作は同一タスクから呼ぶ */
sc_local_tts_status sc_local_tts_stream_start(const sc_local_tts_platform *platform,
    const sc_local_tts_config *config, const char *text, size_t bytes,
    sc_local_tts_options options, sc_local_tts_stream **out);

/* loadはworker上で一度実行し、ownerはengine destroy後に解放する。 */
sc_local_tts_status sc_local_tts_stream_start_source(const sc_local_tts_platform *platform,
    const sc_local_tts_model_source *source, const char *text, size_t bytes,
    sc_local_tts_options options, sc_local_tts_stream **out);

/* Internal standard renderer: one worker, engine, model owner and bounded ring
   for all segments. The existing single-preset APIs remain unchanged. */
sc_local_tts_status sc_local_tts_stream_start_utterance(const sc_local_tts_platform *platform,
    const sc_local_tts_config *config, const sc_local_tts_model_source *source,
    const char *text, size_t bytes, sc_local_tts_options options, sc_local_tts_stream **out);

/* A single delivery relation shared by native, C++ MOD and XS adapters. */
typedef enum { SC_LOCAL_TTS_PENDING, SC_LOCAL_TTS_SAMPLES, SC_LOCAL_TTS_END, SC_LOCAL_TTS_ERROR } sc_local_tts_poll_kind;
typedef struct {
    sc_local_tts_poll_kind kind;
    sc_local_tts_status status;  /* non-OK only for ERROR */
    size_t samples;              /* positive only for SAMPLES */
} sc_local_tts_poll_result;
sc_local_tts_poll_result sc_local_tts_stream_poll(sc_local_tts_stream *s, int16_t *dst, size_t capacity);
/* Wait for a bounded initial supply without allocating another PCM buffer.
   A completed shorter successful utterance is ready; a terminal failure
   never exposes any further samples to a speaker consumer. */
sc_local_tts_poll_result sc_local_tts_stream_poll_ready(sc_local_tts_stream *s, int16_t *dst,
    size_t capacity, size_t minimum_ready);
void sc_local_tts_stream_cancel(sc_local_tts_stream *s);
/* detach後はstreamを再参照しない。workerが終了するまで排他を保持する */
void sc_local_tts_stream_detach(sc_local_tts_stream *s);
#ifdef __cplusplus
}
#endif
