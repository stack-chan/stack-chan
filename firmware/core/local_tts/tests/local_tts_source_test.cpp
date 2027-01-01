#include "../local_tts_models.h"
#include "../../../ports/esp_idf/target/local_speech_render.hpp"
#include <cassert>
#include <cstdlib>
#include <string>
#include <optional>
#include <utility>

namespace {
void (*pending)(void*){};
void* pendingArg{};
uint64_t clockUs{};
int loads{}, releases{}, creates{}, destroys{}, fallbackCalls{}, sampleWrites{};
bool ownerAlive{}, engineAlive{}, cancelInLoader{}, detachInLoader{}, denySpawn{};
bool expectPrepared{}, speakerPrepared{};
int successfulLoads = -1;
unsigned lastPreset{};
unsigned speakChunks=1, reportCalls{};
uint64_t advancePerChunk{};
sc_local_tts_stream* cancelOnYield{};
sc_local_tts_stream_metrics lastMetrics{};
void report(const sc_local_tts_stream_metrics* metrics) { lastMetrics=*metrics; ++reportCalls; }

bool spawn(void (*run)(void*), void* arg) {
    if (expectPrepared) assert(speakerPrepared);
    if (denySpawn) return false;
    assert(!pending);
    pending = run;
    pendingArg = arg;
    return true;
}
void worker() {
    auto run = std::exchange(pending, nullptr);
    assert(run);
    run(pendingArg);
}
void sleep(uint32_t ms) {
    clockUs += ms * 1000u;
    if (cancelOnYield) {
        sc_local_tts_stream_cancel(cancelOnYield);
        cancelOnYield=nullptr;
    }
    if (pending) worker();
}
uint64_t now() { return clockUs; }
const sc_local_tts_platform platform{spawn, sleep, now, std::malloc, std::free, report};
sc_local_tts_status load(unsigned preset, sc_local_tts_cancel_check cancel, void* cancelUser,
                         sc_local_tts_config* config, void** owner) {
    assert(!ownerAlive && !engineAlive && !cancel(cancelUser));
    ++loads;
    lastPreset = preset;
    *owner = std::malloc(1);
    assert(*owner);
    ownerAlive = true;
    config->voice = {*owner, 1};
    if (cancelInLoader || detachInLoader) {
        auto* stream = static_cast<sc_local_tts_stream*>(cancelUser);
        if (detachInLoader) sc_local_tts_stream_detach(stream);
        else sc_local_tts_stream_cancel(stream);
        assert(cancel(cancelUser));
        sc_local_tts_stream* other{};
        const sc_local_tts_config config{};
        assert(sc_local_tts_stream_start(&platform, &config, "x", 1, {}, &other) == SC_LOCAL_TTS_BUSY);
        return SC_LOCAL_TTS_CANCELLED;
    }
    if (successfulLoads == 0) return SC_LOCAL_TTS_UNAVAILABLE;
    if (successfulLoads > 0) --successfulLoads;
    return SC_LOCAL_TTS_OK;
}
void release(void* owner) {
    assert(ownerAlive && !engineAlive);
    ownerAlive = false;
    ++releases;
    std::free(owner);
}
const sc_local_tts_model_source source{SC_KOME_MIN, load, release};
sc_local_tts_stream* start() {
    sc_local_tts_stream* s{};
    assert(sc_local_tts_stream_start_source(&platform, &source, "x", 1, {}, &s) == SC_LOCAL_TTS_OK);
    return s;
}
sc_local_tts_status read(sc_local_tts_stream* stream, size_t& count, bool& done) {
    int16_t sample[2]{};
    return sc_local_tts_stream_read(stream, sample, 2, &count, &done);
}

using namespace stackchan::voice;
struct Output : AudioRuntime {
    unsigned prepareCalls{};
    bool supportsPrepare{};
    std::optional<Failure> prepareError;
    Status preparePlayback(PcmFormat f) override {
        assert(f.sampleRate==24000 && f.channels==1);
        ++prepareCalls;
        if (prepareError) return *prepareError;
        if (!supportsPrepare) return Failure::unsupported_capability;
        speakerPrepared=true;
        return success();
    }
    Status acquire(MediaBudget, LevelListener = {}) override { return success(); }
    Status setInputEnabled(bool) override { assert(false); return Failure::provider_failed; }
    Status setVolume(float) override { return success(); }
    Status read(PcmFormat,int16_t*,size_t) override { assert(false); return Failure::provider_failed; }
    Status write(PcmFormat,const int16_t*,size_t n) override { sampleWrites += int(n); return success(); }
    Status release() override {return success();}
    Status abortPlayback() override {return success();}
};

Status fallback(Speaker, std::string_view text, const std::function<bool()>&) {
    assert(!text.empty());
    ++fallbackCalls;
    return success();
}
}

struct sc_local_tts {};
extern "C" sc_local_tts_status sc_local_tts_create(const sc_local_tts_config* config, sc_local_tts** engine) {
    assert(ownerAlive && !engineAlive && config->voice.data);
    *engine = new sc_local_tts;
    engineAlive = true;
    ++creates;
    return SC_LOCAL_TTS_OK;
}
extern "C" sc_local_tts_status sc_local_tts_speak(sc_local_tts*, const char*, size_t, sc_local_tts_options,
    sc_local_tts_write write, void* user, sc_local_tts_stats*) {
    assert(ownerAlive && engineAlive);
    int16_t pcm[]{1,2};
    for (unsigned i=0;i<speakChunks;++i) {
        clockUs += advancePerChunk;
        if (!write(user, pcm, 2)) return SC_LOCAL_TTS_CANCELLED;
    }
    return SC_LOCAL_TTS_OK;
}
extern "C" void sc_local_tts_destroy(sc_local_tts* engine) {
    if (!engine) return;
    assert(ownerAlive && engineAlive);
    engineAlive = false;
    ++destroys;
    delete engine;
}

int main() {
    static_assert(SC_LOCAL_TTS_BUSY == 6 && SC_LOCAL_TTS_FAILED == 8 && SC_LOCAL_TTS_UNAVAILABLE == 9);
    sc_local_tts_stream* unavailable{};
    assert(sc_local_tts_start_preset(&platform,SC_KOME_MIN,"x",1,{},&unavailable) == SC_LOCAL_TTS_UNAVAILABLE);
    assert(!unavailable && !pending);
    Output startupOutput;
    assert(std::holds_alternative<std::monostate>(stackchan::speech::renderLocalSpeech(platform,SC_KOME_MIN,
        {startupOutput},"abc",{},fallback)));
    assert(fallbackCalls == 1 && sampleWrites == 0);
    fallbackCalls = 0;
    sc_local_tts_register_external_models(&source);
    size_t count{}; bool done{};
    auto* stream = start();
    assert(loads == 0 && read(stream, count, done) == SC_LOCAL_TTS_OK && !count && !done);
    worker();
    assert(loads == 1 && creates == 1 && destroys == 1 && releases == 1 && !ownerAlive);
    assert(read(stream, count, done) == SC_LOCAL_TTS_OK && count == 2);
    assert(read(stream, count, done) == SC_LOCAL_TTS_OK && !count && done);
    sc_local_tts_stream_detach(stream);

    // Before worker runs, detach keeps lease until worker exits, no model allocation.
    stream = start(); sc_local_tts_stream_detach(stream);
    sc_local_tts_stream* other{};
    assert(sc_local_tts_stream_start_source(&platform,&source,"x",1,{},&other) == SC_LOCAL_TTS_BUSY);
    worker(); assert(loads == 1 && releases == 1);

    cancelInLoader = true; stream = start(); worker();
    assert(loads == 2 && creates == 1 && releases == 2);
    assert(read(stream,count,done) == SC_LOCAL_TTS_CANCELLED);
    sc_local_tts_stream_detach(stream); cancelInLoader = false;
    detachInLoader = true; start(); worker(); detachInLoader = false;
    assert(loads == 3 && creates == 1 && releases == 3);

    denySpawn = true;
    assert(sc_local_tts_stream_start_source(&platform,&source,"x",1,{},&other) == SC_LOCAL_TTS_MEMORY);
    denySpawn = false; assert(loads == 3 && releases == 3);
    successfulLoads = 0; stream=start(); worker();
    assert(read(stream,count,done) == SC_LOCAL_TTS_UNAVAILABLE && done && releases == 4);
    sc_local_tts_stream_detach(stream);

    // Reserve output before starting the model. An actual reservation failure
    // must prevent allocation; unsupported native implementations retain lazy behavior.
    Output prepared;
    prepared.supportsPrepare=true;
    prepared.prepareError=Failure::provider_failed;
    const auto beforeLoads=loads;
    assert(std::get<Failure>(stackchan::speech::renderLocalSpeech(platform,SC_KOME_MIN,
        {prepared},"abc",{},fallback)) == Failure::provider_failed);
    assert(prepared.prepareCalls==1 && loads==beforeLoads && !pending && !sampleWrites && !fallbackCalls);
    prepared.prepareError.reset();
    assert(std::get<Failure>(stackchan::speech::renderLocalSpeech(platform,SC_KOME_MIN,
        {prepared},"abc",[]{return true;},fallback)) == Failure::cancelled);
    assert(prepared.prepareCalls==1 && !speakerPrepared);
    successfulLoads=-1;
    expectPrepared=true;
    assert(std::holds_alternative<std::monostate>(stackchan::speech::renderLocalSpeech(platform,SC_KOME_MIN,
        {prepared},"abc",{},fallback)));
    assert(prepared.prepareCalls==2 && speakerPrepared && sampleWrites==2 && !pending);
    expectPrepared=speakerPrepared=false;
    sampleWrites=0;
    successfulLoads=0;

    // Default renderer may fallback only before PCM; explicit provider never does.
    Output output;
    using stackchan::speech::renderLocalSpeech;
    assert(std::holds_alternative<std::monostate>(renderLocalSpeech(platform,SC_KOME_MIN,{output},"abc",{},fallback)));
    assert(fallbackCalls == 1 && sampleWrites == 0);
    successfulLoads = 1;
    const std::string longText(SC_LOCAL_TTS_MAX_TEXT_BYTES + 1, 'x');
    assert(std::get<Failure>(renderLocalSpeech(platform,SC_KOME_MIN,{output},longText,{},fallback)) == Failure::unsupported_capability);
    assert(fallbackCalls == 1 && sampleWrites == 2);
    assert(std::get<Failure>(renderLocalSpeech(platform,SC_KOME_MIN,{output},"abc",{},nullptr)) == Failure::unsupported_capability);
    assert(fallbackCalls == 1 && releases == loads);
    successfulLoads = -1;
    assert(sc_local_tts_start_preset(&platform,SC_MAME,"x",1,{},&stream) == SC_LOCAL_TTS_OK);
    // Registered source is copied at start; removing the registration does not invalidate the worker.
    sc_local_tts_register_external_models(nullptr);
    worker();
    assert(lastPreset == SC_MAME && releases == loads);
    sc_local_tts_stream_detach(stream);
    assert(sc_local_tts_start_preset(&platform,SC_MAME,"x",1,{},&unavailable) == SC_LOCAL_TTS_UNAVAILABLE);

    // A slow producer with an empty ring must still yield, at bounded checkpoints.
    sc_local_tts_register_external_models(&source);
    speakChunks=6;
    advancePerChunk=100000;
    auto reportsBefore=reportCalls;
    stream=start();worker();
    assert(reportCalls==reportsBefore+1 && lastMetrics.result==SC_LOCAL_TTS_OK);
    assert(lastMetrics.samples==12 && lastMetrics.first_pcm_us==100000);
    assert(lastMetrics.synthesis_us==602000 && lastMetrics.worker_us==602000);
    assert(lastMetrics.yields==2 && lastMetrics.cooperative_us==2000 && !lastMetrics.backpressure_us);
    assert(lastMetrics.max_callback_gap_us==101000 && lastMetrics.preset==SC_KOME_MIN);
    sc_local_tts_stream_detach(stream);

    // Cancellation arriving during a cooperative sleep must stop synthesis and release ownership.
    stream=start();
    cancelOnYield=stream;
    worker();
    assert(!cancelOnYield && lastMetrics.result==SC_LOCAL_TTS_CANCELLED);
    assert(lastMetrics.samples==6 && lastMetrics.yields==1 && lastMetrics.cooperative_us==1000);
    assert(read(stream,count,done)==SC_LOCAL_TTS_CANCELLED);
    sc_local_tts_stream_detach(stream);
    assert(releases==loads && !ownerAlive && !engineAlive);

    // A full ring already sleeps for backpressure; do not add cooperative sleeps.
    speakChunks=SC_LOCAL_TTS_RING_SAMPLES/2+1;
    advancePerChunk=0;
    stream=start();worker();
    assert(lastMetrics.result==SC_LOCAL_TTS_FAILED);
    assert(lastMetrics.samples==SC_LOCAL_TTS_RING_SAMPLES && lastMetrics.backpressure_us==2000000);
    assert(!lastMetrics.yields&&!lastMetrics.cooperative_us);
    sc_local_tts_stream_detach(stream);
    assert(releases==loads && !ownerAlive && !engineAlive);
}
