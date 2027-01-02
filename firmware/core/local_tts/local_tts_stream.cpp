#include "local_tts_stream.h"
#include "local_tts_segments.hpp"
#include <atomic>
#include <algorithm>
#include <cstring>
#include <new>

namespace {
constexpr uint32_t ringSize = SC_LOCAL_TTS_RING_SAMPLES;
static_assert((ringSize & (ringSize - 1)) == 0);
constexpr uint32_t available(uint32_t written, uint32_t read) { return written-read; }
constexpr uint32_t writable(uint32_t capacity, uint32_t written, uint32_t read) {
    return capacity-available(written, read);
}
constexpr bool ready(uint32_t queued, size_t minimum, bool done) { return done || queued >= minimum; }
// Exhaust every occupancy and legal single-step transfer for a small bounded
// ring, including counter wrap. Production uses these same unsigned relations.
constexpr bool boundedTransfers() {
    constexpr uint32_t capacity=8, origin=UINT32_MAX-4;
    for (uint32_t filled=0; filled<=capacity; ++filled) {
        const uint32_t written=origin+filled;
        for (uint32_t n=0;n<=capacity;++n) {
            if (n<=writable(capacity,written,origin) && available(written+n,origin)>capacity) return false;
            if (n<=available(written,origin) && available(written,origin+n)>capacity) return false;
            if (n>0 && ready(filled,n,false)!=(filled>=n)) return false;
            if (n>0 && !ready(filled,n,true)) return false;
        }
    }
    return true;
}
static_assert(boundedTransfers());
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
constexpr uint64_t activeBudgetUs = 30000000;
constexpr uint64_t consumerStallUs = activeBudgetUs + 5000000;
constexpr uint64_t outputBudgetUs = uint64_t(SC_LOCAL_TTS_MAX_STREAM_SAMPLES) * 1000000 / SC_LOCAL_TTS_SAMPLE_RATE;
// Wall bound includes real-time playback of the complete permitted output plus
// active synthesis/setup and handoff margin. It does not extend the active or
// no-progress deadlines.
constexpr uint64_t wallBudgetUs = consumerStallUs + outputBudgetUs;
static_assert(SC_LOCAL_TTS_MAX_STREAM_SAMPLES < UINT32_MAX);
constexpr bool activeExpired(uint64_t elapsed, uint64_t backpressure) {
    return elapsed >= backpressure && elapsed-backpressure >= activeBudgetUs;
}
static_assert(!activeExpired(31000000, 30000000));
static_assert(activeExpired(31000000, 1000000));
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
    char *longText{};
    bool utterance{};
    const char* input() const { return longText ? longText : text; }
    size_t bytes{};
    std::atomic<uint32_t> read{0}, written{0};
    std::atomic<bool> cancelled{false};
    StreamLifetime lifetime{};
    sc_local_tts_status result{SC_LOCAL_TTS_OK};
    uint64_t started{}, activeStarted{}, activeProgressStart{}, consumerStarted{}, consumerProgress{}, lastYield{}, lastCallback{};
    uint32_t consumerWritten{};
    bool hasCallback{};
    sc_local_tts_stream_metrics metrics{};
    bool deadline{}, outputLimit{};
};

static void release(sc_local_tts_stream *s) {
    if (s->pcm) s->platform.free_pcm(s->pcm);
    if (s->longText) s->platform.free_pcm(s->longText);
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

static bool budgetExpired(sc_local_tts_stream* s,uint64_t now) {
    if (activeExpired(now-s->activeStarted,s->metrics.progress_backpressure_us-s->activeProgressStart) ||
        now-s->started>=wallBudgetUs) {
        s->deadline=true;
        return true;
    }
    return false;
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
    if (count > SC_LOCAL_TTS_MAX_STREAM_SAMPLES - w) {
        s->outputLimit = true;
        return false;
    }
    // A vendor callback need not match the ring size. Publish bounded chunks
    // as space becomes available, resetting the stall deadline on progress.
    bool blocked=false;
    uint64_t blockedWait{};
    uint32_t blockedRead{};
    while (count) {
        if (s->cancelled.load(std::memory_order_acquire)) return false;
        const auto now = s->platform.now_us();
        const auto r = s->read.load(std::memory_order_acquire);
        if (blocked && r!=blockedRead) {
            // Only a confirmed consumer advance makes the preceding wait
            // legitimate output pacing. A terminal stall is never deducted.
            s->metrics.progress_backpressure_us += s->metrics.backpressure_us-blockedWait;
            blocked=false;
        }
        if (budgetExpired(s,now) || now-waited>=backpressureUs) {
            s->deadline = true;
            return false;
        }
        const auto n = std::min<size_t>(count, writable(ringSize,w,r));
        if (!n) {
            if (!blocked) {blocked=true;blockedWait=s->metrics.backpressure_us;blockedRead=r;}
            s->platform.sleep_ms(1);
            s->lastYield = s->platform.now_us();
            s->metrics.backpressure_us += s->lastYield - now;
            continue;
        }
        const auto index = w & (ringSize - 1);
        const auto first = std::min<size_t>(n, ringSize-index);
        std::memcpy(s->pcm+index,pcm,first*sizeof(int16_t));
        if (n>first) std::memcpy(s->pcm,pcm+first,(n-first)*sizeof(int16_t));
        w += static_cast<uint32_t>(n);
        pcm += n; count -= n;
        s->written.store(w, std::memory_order_release);
        waited = s->platform.now_us();
    }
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
    s->started = s->activeStarted = s->lastYield = s->platform.now_us();
    s->metrics.preset = s->source.load ? s->source.preset : UINT32_MAX;
    void *modelOwner = nullptr;
    auto result = isCancelled(s) ? SC_LOCAL_TTS_CANCELLED : SC_LOCAL_TTS_OK;
    if (result == SC_LOCAL_TTS_OK && s->source.load)
        result = s->source.load(s->source.preset, isCancelled, s, &s->config, &modelOwner);
    if (result == SC_LOCAL_TTS_OK) {
        cooperate(s);
        result = isCancelled(s) ? SC_LOCAL_TTS_CANCELLED : budgetExpired(s,s->platform.now_us()) ? SC_LOCAL_TTS_FAILED : sc_local_tts_create(&s->config, &engine);
    }
    if (result == SC_LOCAL_TTS_OK) {
        cooperate(s);
        if (s->cancelled.load()) result = SC_LOCAL_TTS_CANCELLED;
        else if (budgetExpired(s,s->platform.now_us())) result = SC_LOCAL_TTS_FAILED;
        else {
            for (size_t offset=0; offset<s->bytes && result==SC_LOCAL_TTS_OK;) {
                if (isCancelled(s)) { result=SC_LOCAL_TTS_CANCELLED; break; }
                if (budgetExpired(s,s->platform.now_us())) { result=SC_LOCAL_TTS_FAILED; break; }
                if (offset) {
                    s->activeStarted=s->platform.now_us();
                    s->activeProgressStart=s->metrics.progress_backpressure_us;
                }
                const auto remaining=std::string_view(s->input()+offset,s->bytes-offset);
                const size_t bytes=s->utterance ? stackchan::local_tts::localSegment(remaining) : remaining.size();
                if (!bytes) { result=SC_LOCAL_TTS_INVALID; break; }
                const auto synthesisStart=s->platform.now_us();
                result=sc_local_tts_speak(engine,remaining.data(),bytes,s->options,enqueue,s,nullptr);
                s->metrics.synthesis_us+=s->platform.now_us()-synthesisStart;
                offset+=bytes;
            }
        }
    }
    sc_local_tts_destroy(engine);
    if (modelOwner) s->source.release(modelOwner);
    budgetExpired(s,s->platform.now_us());
    if (s->deadline) result = SC_LOCAL_TTS_FAILED;
    else if (s->cancelled.load()) result = SC_LOCAL_TTS_CANCELLED;
    else if (s->outputLimit) result = SC_LOCAL_TTS_OUTPUT_LIMIT;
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

static sc_local_tts_status start(bool utterance, const sc_local_tts_platform *p,
    const sc_local_tts_config *c, const sc_local_tts_model_source *source, const char *text, size_t bytes,
    sc_local_tts_options options, sc_local_tts_stream **out) {
    if (!out) return SC_LOCAL_TTS_INVALID;
    *out = nullptr;
    if (!p || !p->spawn || !p->sleep_ms || !p->now_us || !p->alloc_pcm || !p->free_pcm ||
        ((c != nullptr) == (source != nullptr)) || (source && (!source->load || !source->release)) || !text || !bytes || bytes > (utterance ? SC_LOCAL_TTS_MAX_UTTERANCE_BYTES : SC_LOCAL_TTS_MAX_TEXT_BYTES)) return SC_LOCAL_TTS_INVALID;
    bool expected = false;
    if (!leased.compare_exchange_strong(expected, true)) return SC_LOCAL_TTS_BUSY;
    auto *s = new (std::nothrow) sc_local_tts_stream{*p, c ? *c : sc_local_tts_config{}, options};
    if (!s) {
        leased.store(false);
        return SC_LOCAL_TTS_MEMORY;
    }
    if (source) s->source = *source;
    s->utterance=utterance;
    if (bytes>SC_LOCAL_TTS_MAX_TEXT_BYTES) {
        s->longText=static_cast<char*>(p->alloc_pcm(bytes+1));
        if (!s->longText) {release(s);return SC_LOCAL_TTS_MEMORY;}
    }
    auto* input=s->longText?s->longText:s->text;
    std::memcpy(input,text,bytes);
    input[bytes]='\0';
    s->bytes = bytes;
    s->consumerStarted = s->consumerProgress = p->now_us();
    s->pcm = static_cast<int16_t *>(p->alloc_pcm(ringSize * sizeof(int16_t)));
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
    return start(false,p, config, nullptr, text, bytes, options, out);
}

sc_local_tts_status sc_local_tts_stream_start_source(const sc_local_tts_platform *p,
    const sc_local_tts_model_source *source, const char *text, size_t bytes,
    sc_local_tts_options options, sc_local_tts_stream **out) {
    return start(false,p, nullptr, source, text, bytes, options, out);
}

sc_local_tts_status sc_local_tts_stream_start_utterance(const sc_local_tts_platform *p,
    const sc_local_tts_config *config, const sc_local_tts_model_source *source,
    const char *text, size_t bytes, sc_local_tts_options options, sc_local_tts_stream **out) {
    return start(true,p,config,source,text,bytes,options,out);
}

static sc_local_tts_poll_result poll(sc_local_tts_stream *s, int16_t *dst, size_t capacity,
    size_t minimumReady, bool failFast) {
    const auto fail = [](sc_local_tts_status status) -> sc_local_tts_poll_result {
        return {SC_LOCAL_TTS_ERROR, status, 0};
    };
    if (!s || !dst || !capacity || !minimumReady || minimumReady > ringSize) return fail(SC_LOCAL_TTS_INVALID);
    if (s->cancelled.load(std::memory_order_acquire)) return fail(SC_LOCAL_TTS_CANCELLED);
    auto r = s->read.load(std::memory_order_relaxed);
    const bool finishedProducing = s->lifetime.workerDone();
    const auto w = s->written.load(std::memory_order_acquire);
    const auto now = s->platform.now_us();
    if (w != s->consumerWritten) {
        s->consumerWritten=w;
        s->consumerProgress=now;
    }
    if (!finishedProducing && (now - s->consumerProgress >= consumerStallUs ||
                               now - s->consumerStarted >= wallBudgetUs)) {
        sc_local_tts_stream_cancel(s);
        return fail(SC_LOCAL_TTS_FAILED);
    }
    if (finishedProducing && failFast && s->result != SC_LOCAL_TTS_OK)
        return fail(s->result);
    if (!ready(available(w,r),minimumReady,finishedProducing)) return {SC_LOCAL_TTS_PENDING, SC_LOCAL_TTS_OK, 0};
    const size_t n = std::min<size_t>(available(w,r), capacity);
    if (!n) {
        if (!finishedProducing) return {SC_LOCAL_TTS_PENDING, SC_LOCAL_TTS_OK, 0};
        if (s->result != SC_LOCAL_TTS_OK) return fail(s->result);
        return {SC_LOCAL_TTS_END, SC_LOCAL_TTS_OK, 0};
    }
    const auto index=r & (ringSize-1);
    const auto first=std::min<size_t>(n,ringSize-index);
    std::memcpy(dst,s->pcm+index,first*sizeof(int16_t));
    if(n>first) std::memcpy(dst+first,s->pcm,(n-first)*sizeof(int16_t));
    s->read.store(r + static_cast<uint32_t>(n), std::memory_order_release);
    return {SC_LOCAL_TTS_SAMPLES, SC_LOCAL_TTS_OK, n};
}

sc_local_tts_poll_result sc_local_tts_stream_poll(sc_local_tts_stream *s, int16_t *dst, size_t capacity) {
    return poll(s, dst, capacity, 1, false);
}
sc_local_tts_poll_result sc_local_tts_stream_poll_ready(sc_local_tts_stream *s, int16_t *dst,
    size_t capacity, size_t minimum_ready) {
    return poll(s, dst, capacity, minimum_ready, true);
}

void sc_local_tts_stream_cancel(sc_local_tts_stream *s) {
    if (s) s->cancelled.store(true, std::memory_order_release);
}
void sc_local_tts_stream_detach(sc_local_tts_stream *s) {
    if (!s) return;
    sc_local_tts_stream_cancel(s);
    if (s->lifetime.arrive(Arrival::consumer)) release(s);
}
