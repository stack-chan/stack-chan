#include "local_tts_stream.h"
#include <atomic>
#include <algorithm>
#include <cstring>
#include <new>

namespace {
constexpr uint32_t ringSize = SC_LOCAL_TTS_RING_SAMPLES;
static_assert((ringSize & (ringSize - 1)) == 0);
enum class Arrival : unsigned { consumer = 1, worker = 2 };
constexpr unsigned flag(Arrival a) { return static_cast<unsigned>(a); }
constexpr Arrival other(Arrival a) {
    return a == Arrival::consumer ? Arrival::worker : Arrival::consumer;
}
// There are exactly two legal arrival orders. Only the second arrival owns
// destruction; the atomic exchange below implements this same transition.
constexpr bool releases(unsigned previous, Arrival a) { return previous == flag(other(a)); }
static_assert(!releases(0, Arrival::consumer) && !releases(0, Arrival::worker));
static_assert(releases(flag(Arrival::consumer), Arrival::worker));
static_assert(releases(flag(Arrival::worker), Arrival::consumer));
static_assert(!releases(flag(Arrival::worker), Arrival::worker));
static_assert(!releases(flag(Arrival::consumer), Arrival::consumer));
class StreamLifetime {
    std::atomic<unsigned> arrivals_{0};
public:
    bool arrive(Arrival party) {
        return releases(arrivals_.fetch_or(flag(party), std::memory_order_acq_rel), party);
    }
    bool workerDone() const {
        return (arrivals_.load(std::memory_order_acquire) & flag(Arrival::worker)) != 0;
    }
};
constexpr uint64_t backpressureUs = 2000000;
constexpr uint64_t maxSpeechUs = 30000000;
constexpr uint64_t computeSliceUs = 250000;
std::atomic<bool> leased{false};
}
struct sc_local_tts_stream {
    sc_local_tts_platform platform;
    sc_local_tts_config config;
    sc_local_tts_options options;
    sc_local_tts_model_source source{};
    int16_t *pcm{};
    char text[SC_LOCAL_TTS_MAX_TEXT_BYTES + 1]{};
    size_t bytes{};
    std::atomic<uint32_t> read{0}, written{0};
    std::atomic<bool> cancelled{false};
    StreamLifetime lifetime{};
    sc_local_tts_status result{SC_LOCAL_TTS_OK};
    uint64_t started{}, consumerStarted{}, lastYield{}, lastCallback{};
    bool hasCallback{};
    sc_local_tts_stream_metrics metrics{};
    bool deadline{}, buffered{}, overflow{};
};

static void release(sc_local_tts_stream *s) {
    if (s->pcm) s->platform.free_pcm(s->pcm);
    delete s;
    leased.store(false, std::memory_order_release);
}

// Yield only at worker-owned boundaries, not while holding the SD bus.
static void cooperate(sc_local_tts_stream *s) {
    if (s->cancelled.load(std::memory_order_acquire)) return;
    const auto now = s->platform.now_us();
    if (now - s->lastYield < computeSliceUs) return;
    s->platform.sleep_ms(1);
    s->lastYield = s->platform.now_us();
    s->metrics.cooperative_us += s->lastYield - now;
    ++s->metrics.yields;
}

static bool enqueue(void *user, const int16_t *pcm, size_t count) {
    auto *s = static_cast<sc_local_tts_stream *>(user);
    auto waited = s->platform.now_us();
    if (s->hasCallback)
        s->metrics.max_callback_gap_us = std::max(s->metrics.max_callback_gap_us, waited - s->lastCallback);
    else {
        s->hasCallback = true;
        s->metrics.first_pcm_us = waited - s->started;
    }
    s->lastCallback = waited;
    uint32_t w = s->written.load(std::memory_order_relaxed);
    if (s->buffered) {
        if (s->cancelled.load(std::memory_order_acquire)) return false;
        if (waited - s->started >= maxSpeechUs) {
            s->deadline = true;
            return false;
        }
        if (count > SC_LOCAL_TTS_BUFFERED_SAMPLES - w) {
            s->overflow = true;
            return false;
        }
        std::memcpy(s->pcm + w, pcm, count * sizeof(int16_t));
        s->written.store(w + static_cast<uint32_t>(count), std::memory_order_release);
        cooperate(s);
        return !s->cancelled.load(std::memory_order_acquire);
    }
    for (;;) {
        if (s->cancelled.load(std::memory_order_acquire)) return false;
        const auto now = s->platform.now_us();
        if (now - s->started >= maxSpeechUs || now - waited >= backpressureUs) {
            s->deadline = true;
            return false;
        }
        auto r = s->read.load(std::memory_order_acquire);
        if (count <= ringSize - (w - r)) break;
        const auto before = s->platform.now_us();
        s->platform.sleep_ms(1);
        s->lastYield = s->platform.now_us();
        s->metrics.backpressure_us += s->lastYield - before;
    }
    for (size_t i = 0; i < count; ++i) s->pcm[(w + i) & (ringSize - 1)] = pcm[i];
    s->written.store(w + static_cast<uint32_t>(count), std::memory_order_release);
    cooperate(s);
    return !s->cancelled.load(std::memory_order_acquire);
}

static bool isCancelled(void *arg) {
    auto *s = static_cast<sc_local_tts_stream *>(arg);
    return s->cancelled.load(std::memory_order_acquire);
}

static void run(void *arg) {
    auto *s = static_cast<sc_local_tts_stream *>(arg);
    sc_local_tts *engine = nullptr;
    s->started = s->lastYield = s->platform.now_us();
    s->metrics.preset = s->source.load ? s->source.preset : UINT32_MAX;
    void *modelOwner = nullptr;
    auto result = isCancelled(s) ? SC_LOCAL_TTS_CANCELLED : SC_LOCAL_TTS_OK;
    if (result == SC_LOCAL_TTS_OK && s->source.load)
        result = s->source.load(s->source.preset, isCancelled, s, &s->config, &modelOwner);
    if (result == SC_LOCAL_TTS_OK) {
        cooperate(s);
        result = isCancelled(s) ? SC_LOCAL_TTS_CANCELLED : sc_local_tts_create(&s->config, &engine);
    }
    if (result == SC_LOCAL_TTS_OK) {
        cooperate(s);
        if (s->cancelled.load()) result = SC_LOCAL_TTS_CANCELLED;
        else {
            const auto synthesisStart = s->platform.now_us();
            result = sc_local_tts_speak(engine, s->text, s->bytes, s->options, enqueue, s, nullptr);
            s->metrics.synthesis_us = s->platform.now_us() - synthesisStart;
        }
    }
    sc_local_tts_destroy(engine);
    if (modelOwner) s->source.release(modelOwner);
    if (s->deadline) result = SC_LOCAL_TTS_FAILED;
    else if (s->cancelled.load()) result = SC_LOCAL_TTS_CANCELLED;
    else if (s->overflow) result = SC_LOCAL_TTS_OUTPUT_LIMIT;
    s->result = result;
    s->metrics.kind = s->config.kind;
    s->metrics.samples = s->written.load(std::memory_order_relaxed);
    s->metrics.result = result;
    s->metrics.worker_us = s->platform.now_us() - s->started;
    const auto metrics = s->metrics;
    const auto report = s->platform.report;
    if (s->lifetime.arrive(Arrival::worker)) release(s);
    if (report) report(&metrics);
}

static sc_local_tts_status start(const sc_local_tts_platform *p,
    const sc_local_tts_config *c, const sc_local_tts_model_source *source, const char *text, size_t bytes,
    sc_local_tts_options options, sc_local_tts_stream **out, bool buffered = false) {
    if (!out) return SC_LOCAL_TTS_INVALID;
    *out = nullptr;
    if (!p || !p->spawn || !p->sleep_ms || !p->now_us || !p->alloc_pcm || !p->free_pcm ||
        (!c && (!source || !source->load || !source->release)) || !text || !bytes || bytes > SC_LOCAL_TTS_MAX_TEXT_BYTES) return SC_LOCAL_TTS_INVALID;
    bool expected = false;
    if (!leased.compare_exchange_strong(expected, true)) return SC_LOCAL_TTS_BUSY;
    auto *s = new (std::nothrow) sc_local_tts_stream{*p, c ? *c : sc_local_tts_config{}, options};
    if (!s) {
        leased.store(false);
        return SC_LOCAL_TTS_MEMORY;
    }
    if (source) s->source = *source;
    s->buffered = buffered;
    std::memcpy(s->text, text, bytes);
    s->text[bytes] = '\0';
    s->bytes = bytes;
    s->consumerStarted = p->now_us();
    s->pcm = static_cast<int16_t *>(p->alloc_pcm((buffered ? SC_LOCAL_TTS_BUFFERED_SAMPLES : ringSize) * sizeof(int16_t)));
    if (!s->pcm || !p->spawn(run, s)) {
        release(s);
        return SC_LOCAL_TTS_MEMORY;
    }
    *out = s;
    return SC_LOCAL_TTS_OK;
}

sc_local_tts_status sc_local_tts_stream_start(const sc_local_tts_platform *p,
    const sc_local_tts_config *config, const char *text, size_t bytes,
    sc_local_tts_options options, sc_local_tts_stream **out) {
    return start(p, config, nullptr, text, bytes, options, out);
}

sc_local_tts_status sc_local_tts_stream_start_source(const sc_local_tts_platform *p,
    const sc_local_tts_model_source *source, const char *text, size_t bytes,
    sc_local_tts_options options, sc_local_tts_stream **out) {
    return start(p, nullptr, source, text, bytes, options, out);
}

sc_local_tts_status sc_local_tts_stream_start_buffered(const sc_local_tts_platform *p,
    const sc_local_tts_config *config, const sc_local_tts_model_source *source, const char *text, size_t bytes,
    sc_local_tts_options options, sc_local_tts_stream **out) {
    if (!out || (!!config == !!source)) {
        if (out) *out = nullptr;
        return SC_LOCAL_TTS_INVALID;
    }
    return start(p, config, source, text, bytes, options, out, true);
}

sc_local_tts_poll_result sc_local_tts_stream_poll(sc_local_tts_stream *s, int16_t *dst, size_t capacity) {
    const auto fail = [](sc_local_tts_status status) -> sc_local_tts_poll_result {
        return {SC_LOCAL_TTS_ERROR, status, 0};
    };
    if (!s || !dst || !capacity) return fail(SC_LOCAL_TTS_INVALID);
    if (s->cancelled.load(std::memory_order_acquire)) return fail(SC_LOCAL_TTS_CANCELLED);
    auto r = s->read.load(std::memory_order_relaxed);
    const bool finishedProducing = s->lifetime.workerDone();
    if (!finishedProducing && s->platform.now_us() - s->consumerStarted >= maxSpeechUs + 5000000) {
        sc_local_tts_stream_cancel(s);
        return fail(SC_LOCAL_TTS_FAILED);
    }
    if (s->buffered) {
        if (!finishedProducing) return {SC_LOCAL_TTS_PENDING, SC_LOCAL_TTS_OK, 0};
        if (s->result != SC_LOCAL_TTS_OK) return fail(s->result);
    }
    const auto w = s->written.load(std::memory_order_acquire);
    const size_t n = std::min<size_t>(w-r, capacity);
    if (!n) {
        if (!finishedProducing) return {SC_LOCAL_TTS_PENDING, SC_LOCAL_TTS_OK, 0};
        if (s->result != SC_LOCAL_TTS_OK) return fail(s->result);
        return {SC_LOCAL_TTS_END, SC_LOCAL_TTS_OK, 0};
    }
    if (s->buffered) std::memcpy(dst, s->pcm + r, n * sizeof(int16_t));
    else for (size_t i = 0; i < n; ++i) dst[i] = s->pcm[(r + i) & (ringSize - 1)];
    s->read.store(r + static_cast<uint32_t>(n), std::memory_order_release);
    return {SC_LOCAL_TTS_SAMPLES, SC_LOCAL_TTS_OK, n};
}

void sc_local_tts_stream_cancel(sc_local_tts_stream *s) {
    if (s) s->cancelled.store(true, std::memory_order_release);
}
void sc_local_tts_stream_detach(sc_local_tts_stream *s) {
    if (!s) return;
    sc_local_tts_stream_cancel(s);
    if (s->lifetime.arrive(Arrival::consumer)) release(s);
}
