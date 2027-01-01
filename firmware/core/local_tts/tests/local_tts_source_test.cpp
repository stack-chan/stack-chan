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
bool expectUnprepared{}, speakerPrepared{};
int successfulLoads = -1;
unsigned lastPreset{};
unsigned speakChunks=1, reportCalls{};
size_t allocatedBytes{}, overflowAboveBytes{};
unsigned pcmAllocations{}, pcmReleases{};
void* allocatedPcm{};
bool denyBufferedAllocation{};
std::vector<std::string> synthesizedText;
void* allocatePcm(size_t bytes) {
    assert(!allocatedPcm);
    allocatedBytes=bytes;
    if (denyBufferedAllocation&&bytes>SC_LOCAL_TTS_RING_SAMPLES*sizeof(int16_t)) return nullptr;
    allocatedPcm=std::malloc(bytes);
    if (allocatedPcm) ++pcmAllocations;
    return allocatedPcm;
}
void freePcm(void* ptr) {
    assert(ptr&&ptr==allocatedPcm);
    std::free(ptr);allocatedPcm=nullptr;++pcmReleases;
}
uint64_t advancePerChunk{};
sc_local_tts_stream* cancelOnYield{};
sc_local_tts_stream_metrics lastMetrics{};
void report(const sc_local_tts_stream_metrics* metrics) { lastMetrics=*metrics; ++reportCalls; }

bool spawn(void (*run)(void*), void* arg) {
    if (expectUnprepared) assert(!speakerPrepared);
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
    unsigned prepareCalls{}, drainCalls{};
    bool supportsPrepare{};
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
        // The standard renderer never submits PCM before the buffered worker completes.
        assert(!ownerAlive && !engineAlive);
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
    Status release() override {speakerPrepared=false;return success();}
    Status abortPlayback() override {speakerPrepared=false;return success();}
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
    if (overflowAboveBytes) {
        synthesizedText.emplace_back(text,bytes);
        if (bytes>overflowAboveBytes) {
            int16_t block[128]{};
            for (unsigned i=0;i<=SC_LOCAL_TTS_BUFFERED_SAMPLES/128;++i)
                if (!write(user,block,128)) return SC_LOCAL_TTS_CANCELLED;
            assert(false);
        }
    }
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
    assert(fallbackCalls == 1 && sampleWrites == 0 && startupOutput.prepareCalls==0);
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

    // Reserve output after synthesis has released the model. A reservation
    // failure submits no PCM; unsupported native implementations retain lazy behavior.
    Output prepared;
    prepared.supportsPrepare=true;
    prepared.prepareError=Failure::provider_failed;
    successfulLoads=-1;
    expectUnprepared=true;
    const auto beforeLoads=loads;
    assert(std::get<Failure>(stackchan::speech::renderLocalSpeech(platform,SC_KOME_MIN,
        {prepared},"abc",{},fallback)) == Failure::provider_failed);
    assert(prepared.prepareCalls==1 && loads==beforeLoads+1 && !pending && !sampleWrites && !fallbackCalls);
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
    assert(!sampleWrites&&speakerPrepared&&!allocatedPcm);
    prepared.abortPlayback();
    expectUnprepared=false;
    sampleWrites=0;
    successfulLoads=0;

    // Default renderer may fallback only before PCM; explicit provider never does.
    Output output;
    using stackchan::speech::renderLocalSpeech;
    assert(std::holds_alternative<std::monostate>(renderLocalSpeech(platform,SC_KOME_MIN,{output},"abc",{},fallback)));
    assert(fallbackCalls == 1 && sampleWrites == 0 && output.prepareCalls==0);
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
    assert(matches(poll(stream),SC_LOCAL_TTS_ERROR,0,SC_LOCAL_TTS_CANCELLED));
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

    // Whole-segment buffering has a separate hard PSRAM budget, and never
    // exposes an incomplete or unsuccessful synthesis to its consumer.
    auto bufferedStart = [&] {
        sc_local_tts_stream* s{};
        assert(sc_local_tts_start_preset_buffered(&platform,SC_KOME_MIN,"abc",3,{},&s)==SC_LOCAL_TTS_OK);
        assert(allocatedBytes==SC_LOCAL_TTS_BUFFERED_SAMPLES*sizeof(int16_t));
        return s;
    };
    speakChunks=SC_LOCAL_TTS_RING_SAMPLES/2+10;
    stream=bufferedStart();
    assert(matches(poll(stream),SC_LOCAL_TTS_PENDING));
    worker();
    assert(lastMetrics.result==SC_LOCAL_TTS_OK && lastMetrics.samples==SC_LOCAL_TTS_RING_SAMPLES+20);
    assert(!lastMetrics.backpressure_us);
    size_t total{};
    for(;;){const auto r=poll(stream); if(matches(r,SC_LOCAL_TTS_END)) break;
        assert(r.kind==SC_LOCAL_TTS_SAMPLES&&r.status==SC_LOCAL_TTS_OK);total+=r.samples;}
    assert(total==SC_LOCAL_TTS_RING_SAMPLES+20);
    sc_local_tts_stream_detach(stream);

    speakChunks=SC_LOCAL_TTS_BUFFERED_SAMPLES/2+1;
    stream=bufferedStart();worker();
    assert(lastMetrics.result==SC_LOCAL_TTS_OUTPUT_LIMIT);
    assert(matches(poll(stream),SC_LOCAL_TTS_ERROR,0,SC_LOCAL_TTS_OUTPUT_LIMIT));
    sc_local_tts_stream_detach(stream);
    speakChunks=6;advancePerChunk=100000;
    stream=bufferedStart();sc_local_tts_stream_cancel(stream);worker();
    assert(lastMetrics.result==SC_LOCAL_TTS_CANCELLED && !lastMetrics.samples);
    assert(matches(poll(stream),SC_LOCAL_TTS_ERROR,0,SC_LOCAL_TTS_CANCELLED));
    sc_local_tts_stream_detach(stream);
    stream=bufferedStart();cancelOnYield=stream;worker();
    assert(lastMetrics.result==SC_LOCAL_TTS_CANCELLED && lastMetrics.samples==6);
    assert(matches(poll(stream),SC_LOCAL_TTS_ERROR,0,SC_LOCAL_TTS_CANCELLED));
    sc_local_tts_stream_detach(stream);
    stream=bufferedStart();worker();sc_local_tts_stream_cancel(stream);
    assert(matches(poll(stream),SC_LOCAL_TTS_ERROR,0,SC_LOCAL_TTS_CANCELLED));
    sc_local_tts_stream_detach(stream);
    assert(!ownerAlive&&!engineAlive&&releases==loads);

    // Consumer timeout does not free storage owned by a not-yet-run worker.
    stream=bufferedStart();
    clockUs+=35000000;
    assert(matches(poll(stream),SC_LOCAL_TTS_ERROR,0,SC_LOCAL_TTS_FAILED));
    sc_local_tts_stream_detach(stream);
    assert(allocatedPcm);
    worker();
    assert(!allocatedPcm&&pcmAllocations==pcmReleases);

    speakChunks=1;advancePerChunk=0;
    Output bufferedOutput;bufferedOutput.supportsPrepare=true;
    sampleWrites=0;
    auto before=loads;
    expectUnprepared=true;
    denyBufferedAllocation=true;
    assert(std::get<Failure>(renderLocalSpeech(platform,SC_KOME_MIN,{bufferedOutput},"abc",{},fallback))==Failure::resource_exhausted);
    assert(!sampleWrites&&loads==before&&!pending&&!bufferedOutput.prepareCalls);
    denyBufferedAllocation=false;
    auto prepareBefore=bufferedOutput.prepareCalls;
    assert(renderLocalSpeech(platform,SC_KOME_MIN,{bufferedOutput},"",{},fallback)==success());
    assert(bufferedOutput.prepareCalls==prepareBefore&&loads==before);
    assert(renderLocalSpeech(platform,SC_KOME_MIN,{bufferedOutput},"hello",{},fallback)==success());
    assert(sampleWrites==2&&loads==before+1&&bufferedOutput.prepareCalls==prepareBefore+1);
    bufferedOutput.release();
    assert(!allocatedPcm&&pcmAllocations==pcmReleases);
    sampleWrites=0;
    auto completedBefore=reportCalls;
    prepareBefore=bufferedOutput.prepareCalls;
    assert(std::get<Failure>(renderLocalSpeech(platform,SC_KOME_MIN,{bufferedOutput},"hello",
        [&]{return reportCalls>completedBefore;},fallback))==Failure::cancelled);
    assert(!sampleWrites&&!allocatedPcm&&bufferedOutput.prepareCalls==prepareBefore);
    speakChunks=300;
    assert(std::get<Failure>(renderLocalSpeech(platform,SC_KOME_MIN,{bufferedOutput},"hello",
        [&]{return sampleWrites>=512;},fallback))==Failure::cancelled);
    assert(sampleWrites==512&&!allocatedPcm);
    bufferedOutput.abortPlayback();
    speakChunks=1;

    // Overflow retries only the unplayed segment; preserving all UTF-8 bytes.
    const std::string english="   Hello. More text to read now.";
    assert(stackchan::speech::localSegment(english,24)==9);
    const std::string leading="   "+std::string(150,'x');
    assert(stackchan::speech::localSegment(leading)==stackchan::speech::localSpeechSegmentBytes);
    std::string japanese;
    for(unsigned i=0;i<12;++i)japanese+="こんにちは。";
    std::string reconstructed;
    size_t offset=0;
    unsigned parts=0;
    while(offset<japanese.size()){
        const auto n=stackchan::speech::localSegment(std::string_view(japanese).substr(offset));
        assert(n>0&&n<=stackchan::speech::localSpeechSegmentBytes);
        reconstructed+=japanese.substr(offset,n);
        offset+=n;++parts;
        if(offset<japanese.size())assert((static_cast<unsigned char>(japanese[offset])&0xc0)!=0x80);
    }
    assert(parts>=2&&reconstructed==japanese);
    overflowAboveBytes=42;
    synthesizedText.clear();sampleWrites=0;
    prepareBefore=bufferedOutput.prepareCalls;
    const auto drainBefore=bufferedOutput.drainCalls;
    assert(renderLocalSpeech(platform,SC_KOME_MIN,{bufferedOutput},japanese,{},fallback)==success());
    reconstructed.clear();unsigned successfulSegments=0, overflowingSegments=0;
    for(const auto& piece:synthesizedText) {
        if(piece.size()<=overflowAboveBytes){reconstructed+=piece;++successfulSegments;}
        else ++overflowingSegments;
    }
    assert(overflowingSegments>0&&successfulSegments>1&&reconstructed==japanese);
    assert(sampleWrites==int(successfulSegments*2));
    assert(bufferedOutput.prepareCalls==prepareBefore+successfulSegments);
    assert(bufferedOutput.drainCalls==drainBefore+successfulSegments-1);
    bufferedOutput.release();
    overflowAboveBytes=0;
    bufferedOutput.drainError=Failure::provider_failed;
    sampleWrites=0;
    const auto failedDrainLoads=loads;
    assert(std::get<Failure>(renderLocalSpeech(platform,SC_KOME_MIN,{bufferedOutput},japanese,{},fallback))==Failure::provider_failed);
    assert(loads==failedDrainLoads+1&&sampleWrites==2);
    bufferedOutput.abortPlayback();bufferedOutput.drainError.reset();
    sampleWrites=0;
    const auto cancelAtDrain=bufferedOutput.drainCalls+1;
    assert(std::get<Failure>(renderLocalSpeech(platform,SC_KOME_MIN,{bufferedOutput},japanese,
        [&]{return bufferedOutput.drainCalls==cancelAtDrain;},fallback))==Failure::cancelled);
    assert(sampleWrites==2&&!speakerPrepared);
    expectUnprepared=false;
    // The worker itself never owns an output; all stream/engine leases are gone.
    assert(!ownerAlive&&!engineAlive&&releases==loads);
    assert(!allocatedPcm&&pcmAllocations==pcmReleases);
}
