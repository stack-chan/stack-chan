#include "../local_tts_models.h"
#include "../../../ports/esp_idf/target/local_speech_render.hpp"
#include <cassert>
#include <cstdlib>
#include <string>
#include <optional>
#include <vector>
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
unsigned speakChunks=1, speakChunkSize=2, reportCalls{};
size_t allocatedBytes{};
unsigned pcmAllocations{}, pcmReleases{};
void* allocatedPcm{};
void* allocatedText{};
unsigned textAllocations{},textReleases{};
int speaksUntilFailure=-1;
bool denyPcmAllocation{},denyRingOnly{},cancelAfterSpeak{};
sc_local_tts_stream* interleavedConsumer{};
size_t firstReadyAt{}, interleavedSamples{};
sc_local_tts_stream* pacedConsumer{};
size_t pacedSamples{};
unsigned paceMs=1, paceCount=24, sincePace{};
bool oversizedCallback{};
void checkSamples(const int16_t* samples,size_t count) {
    for(size_t i=0;i<count;++i)
        assert(samples[i]==int16_t((pacedSamples+i)%speakChunkSize+1));
    pacedSamples+=count;
}
bool recordText{};
std::vector<std::string> synthesizedText;
void* allocatePcm(size_t bytes) {
    if(bytes!=SC_LOCAL_TTS_RING_SAMPLES*sizeof(int16_t)) {
        assert(!allocatedText&&bytes>SC_LOCAL_TTS_MAX_TEXT_BYTES&&bytes<=SC_LOCAL_TTS_MAX_UTTERANCE_BYTES+1);
        if(denyPcmAllocation)return nullptr;
        allocatedText=std::malloc(bytes);if(allocatedText)++textAllocations;return allocatedText;
    }
    assert(!allocatedPcm);
    allocatedBytes=bytes;
    assert(bytes==SC_LOCAL_TTS_RING_SAMPLES*sizeof(int16_t));
    if (denyPcmAllocation || denyRingOnly) return nullptr;
    allocatedPcm=std::malloc(bytes);
    if (allocatedPcm) ++pcmAllocations;
    return allocatedPcm;
}
void freePcm(void* ptr) {
    if(ptr&&ptr==allocatedText){std::free(ptr);allocatedText=nullptr;++textReleases;return;}
    assert(ptr&&ptr==allocatedPcm);
    std::free(ptr);allocatedPcm=nullptr;++pcmReleases;
}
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
    if (pacedConsumer) {
        sincePace+=ms;
        if (sincePace>=paceMs) {
            sincePace=0;
            int16_t pcm[24]{};
            const auto r=sc_local_tts_stream_poll(pacedConsumer,pcm,paceCount);
            if(r.kind==SC_LOCAL_TTS_SAMPLES) checkSamples(pcm,r.samples);
            else assert(r.kind==SC_LOCAL_TTS_PENDING||r.kind==SC_LOCAL_TTS_ERROR);
        }
    }
    if (pending) worker();
}
uint64_t now() { return clockUs; }
const sc_local_tts_platform platform{spawn, sleep, now, allocatePcm, freePcm, report};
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
sc_local_tts_poll_result poll(sc_local_tts_stream* stream) {
    int16_t pcm[2]{};return sc_local_tts_stream_poll(stream,pcm,2);
}
bool matches(sc_local_tts_poll_result result,sc_local_tts_poll_kind kind, size_t samples=0,
              sc_local_tts_status status=SC_LOCAL_TTS_OK) {
    return result.kind==kind&&result.samples==samples&&result.status==status;
}

using namespace stackchan::voice;
struct Output : AudioRuntime {
    unsigned prepareCalls{}, drainCalls{}, releaseCalls{}, abortCalls{};
    bool supportsPrepare{true};
    std::optional<Failure> prepareError, drainError;
    Status preparePlayback(PcmFormat f) override {
        assert(f.sampleRate==24000 && f.channels==1);
        assert(!ownerAlive && !engineAlive && !speakerPrepared);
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
    Status write(PcmFormat,const int16_t*,size_t n) override {
        if (supportsPrepare) assert(speakerPrepared);
        sampleWrites += int(n);
        return success();
    }
    Status drainPlayback() override {
        assert(!ownerAlive && !engineAlive);
        ++drainCalls;
        if (drainError) return *drainError;
        speakerPrepared=false;
        return success();
    }
    Status release() override {++releaseCalls;speakerPrepared=false;return success();}
    Status abortPlayback() override {++abortCalls;speakerPrepared=false;return success();}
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
extern "C" sc_local_tts_status sc_local_tts_speak(sc_local_tts*, const char* text, size_t bytes, sc_local_tts_options,
    sc_local_tts_write write, void* user, sc_local_tts_stats*) {
    assert(ownerAlive && engineAlive);
    if (recordText) synthesizedText.emplace_back(text,bytes);
    if(speaksUntilFailure==0)return SC_LOCAL_TTS_UNAVAILABLE;
    if(speaksUntilFailure>0)--speaksUntilFailure;
    int16_t pcm[128]{};
    assert(speakChunkSize<=128);
    for(unsigned i=0;i<speakChunkSize;++i)pcm[i]=int16_t(i+1);
    if(oversizedCallback) {
        assert(!write(user,pcm,SC_LOCAL_TTS_MAX_STREAM_SAMPLES+1));
        return SC_LOCAL_TTS_CANCELLED;
    }
    for (unsigned i=0;i<speakChunks;++i) {
        clockUs += advancePerChunk;
        if (!write(user, pcm, speakChunkSize)) return SC_LOCAL_TTS_CANCELLED;
        if (interleavedConsumer) {
            const auto r=sc_local_tts_stream_poll_ready(interleavedConsumer,pcm,2,
                firstReadyAt?1:stackchan::speech::localSpeechPrefillSamples);
            if (r.kind==SC_LOCAL_TTS_SAMPLES) {
                assert(ownerAlive&&engineAlive&&r.samples==2);
                if (!firstReadyAt) firstReadyAt=(i+1)*2;
                interleavedSamples+=r.samples;
            } else assert(r.kind==SC_LOCAL_TTS_PENDING);
        }
    }
    if(cancelAfterSpeak) sc_local_tts_stream_cancel(static_cast<sc_local_tts_stream*>(user));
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
    assert(fallbackCalls == 1 && sampleWrites == 0 && startupOutput.prepareCalls==1);
    startupOutput.release();
    fallbackCalls = 0;
    const auto scopedPrepare=[](AudioRuntime& runtime, PcmFormat f) {return runtime.preparePlayback(f);};
    const auto legacyAfterClose=[](Speaker speaker,std::string_view text,const std::function<bool()>& aborted) {
        auto& output=static_cast<Output&>(speaker.runtime);
        assert(!speakerPrepared&&output.drainCalls==1&&!output.releaseCalls&&!output.abortCalls);
        return fallback(speaker,text,aborted);
    };
    Output scoped;
    assert(stackchan::speech::renderLocalSpeech(platform,SC_KOME_MIN,{scoped},"abc",{},legacyAfterClose,scopedPrepare)==success());
    assert(fallbackCalls==1&&!sampleWrites&&scoped.prepareCalls==1&&scoped.drainCalls==1&&!scoped.releaseCalls);
    scoped.release();
    Output closeFailed;closeFailed.drainError=Failure::provider_failed;
    assert(std::get<Failure>(stackchan::speech::renderLocalSpeech(platform,SC_KOME_MIN,{closeFailed},"abc",{},legacyAfterClose,scopedPrepare))==Failure::provider_failed);
    assert(fallbackCalls==1&&closeFailed.drainCalls==1&&!closeFailed.releaseCalls);
    closeFailed.abortPlayback();
    Output cancelOnClose;
    assert(std::get<Failure>(stackchan::speech::renderLocalSpeech(platform,SC_KOME_MIN,{cancelOnClose},"abc",
        [&]{return cancelOnClose.drainCalls>0;},legacyAfterClose,scopedPrepare))==Failure::cancelled);
    assert(fallbackCalls==1&&cancelOnClose.drainCalls==1&&!cancelOnClose.releaseCalls);
    cancelOnClose.abortPlayback();
    fallbackCalls = 0;
    sc_local_tts_register_external_models(&source);
    auto* stream = start();
    assert(loads == 0 && matches(poll(stream),SC_LOCAL_TTS_PENDING));
    worker();
    assert(loads == 1 && creates == 1 && destroys == 1 && releases == 1 && !ownerAlive);
    assert(matches(poll(stream),SC_LOCAL_TTS_SAMPLES,2));
    assert(matches(poll(stream),SC_LOCAL_TTS_END));
    sc_local_tts_stream_detach(stream);

    // Before worker runs, detach keeps lease until worker exits, no model allocation.
    stream = start(); sc_local_tts_stream_detach(stream);
    sc_local_tts_stream* other{};
    assert(sc_local_tts_stream_start_source(&platform,&source,"x",1,{},&other) == SC_LOCAL_TTS_BUSY);
    worker(); assert(loads == 1 && releases == 1);

    cancelInLoader = true; stream = start(); worker();
    assert(loads == 2 && creates == 1 && releases == 2);
    assert(matches(poll(stream),SC_LOCAL_TTS_ERROR,0,SC_LOCAL_TTS_CANCELLED));
    sc_local_tts_stream_detach(stream); cancelInLoader = false;
    detachInLoader = true; start(); worker(); detachInLoader = false;
    assert(loads == 3 && creates == 1 && releases == 3);

    denySpawn = true;
    assert(sc_local_tts_stream_start_source(&platform,&source,"x",1,{},&other) == SC_LOCAL_TTS_MEMORY);
    denySpawn = false; assert(loads == 3 && releases == 3);
    successfulLoads = 0; stream=start(); worker();
    assert(matches(poll(stream),SC_LOCAL_TTS_ERROR,0,SC_LOCAL_TTS_UNAVAILABLE) && releases == 4);
    sc_local_tts_stream_detach(stream);

    // Reserve output before inference. Reservation failure must not start a worker.
    Output prepared;
    prepared.supportsPrepare=true;
    prepared.prepareError=Failure::provider_failed;
    successfulLoads=-1;
    expectPrepared=true;
    const auto beforeLoads=loads;
    assert(std::get<Failure>(stackchan::speech::renderLocalSpeech(platform,SC_KOME_MIN,
        {prepared},"abc",{},fallback)) == Failure::provider_failed);
    assert(prepared.prepareCalls==1 && loads==beforeLoads && !pending && !sampleWrites && !fallbackCalls);
    prepared.prepareError.reset();
    assert(std::get<Failure>(stackchan::speech::renderLocalSpeech(platform,SC_KOME_MIN,
        {prepared},"abc",[]{return true;},fallback)) == Failure::cancelled);
    assert(prepared.prepareCalls==1 && !speakerPrepared);
    assert(std::holds_alternative<std::monostate>(stackchan::speech::renderLocalSpeech(platform,SC_KOME_MIN,
        {prepared},"abc",{},fallback)));
    assert(prepared.prepareCalls==2 && speakerPrepared && sampleWrites==2 && !pending);
    prepared.release();
    const auto cancelAtPrepare=prepared.prepareCalls+1;
    sampleWrites=0;
    assert(std::get<Failure>(stackchan::speech::renderLocalSpeech(platform,SC_KOME_MIN,
        {prepared},"abc",[&]{return prepared.prepareCalls==cancelAtPrepare;},fallback))==Failure::cancelled);
    assert(!sampleWrites&&speakerPrepared&&!allocatedPcm&&!pending);
    prepared.abortPlayback();
    expectPrepared=false;
    sampleWrites=0;
    successfulLoads=0;

    // Default renderer may fallback only before PCM; explicit provider never does.
    Output output;
    using stackchan::speech::renderLocalSpeech;
    assert(std::holds_alternative<std::monostate>(renderLocalSpeech(platform,SC_KOME_MIN,{output},"abc",{},fallback)));
    assert(fallbackCalls == 1 && sampleWrites == 0 && output.prepareCalls==1);
    output.release();
    successfulLoads = 1; speaksUntilFailure=1;
    const std::string longText(SC_LOCAL_TTS_MAX_TEXT_BYTES + 1, 'x');
    // Synchronous fake completes the second-segment error before any consumer
    // delivery. Fail-fast exposes no partial ring data; fallback remains legal.
    assert(renderLocalSpeech(platform,SC_KOME_MIN,{output},longText,{},fallback)==success());
    assert(fallbackCalls == 2 && sampleWrites == 0 && !allocatedText);
    output.abortPlayback();speaksUntilFailure=-1;
    assert(std::get<Failure>(renderLocalSpeech(platform,SC_KOME_MIN,{output},"abc",{},nullptr)) == Failure::unsupported_capability);
    assert(fallbackCalls == 2 && releases == loads);
    output.abortPlayback();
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
    assert(matches(poll(stream),SC_LOCAL_TTS_ERROR,0,SC_LOCAL_TTS_CANCELLED));
    sc_local_tts_stream_detach(stream);
    assert(releases==loads && !ownerAlive && !engineAlive);

    // A full ring already sleeps for backpressure; do not add cooperative sleeps.
    speakChunks=SC_LOCAL_TTS_RING_SAMPLES/2+1;
    advancePerChunk=0;
    stream=start();worker();
    assert(lastMetrics.result==SC_LOCAL_TTS_FAILED);
    assert(lastMetrics.samples==SC_LOCAL_TTS_RING_SAMPLES && lastMetrics.backpressure_us==2000000);
    assert(!lastMetrics.yields&&!lastMetrics.cooperative_us&&!lastMetrics.progress_backpressure_us);
    sc_local_tts_stream_detach(stream);
    assert(releases==loads && !ownerAlive && !engineAlive);

    // A real interleaving consumes the shared bounded ring before synthesis
    // finishes. The first poll waits for exactly the selected watermark.
    speakChunks=SC_LOCAL_TTS_RING_SAMPLES;
    stream=start();
    assert(allocatedBytes==SC_LOCAL_TTS_RING_SAMPLES*sizeof(int16_t));
    assert(matches(sc_local_tts_stream_poll_ready(stream,nullptr,2,1),SC_LOCAL_TTS_ERROR,0,SC_LOCAL_TTS_INVALID));
    assert(matches(poll(stream),SC_LOCAL_TTS_PENDING));
    interleavedConsumer=stream;firstReadyAt=interleavedSamples=0;
    worker();
    interleavedConsumer=nullptr;
    assert(firstReadyAt==stackchan::speech::localSpeechPrefillSamples);
    assert(interleavedSamples>SC_LOCAL_TTS_RING_SAMPLES&&lastMetrics.result==SC_LOCAL_TTS_OK);
    size_t total=interleavedSamples;
    for(;;){const auto r=poll(stream); if(matches(r,SC_LOCAL_TTS_END)) break;
        assert(r.kind==SC_LOCAL_TTS_SAMPLES&&r.status==SC_LOCAL_TTS_OK);total+=r.samples;}
    assert(total==2*speakChunks);
    sc_local_tts_stream_detach(stream);

    // An actual 31-second PCM ledger drained at the real 24 kHz rate.
    // The producer has little active work but more than 30 seconds of
    // confirmed backpressure. The old wall-only synthesis deadline failed it.
    speakChunkSize=120;speakChunks=6200;advancePerChunk=0;
    stream=start();pacedConsumer=stream;pacedSamples=sincePace=0;paceMs=1;paceCount=24;
    worker();pacedConsumer=nullptr;
    assert(lastMetrics.result==SC_LOCAL_TTS_OK&&lastMetrics.samples==744000);
    assert(lastMetrics.worker_us>30000000&&lastMetrics.progress_backpressure_us>30000000);
    assert(lastMetrics.worker_us-lastMetrics.progress_backpressure_us<30000000);
    assert(lastMetrics.progress_backpressure_us<=lastMetrics.backpressure_us);
    int16_t remainder[128]{};
    for(;;){const auto r=sc_local_tts_stream_poll(stream,remainder,128);
        if(matches(r,SC_LOCAL_TTS_END))break;
        assert(r.kind==SC_LOCAL_TTS_SAMPLES);checkSamples(remainder,r.samples);}
    assert(pacedSamples==744000);
    sc_local_tts_stream_detach(stream);

    // Sparse progress avoids the two-second stall but cannot extend the
    // explicit per-stream wall budget forever.
    stream=start();pacedConsumer=stream;pacedSamples=sincePace=0;paceMs=1000;paceCount=1;
    worker();pacedConsumer=nullptr;
    assert(lastMetrics.result==SC_LOCAL_TTS_FAILED&&lastMetrics.worker_us>=95000000);
    assert(lastMetrics.worker_us<=95001000&&lastMetrics.samples<744000);
    sc_local_tts_stream_detach(stream);

    // The output ledger reaches exactly the declared cap; one further
    // otherwise valid callback is refused rather than extending the stream.
    speakChunks=SC_LOCAL_TTS_MAX_STREAM_SAMPLES/speakChunkSize+1;
    stream=start();pacedConsumer=stream;pacedSamples=sincePace=0;paceMs=1;paceCount=24;
    worker();pacedConsumer=nullptr;
    assert(lastMetrics.result==SC_LOCAL_TTS_OUTPUT_LIMIT);
    assert(lastMetrics.samples==SC_LOCAL_TTS_MAX_STREAM_SAMPLES);
    for(;;){const auto r=sc_local_tts_stream_poll(stream,remainder,128);
        if(matches(r,SC_LOCAL_TTS_ERROR,0,SC_LOCAL_TTS_OUTPUT_LIMIT))break;
        assert(r.kind==SC_LOCAL_TTS_SAMPLES);checkSamples(remainder,r.samples);}
    assert(pacedSamples==SC_LOCAL_TTS_MAX_STREAM_SAMPLES);
    sc_local_tts_stream_detach(stream);

    // Active synthesis time and the explicit PCM cap remain hard limits.
    speakChunkSize=2;speakChunks=2;advancePerChunk=15000000;
    stream=start();worker();
    assert(lastMetrics.result==SC_LOCAL_TTS_FAILED&&lastMetrics.samples==2&&!lastMetrics.progress_backpressure_us);
    sc_local_tts_stream_detach(stream);
    advancePerChunk=0;oversizedCallback=true;
    stream=start();worker();oversizedCallback=false;
    assert(lastMetrics.result==SC_LOCAL_TTS_OUTPUT_LIMIT&&!lastMetrics.samples);
    sc_local_tts_stream_detach(stream);

    // A short successful utterance must not wait forever for a full watermark.
    speakChunks=1;stream=start();worker();
    int16_t pcm[2]{};
    assert(matches(sc_local_tts_stream_poll_ready(stream,pcm,2,stackchan::speech::localSpeechPrefillSamples),
        SC_LOCAL_TTS_SAMPLES,2));
    assert(matches(poll(stream),SC_LOCAL_TTS_END));
    sc_local_tts_stream_detach(stream);

    // A failed producer with queued samples cannot leak further audio to the
    // standard speaker even though explicit low-level readers retain their ABI.
    speakChunks=SC_LOCAL_TTS_RING_SAMPLES/2+1;stream=start();worker();
    assert(matches(sc_local_tts_stream_poll_ready(stream,pcm,2,1),SC_LOCAL_TTS_ERROR,0,SC_LOCAL_TTS_FAILED));
    assert(matches(poll(stream),SC_LOCAL_TTS_SAMPLES,2));
    sc_local_tts_stream_detach(stream);

    speakChunks=6;advancePerChunk=100000;
    stream=start();sc_local_tts_stream_cancel(stream);worker();
    assert(lastMetrics.result==SC_LOCAL_TTS_CANCELLED&&!lastMetrics.samples);
    assert(matches(poll(stream),SC_LOCAL_TTS_ERROR,0,SC_LOCAL_TTS_CANCELLED));
    sc_local_tts_stream_detach(stream);
    stream=start();worker();sc_local_tts_stream_cancel(stream);
    assert(matches(poll(stream),SC_LOCAL_TTS_ERROR,0,SC_LOCAL_TTS_CANCELLED));
    sc_local_tts_stream_detach(stream);

    // Consumer timeout does not free storage owned by a not-yet-run worker.
    stream=start();clockUs+=35000000;
    assert(matches(poll(stream),SC_LOCAL_TTS_ERROR,0,SC_LOCAL_TTS_FAILED));
    sc_local_tts_stream_detach(stream);assert(allocatedPcm);worker();
    assert(!allocatedPcm&&pcmAllocations==pcmReleases);

    speakChunks=1;advancePerChunk=0;
    Output streamingOutput;
    sampleWrites=0;
    auto before=loads;
    expectPrepared=true;
    denyPcmAllocation=true;
    assert(std::get<Failure>(renderLocalSpeech(platform,SC_KOME_MIN,{streamingOutput},"abc",{},fallback))==Failure::resource_exhausted);
    assert(!sampleWrites&&loads==before&&!pending&&streamingOutput.prepareCalls==1);
    streamingOutput.abortPlayback();
    denyPcmAllocation=false;
    auto prepareBefore=streamingOutput.prepareCalls;
    assert(renderLocalSpeech(platform,SC_KOME_MIN,{streamingOutput},"",{},fallback)==success());
    assert(streamingOutput.prepareCalls==prepareBefore&&loads==before);
    assert(renderLocalSpeech(platform,SC_KOME_MIN,{streamingOutput},"hello",{},fallback)==success());
    assert(sampleWrites==2&&loads==before+1&&streamingOutput.prepareCalls==prepareBefore+1);
    streamingOutput.release();
    assert(!allocatedPcm&&pcmAllocations==pcmReleases);
    sampleWrites=0;
    auto completedBefore=reportCalls;
    assert(std::get<Failure>(renderLocalSpeech(platform,SC_KOME_MIN,{streamingOutput},"hello",
        [&]{return reportCalls>completedBefore;},fallback))==Failure::cancelled);
    assert(!sampleWrites&&!allocatedPcm);
    streamingOutput.abortPlayback();
    speakChunks=300;
    assert(std::get<Failure>(renderLocalSpeech(platform,SC_KOME_MIN,{streamingOutput},"hello",
        [&]{return sampleWrites>=512;},fallback))==Failure::cancelled);
    assert(sampleWrites==512&&!allocatedPcm);
    streamingOutput.abortPlayback();
    speakChunks=1;

    // The text input limit remains independent of PCM length. UTF-8 text is
    // reconstructed without truncation or repeated fallback on a later failure.
    const std::string english="   Hello. More text to read now.";
    assert(stackchan::speech::localSegment(english,24)==9);
    std::string japanese;
    for(unsigned i=0;i<200;++i)japanese+="こんにちは。";
    std::string reconstructed;
    size_t offset=0;
    unsigned parts=0;
    while(offset<japanese.size()){
        const auto n=stackchan::speech::localSegment(std::string_view(japanese).substr(offset));
        assert(n>0&&n<=SC_LOCAL_TTS_MAX_TEXT_BYTES);
        reconstructed+=japanese.substr(offset,n);offset+=n;++parts;
        if(offset<japanese.size())assert((static_cast<unsigned char>(japanese[offset])&0xc0)!=0x80);
    }
    assert(parts>=2&&reconstructed==japanese);
    recordText=true;synthesizedText.clear();sampleWrites=0;
    prepareBefore=streamingOutput.prepareCalls;
    const auto beforeOwner=loads,beforeEngine=creates;
    assert(renderLocalSpeech(platform,SC_KOME_MIN,{streamingOutput},japanese,{},fallback)==success());
    assert(loads==beforeOwner+1&&creates==beforeEngine+1&&!allocatedText&&textAllocations==textReleases);
    reconstructed.clear();
    for(const auto& piece:synthesizedText) reconstructed+=piece;
    assert(reconstructed==japanese&&sampleWrites==int(parts*2));
    assert(streamingOutput.prepareCalls==prepareBefore+1&&!streamingOutput.drainCalls);
    streamingOutput.release();recordText=false;
    expectPrepared=false;
    assert(!ownerAlive&&!engineAlive&&releases==loads);
    assert(!allocatedPcm&&pcmAllocations==pcmReleases);

    // A later-segment failure after actual consumption must not leak queued
    // PCM through fail-fast. Same worker and owner survive until terminal.
    const std::string twoSegments(200,'x');
    const auto beforeReuseLoads=loads,beforeReuseCreates=creates;
    sc_local_tts_stream* utterance{};
    speakChunks=2050;speaksUntilFailure=1;firstReadyAt=0;interleavedSamples=0;
    assert(sc_local_tts_start_utterance(&platform,SC_KOME_MIN,twoSegments.data(),twoSegments.size(),{},&utterance)==SC_LOCAL_TTS_OK);
    interleavedConsumer=utterance;worker();interleavedConsumer=nullptr;
    assert(interleavedSamples>0&&loads==beforeReuseLoads+1&&creates==beforeReuseCreates+1);
    assert(matches(sc_local_tts_stream_poll_ready(utterance,pcm,2,1),SC_LOCAL_TTS_ERROR,0,SC_LOCAL_TTS_UNAVAILABLE));
    assert(!ownerAlive&&!engineAlive);sc_local_tts_stream_detach(utterance);
    speaksUntilFailure=-1;speakChunks=1;

    // Cancel at a segment return: no second speak, owner destroyed exactly once.
    recordText=true;synthesizedText.clear();cancelAfterSpeak=true;
    assert(sc_local_tts_start_utterance(&platform,SC_KOME_MIN,twoSegments.data(),twoSegments.size(),{},&utterance)==SC_LOCAL_TTS_OK);
    worker();cancelAfterSpeak=false;recordText=false;
    assert(synthesizedText.size()==1&&matches(poll(utterance),SC_LOCAL_TTS_ERROR,0,SC_LOCAL_TTS_CANCELLED));
    sc_local_tts_stream_detach(utterance);assert(!allocatedPcm&&!allocatedText&&!engineAlive&&!ownerAlive);

    // A long-input allocation must be freed if ring creation or spawn fails.
    denyRingOnly=true;
    assert(sc_local_tts_start_utterance(&platform,SC_KOME_MIN,japanese.data(),japanese.size(),{},&utterance)==SC_LOCAL_TTS_MEMORY);
    denyRingOnly=false;denySpawn=true;
    assert(sc_local_tts_start_utterance(&platform,SC_KOME_MIN,japanese.data(),japanese.size(),{},&utterance)==SC_LOCAL_TTS_MEMORY);
    denySpawn=false;assert(!allocatedText&&!allocatedPcm&&textAllocations==textReleases&&pcmAllocations==pcmReleases);
    const std::string tooLong(SC_LOCAL_TTS_MAX_UTTERANCE_BYTES+1,'x');
    assert(sc_local_tts_start_utterance(&platform,SC_KOME_MIN,tooLong.data(),tooLong.size(),{},&utterance)==SC_LOCAL_TTS_INVALID);

    // A paced consumer makes progress across segments; the output cap is
    // utterance-wide, not reset at each engine call.
    std::string threeSegments(300,'x');
    speakChunks=5625;speakChunkSize=128;advancePerChunk=0;paceMs=1;paceCount=24;sincePace=0;pacedSamples=0;
    assert(sc_local_tts_start_utterance(&platform,SC_KOME_MIN,threeSegments.data(),threeSegments.size(),{},&utterance)==SC_LOCAL_TTS_OK);
    pacedConsumer=utterance;worker();pacedConsumer=nullptr;
    assert(lastMetrics.result==SC_LOCAL_TTS_OUTPUT_LIMIT&&lastMetrics.samples==SC_LOCAL_TTS_MAX_STREAM_SAMPLES);
    assert(matches(sc_local_tts_stream_poll_ready(utterance,pcm,2,1),SC_LOCAL_TTS_ERROR,0,SC_LOCAL_TTS_OUTPUT_LIMIT));
    sc_local_tts_stream_detach(utterance);
    assert(!allocatedPcm&&!allocatedText&&!ownerAlive&&!engineAlive&&releases==loads&&destroys==creates);

    // The internal utterance entry accepts exactly one source of model data.
    // Reject invalid callbacks before lease acquisition/allocation/spawn.
    const sc_local_tts_config directConfig{};
    const sc_local_tts_model_source noLoad{SC_KOME_MIN,nullptr,release}, noRelease{SC_KOME_MIN,load,nullptr};
    const auto beforeInvalidPcm=pcmAllocations,beforeInvalidText=textAllocations;
    const auto beforeInvalidLoad=loads;
    sc_local_tts_stream* invalid{};
    assert(sc_local_tts_stream_start_utterance(&platform,&directConfig,&source,"x",1,{},&invalid)==SC_LOCAL_TTS_INVALID);
    assert(!invalid);
    assert(sc_local_tts_stream_start_utterance(&platform,nullptr,nullptr,"x",1,{},&invalid)==SC_LOCAL_TTS_INVALID);
    assert(!invalid);
    assert(sc_local_tts_stream_start_utterance(&platform,nullptr,&noLoad,"x",1,{},&invalid)==SC_LOCAL_TTS_INVALID);
    assert(!invalid);
    assert(sc_local_tts_stream_start_utterance(&platform,nullptr,&noRelease,"x",1,{},&invalid)==SC_LOCAL_TTS_INVALID);
    assert(!invalid&&!pending&&!allocatedPcm&&!allocatedText);
    assert(pcmAllocations==beforeInvalidPcm&&textAllocations==beforeInvalidText&&loads==beforeInvalidLoad);
    assert(sc_local_tts_stream_start_utterance(&platform,nullptr,&source,"x",1,{},&utterance)==SC_LOCAL_TTS_OK);
    assert(sc_local_tts_stream_start_utterance(&platform,&directConfig,&source,"x",1,{},&invalid)==SC_LOCAL_TTS_INVALID);
    assert(sc_local_tts_stream_start_utterance(&platform,nullptr,&source,"x",1,{},&invalid)==SC_LOCAL_TTS_BUSY);
    sc_local_tts_stream_detach(utterance);worker();
    assert(!allocatedPcm&&!allocatedText&&!pending&&loads==beforeInvalidLoad);
}
