#include "../local_tts_models.h"
#include "../stackchan_local_tts/local_tts_esp.h"
#include "../../../ports/esp_idf/target/local_speech_host.h"
#ifdef TEST_SDK
#include "stackchan/local_speech_tts.hpp"
#include "stackchan/cascaded_conversation.hpp"
#else
#include "../../../ports/esp_idf/target/local_speech_render.hpp"
#endif
#include "../model_pack/local_tts_model_catalog.hpp"
#include "../../../ports/esp_idf/target/stackchan_sd_card.hpp"
#include "sd_model_stubs/esp_heap_caps.h"
#include "sd_model_stubs/mbedtls/md.h"
#include <openssl/sha.h>
#include <cassert>
#include <atomic>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <thread>

extern "C" sc_local_tts_status sc_local_tts_load_sd_models(unsigned, sc_local_tts_cancel_check, void*, sc_local_tts_config*, void**);
extern "C" void sc_local_tts_release_sd_models(void*);
namespace fs = std::filesystem;
using namespace stackchan::local_tts_pack;
namespace {
std::map<void*,size_t> memory;
std::atomic<unsigned> loadedBuffers{};
int allocationsUntilFailure = -1;
const mbedtls_md_info_t sha{};
struct Cancel { int checksBeforeCancel = -1; };
bool cancel(void* user) {
    auto& value=static_cast<Cancel*>(user)->checksBeforeCancel;
    if (value < 0) return false;
    if (value == 0) return true;
    --value; return false;
}
sc_local_tts_status load(unsigned preset, Cancel& cancelled, sc_local_tts_config& cfg, void*& owner) {
    return sc_local_tts_load_sd_models(preset,cancel,&cancelled,&cfg,&owner);
}
void successful(unsigned preset, size_t expected) {
    Cancel cancelled;
    sc_local_tts_config cfg{}; void* owner{};
    assert(load(preset,cancelled,cfg,owner)==SC_LOCAL_TTS_OK && owner && memory.size()==3);
    assert(cfg.models_in_flash && cfg.low_memory && cfg.voice.size + cfg.reading.size + cfg.english.size == expected);
    assert(cfg.reading.size==252762 && cfg.kind==(preset==SC_MAME?SC_LOCAL_MAME:SC_LOCAL_KOME));
    sc_local_tts_release_sd_models(owner); assert(memory.empty());
}
}
void* heap_caps_malloc(size_t n, unsigned mask) {
    assert(mask==(MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
    if (allocationsUntilFailure==0) return nullptr;
    if (allocationsUntilFailure>0) --allocationsUntilFailure;
    auto* p=std::malloc(n); assert(p && memory.emplace(p,n).second); ++loadedBuffers; return p;
}
void heap_caps_free(void* p) {
    if (!p) return;
    assert(memory.erase(p)==1); std::free(p); --loadedBuffers;
}
const mbedtls_md_info_t* mbedtls_md_info_from_type(int type) {return type==MBEDTLS_MD_SHA256? &sha:nullptr;}
int mbedtls_md(const mbedtls_md_info_t*, const uint8_t* bytes,size_t n,uint8_t* output) {return SHA256(bytes,n,output)?0:-1;}

static void checkSdPack() {
    // Test cwd is a newly-created private fixture, not a mounted device.
    successful(SC_KOME_MIN,323808); successful(SC_KOME_STANDARD,369900); successful(SC_MAME,561956);
    Cancel cancelled;
    sc_local_tts_config cfg{}; void* owner{};
    const auto english=fs::path(directory)/"english.bin";
    fs::rename(english,english.string()+".save");
    assert(load(SC_MAME,cancelled,cfg,owner)==SC_LOCAL_TTS_UNAVAILABLE && !owner && memory.empty());
    successful(SC_KOME_MIN,323808);
    fs::rename(english.string()+".save",english);

    // User-modified bytes of correct length still fail integrity.
    const auto yomi=fs::path(directory)/"mame-yomi.bin";
    {std::fstream file(yomi,std::ios::in|std::ios::out|std::ios::binary); char byte; file.get(byte); file.seekp(0); file.put(byte^1);}
    assert(load(SC_KOME_MIN,cancelled,cfg,owner)==SC_LOCAL_TTS_UNAVAILABLE && !owner && memory.empty());
    {std::fstream file(yomi,std::ios::in|std::ios::out|std::ios::binary); char byte; file.get(byte); file.seekp(0); file.put(byte^1);}
    successful(SC_KOME_MIN,323808);

    allocationsUntilFailure=1;
    assert(load(SC_KOME_MIN,cancelled,cfg,owner)==SC_LOCAL_TTS_MEMORY && !owner && memory.empty()); allocationsUntilFailure=-1;
    cancelled.checksBeforeCancel=6;
    assert(load(SC_KOME_MIN,cancelled,cfg,owner)==SC_LOCAL_TTS_CANCELLED && !owner && memory.empty());
    cancelled.checksBeforeCancel=-1;
    assert(load(99,cancelled,cfg,owner)==SC_LOCAL_TTS_INVALID && !owner && memory.empty());
    fs::create_directories("mods"); std::ofstream("mods/test.scmod",std::ios::binary)<<"test";
    uint8_t data[10]{}; size_t used{};
    assert(stackchan::sd_card::read("test.scmod",data,sizeof(data),used)==stackchan::sd_card::Result::ok && used==4);
    assert(stackchan::sd_card::read("../test.scmod",data,sizeof(data),used)==stackchan::sd_card::Result::invalid);
}

static std::thread worker;
static bool spawn(void (*run)(void*), void* arg) {
    // The core lease permits the next worker only after the previous producer
    // is done. Join the completed native test thread before reusing the slot.
    if (worker.joinable()) worker.join();
    worker = std::thread(run,arg);
    return true;
}
static void sleepMs(uint32_t ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }
static uint64_t nowUs() {
    return std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}
enum class ReadOutcome { pending, samples, end };
struct ReadChunk {
    ReadOutcome outcome;
    size_t count{};
};
template<typename Read>
static size_t readToEnd(Read read,bool* sawPending=nullptr) {
    const auto deadline=nowUs()+5000000;
    size_t total=0;
    for (;;) {
        assert(nowUs()<deadline);
        const auto chunk=read();
        switch(chunk.outcome) {
        case ReadOutcome::end: assert(!chunk.count); return total;
        case ReadOutcome::pending:
            assert(!chunk.count); if(sawPending)*sawPending=true; sleepMs(1); break;
        case ReadOutcome::samples: assert(chunk.count); total+=chunk.count; break;
        }
    }
}
const sc_local_tts_platform sc_local_tts_esp_platform{spawn, sleepMs, nowUs, std::malloc, std::free, nullptr};
static const sc_local_tts_model_source source{0,sc_local_tts_load_sd_models,sc_local_tts_release_sd_models};
#ifdef TEST_SDK
static unsigned drains{}, aborts{};
int32_t stackchan_call(uint32_t op, void* bytes, uint32_t size) {
    if (op == SC_AUDIO_DRAIN) {++drains; return SC_OK;}
    if (op == SC_AUDIO_ABORT) {++aborts; return SC_OK;}
    return sc_local_speech_host_call(op,static_cast<uint8_t*>(bytes),size);
}

#else
struct Capture { uint32_t samples{}, hash{2166136261u}; bool nonzero{}; };
static bool capture(void *user, const int16_t *pcm, size_t n) {
    auto &c = *static_cast<Capture *>(user);
    for (size_t i = 0; i < n; ++i) {
        c.nonzero |= pcm[i] != 0;
        c.hash = (c.hash ^ static_cast<uint16_t>(pcm[i])) * 16777619u;
    }
    c.samples += n;
    return true;
}

static void checkModels() {
    struct Case { const char* name; const char* text; };
    const Case cases[]={ {"greeting","こんにちは。今日もよろしくね。"}, {"time","午後3時15分です。"},
                         {"number","整理券の番号は42番です。"}, {"mixed","こんにちは。Hello!"} };
    puts("preset,case,samples,first_us,total_us,memory_peak,pcm_hash");
    for (auto preset:{SC_KOME_MIN,SC_KOME_STANDARD,SC_MAME}) {
        Cancel cancellation;sc_local_tts_config config{};void* owner{};sc_local_tts* engine{};
        assert(load(preset,cancellation,config,owner)==SC_LOCAL_TTS_OK);
        assert(sc_local_tts_create(&config,&engine)==SC_LOCAL_TTS_OK);
        for(const auto& sample:cases) {
            Capture output;sc_local_tts_stats stats{};
            assert(sc_local_tts_speak(engine,sample.text,std::strlen(sample.text),{preset==SC_MAME?1:0,1,0.5f,42},
                                      capture,&output,&stats)==SC_LOCAL_TTS_OK);
            assert(output.samples>0&&output.samples==stats.samples&&output.nonzero);
            std::printf("%u,%s,%u,%lld,%lld,%zu,%08x\n",unsigned(preset),sample.name,output.samples,
                        static_cast<long long>(stats.first_audio_us),static_cast<long long>(stats.total_us),stats.memory_peak,output.hash);
        }
        sc_local_tts_destroy(engine);sc_local_tts_release_sd_models(owner);assert(memory.empty());
    }
}
static void checkStream(sc_local_tts_preset preset) {
    sc_local_tts_stream* stream{};
    constexpr char text[]="こんにちは。今日もよろしくね。";
    const sc_local_tts_options options{preset==SC_MAME?1:0,1,0.5f,42};
    auto start=[&]{assert(sc_local_tts_start_preset(&sc_local_tts_esp_platform,preset,text,sizeof(text)-1,options,&stream)==SC_LOCAL_TTS_OK);};
    start();
    int16_t block[512];
    const auto total=readToEnd([&]()->ReadChunk {
        const auto r=sc_local_tts_stream_poll(stream,block,512);
        assert(r.kind!=SC_LOCAL_TTS_ERROR&&r.status==SC_LOCAL_TTS_OK);
        if(r.kind==SC_LOCAL_TTS_END)return {ReadOutcome::end,r.samples};
        if(r.kind==SC_LOCAL_TTS_PENDING)return {ReadOutcome::pending,r.samples};
        assert(r.kind==SC_LOCAL_TTS_SAMPLES);return {ReadOutcome::samples,r.samples};
    });
    assert(total>SC_LOCAL_TTS_RING_SAMPLES);sc_local_tts_stream_detach(stream);worker.join();
    start();sc_local_tts_stream_cancel(stream);
    {const auto r=sc_local_tts_stream_poll(stream,block,512);assert(r.kind==SC_LOCAL_TTS_ERROR&&r.status==SC_LOCAL_TTS_CANCELLED&&!r.samples);}
    sc_local_tts_stream_detach(stream);worker.join();
    start();sc_local_tts_stream_detach(stream);worker.join();
    // Stalled consumer must not leave the actual producer waiting forever.
    start();worker.join();
    for(;;){const auto r=sc_local_tts_stream_poll(stream,block,512);
        if(r.kind==SC_LOCAL_TTS_ERROR){assert(r.status==SC_LOCAL_TTS_FAILED&&!r.samples);break;}
        assert(r.kind==SC_LOCAL_TTS_SAMPLES&&r.status==SC_LOCAL_TTS_OK&&r.samples);}
    sc_local_tts_stream_detach(stream);assert(memory.empty());
}
#endif
#ifdef TEST_SDK
static void checkLocalSpeech() {
    using stackchan::voice::LocalSpeech;
    LocalSpeech speech;
    int16_t pcm[SC_LOCAL_SPEECH_CHUNK];
    assert(speech.poll(pcm, SC_LOCAL_SPEECH_CHUNK).error() == SC_UNAVAILABLE);
    const LocalSpeech::Preset presets[] = {LocalSpeech::Preset::komeMin, LocalSpeech::Preset::kome, LocalSpeech::Preset::mame};
    for (const auto preset : presets) {
        assert(speech.start(preset, "こんにちは。", preset == LocalSpeech::Preset::mame ? 1 : 0).isOk());
        assert(speech.start(preset, "こんにちは。").error() == SC_BUSY);
        const auto total=readToEnd([&]()->ReadChunk {
            auto result=speech.poll(pcm,SC_LOCAL_SPEECH_CHUNK);
            assert(result.isOk());const auto chunk=result.value();
            if(chunk.kind==LocalSpeech::Poll::finished)return {ReadOutcome::end,chunk.count};
            if(chunk.kind==LocalSpeech::Poll::pending)return {ReadOutcome::pending,chunk.count};
            assert(chunk.kind==LocalSpeech::Poll::samples);return {ReadOutcome::samples,chunk.count};
        });
        assert(total > 0);
        speech.close();
        worker.join();
        assert(speech.start(preset, "こんにちは。").isOk());
        speech.close();
        worker.join();
        assert(speech.poll(pcm, SC_LOCAL_SPEECH_CHUNK).error() == SC_UNAVAILABLE);
        std::printf("C++ LocalSpeech preset %d: %zu samples; busy, EOF and cancellation passed\n",
                    int(preset), total);
    }
}

namespace {
using namespace stackchan::voice;
struct FakeSTT : STT {
    ProviderResult<Transcription*> open(const Options&) override { return ProviderResult<Transcription*>::err({Failure::Code::unsupportedCapability, "unused"}); }
};
struct FakeAgent : Agent {
    AgentResult run(const AgentRequest&, const AgentOptions&) override {
        static const OutputContent content{OutputContent::Type::outputText, "こんにちは。"};
        static const OutputItem item{OutputMessage{"test", Phase::finalAnswer, {&content,1}}};
        return {{"test", ModelResponse::Status::completed,{&item,1}}, {}};
    }
};
void checkConversation() {
    FakeSTT stt;
    FakeAgent agent;
    LocalSpeechTTS tts;
    CascadedConversation conversation(stt, agent, tts);
    assert(conversation.open({}).isOk());
    const InputContent input{InputContent::Type::text,"hello"};
    auto first=conversation.submit({Role::user,{&input,1}});
    assert(first.isOk() && conversation.collectAgent().isOk());
    assert(conversation.openReply("default", {24000,1}).isOk());
    assert(conversation.writeReply().isOk() && conversation.sealReply().isOk());
    int16_t pcm[512];
    bool pending=false;
    readToEnd([&]()->ReadChunk {
        const auto result=conversation.readReply(pcm,512);
        if(result.isErr()){assert(result.error()==SC_BUSY&&first.value().done().error()==SC_BUSY);return {ReadOutcome::pending};}
        if(!result.value())return {ReadOutcome::end};
        return {ReadOutcome::samples,result.value()};
    },&pending);
    assert(pending && first.value().done().error()==SC_BUSY && !drains);
    assert(conversation.drainTurn().isOk() && drains==1 && first.value().done().value().status==TurnStatus::completed);
    worker.join();
    auto second=conversation.submit({Role::user,{&input,1}});
    assert(second.isOk() && conversation.collectAgent().isOk());
    assert(conversation.openReply("default",{24000,1}).isOk() && conversation.writeReply().isOk() && conversation.sealReply().isOk());
    assert(conversation.interrupt().isOk() && aborts==1 && second.value().done().value().status==TurnStatus::interrupted);
    worker.join();
    assert(conversation.close({}).isOk());
    std::puts("Cascaded conversation actual model: pending not EOF, drain, completion, second-turn interrupt passed");
}
}
static void checkProvider() {
    checkConversation();
    using namespace stackchan::voice;
    LocalSpeechTTS first, second;
    bool aborted = false;
    const TTS::Options options{"default", {24000, 1}, {&aborted}};
    int16_t pcm[512];
    auto opened = first.open(options);
    assert(opened.isOk());
    auto& speech = *opened.value();
    assert(first.open(options).error().code == Failure::Code::deviceBusy);
    assert(speech.write("こんにちは。").isOk());
    assert(speech.endInput().isOk());
    auto other = second.open(options);
    assert(other.isOk());
    assert(other.value()->write("第二の会話").isOk());
    assert(other.value()->endInput().error().code == Failure::Code::deviceBusy);
    other.value()->close();
    bool pending=false;
    const auto count=readToEnd([&]()->ReadChunk {
        auto result=speech.output().read(pcm,512);
        if(result.isErr()){assert(result.error().code==Failure::Code::deviceBusy);return {ReadOutcome::pending};}
        if(!result.value())return {ReadOutcome::end};
        return {ReadOutcome::samples,result.value()};
    },&pending);
    assert(count > 0 && pending);
    speech.close();
    worker.join();
    auto next = second.open(options);
    assert(next.isOk());
    assert(next.value()->write("キャンセル").isOk());
    assert(next.value()->endInput().isOk());
    aborted = true;
    assert(next.value()->output().read(pcm, 512).error().code == Failure::Code::cancelled);
    next.value()->close();
    worker.join();
    aborted = false;
    assert(second.open(options).isOk());
    auto empty = second.open(options);
    assert(empty.isErr());
    // Scope shutdown after the interrupted session must not strand the native lease.
    std::puts("local speech TTS: pending, EOF, double conversation, cancellation, reopen passed");
}
#else
using namespace stackchan::voice;
struct Audio final : AudioRuntime {
    bool leased{}, fail{}, prepared{}, firstWriteWithModel{};
    unsigned writes{}, releases{}, aborts{};
    size_t samples{};
    Status acquire(MediaBudget, LevelListener = {}) override { assert(!leased); leased = true; prepared=false; firstWriteWithModel=false; writes=0; return success(); }
    Status setInputEnabled(bool) override { return Failure::unsupported_capability; }
    Status setVolume(float) override { return success(); }
    Status preparePlayback(PcmFormat f) override {
        assert(leased&&!prepared&&f.sampleRate==24000&&f.channels==1&&!loadedBuffers.load());
        prepared=true; return success();
    }
    Status read(PcmFormat, int16_t*, size_t) override { return Failure::unsupported_capability; }
    Status write(PcmFormat format, const int16_t* data, size_t count) override {
        assert(leased && prepared && format.sampleRate == 24000 && format.channels == 1 && data && count && count <= 512);
        if (!writes) firstWriteWithModel=loadedBuffers.load()==3;
        ++writes;
        samples += count;
        return fail ? Status(Failure::provider_failed) : success();
    }
    Status release() override { assert(leased); leased = false; ++releases; return success(); }
    Status abortPlayback() override { assert(leased); leased = false; ++aborts; return success(); }
};
static void checkRenderer() {
    using stackchan::speech::renderLocalSpeech;
    Audio audio;
    for (auto preset : {SC_KOME_MIN, SC_KOME_STANDARD, SC_MAME}) {
        audio.acquire({40, 2048});
        auto status = renderLocalSpeech(sc_local_tts_esp_platform, preset, {audio}, "こんにちは。", {});
        assert(std::holds_alternative<std::monostate>(status));
        assert(audio.samples > SC_LOCAL_TTS_RING_SAMPLES && audio.leased && !audio.releases && !audio.aborts);
        // This phrase exceeds the ring. First output must occur while the
        // actual external model is alive, not after whole-utterance generation.
        assert(audio.firstWriteWithModel);
        audio.release();
        worker.join();
        audio.releases = 0;
        audio.samples = 0;
    }
    audio.acquire({40, 2048});
    audio.writes = 0;
    auto cancelled = renderLocalSpeech(sc_local_tts_esp_platform, SC_KOME_MIN, {audio}, "こんにちは。", [&]{return audio.writes > 0;});
    assert(std::get<Failure>(cancelled) == Failure::cancelled && audio.writes == 1 && audio.leased);
    audio.abortPlayback();
    worker.join();
    audio.acquire({40, 2048});
    audio.fail = true;
    auto failed = renderLocalSpeech(sc_local_tts_esp_platform, SC_KOME_MIN, {audio}, "こんにちは。", {});
    assert(std::get<Failure>(failed) == Failure::provider_failed && audio.leased);
    audio.abortPlayback();
    worker.join();
    std::puts("native playback renderer: all presets streamed during model lifetime; shared output lease, cancel, write failure passed");
}

#endif
int main(){
#ifdef TEST_SDK
    #ifdef STACKCHAN_LOCAL_TTS_EXTERNAL_MODELS
    sc_local_tts_register_external_models(&source);
    std::puts("SDK with verified SD models");
    #else
    // The Moddable build uses linked accessors; no external source registered.
    std::puts("SDK with embedded vendor models");
    #endif
    checkLocalSpeech();checkProvider();
    std::puts("Real model MOD ABI and cascaded provider passed");
#else
    checkSdPack(); // private pack is restored before synthesis cases
    checkModels();
    sc_local_tts_register_external_models(&source);
    checkStream(SC_KOME_MIN);checkStream(SC_MAME);
    checkRenderer();
    std::puts("Real model, SD integrity, worker and standard renderer passed");
#endif
    assert(!worker.joinable()&&memory.empty()&&!loadedBuffers.load());
}
