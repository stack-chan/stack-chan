#include "stackchan/cores3_audio.hpp"
#include "stackchan/mod_abi.h"
#include "cores3_stream.hpp"
#include "playback_pcm.hpp"
#include "../stackchan_local_tts/task_affinity.hpp"
#include <vector>
#include "freertos/task.h"
#include <atomic>
#include <cassert>
#include <chrono>
#include <thread>

using namespace stackchan::voice;
namespace {
std::thread worker;
std::atomic<unsigned> opens{}, closes{}, frames{};
bool failOpen{}, failTask{};
unsigned pinnedCalls{};
void join() { if (worker.joinable()) worker.join(); }
}

BaseType_t xTaskCreate(void (*entry)(void*), const char*, uint32_t, void* context,
                     unsigned, TaskHandle_t* task) {
    join();
    if (failTask) return 0;
    *task = context;
    worker=std::thread(entry,context);
    return pdPASS;
}
BaseType_t xTaskCreatePinnedToCore(void (*entry)(void*), const char* name, uint32_t stack, void* context,
                                 unsigned priority, TaskHandle_t* task, BaseType_t core) {
    assert(core==0);
    ++pinnedCalls;
    return xTaskCreate(entry,name,stack,context,priority,task);
}
void vTaskDelete(TaskHandle_t) {}
void vTaskDelay(TickType_t) {std::this_thread::sleep_for(std::chrono::milliseconds(1));}
void xTaskNotifyGive(TaskHandle_t) {}
uint32_t ulTaskNotifyTake(BaseType_t,TickType_t) {vTaskDelay(1);return 0;}
int64_t esp_timer_get_time() {
    using namespace std::chrono;
    return duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count();
}
bool CoreS3Stream::open(Mode mode,uint32_t rate,uint8_t) {
    assert(mode==Mode::playback&&rate==48000&&!input_&&!output_);
    ++opens;
    if(failOpen)return false;
    output_=true;
    return true;
}
bool CoreS3Stream::close() {
    if(output_)++closes;
    input_=output_=false;
    return true;
}
Outcome<size_t> CoreS3Stream::readableFrames(){assert(false);return Failure::unsupported_capability;}
Status CoreS3Stream::read(int16_t*,size_t){assert(false);return Failure::unsupported_capability;}
Status CoreS3Stream::write(const int16_t*,size_t n,size_t& accepted){
    assert(output_);
    frames+=n;
    accepted=n;
    return success();
}

int main(){
    // Compare the optimized exact 24->48 kHz path against the original
    // interpolation equation across split writes and signed extremes.
    const std::vector<int16_t> input{-32768,32767,-3,0,2,-1,100,-99};
    std::vector<int16_t> reference{input.front()}, actual;
    for(size_t i=1;i<input.size();++i) {
        reference.push_back((int32_t(input[i-1])*24000+int32_t(input[i])*24000)/48000);
        reference.push_back(input[i]);
    }
    reference.push_back(input.back());
    PlaybackPcm pcm24(24000);
    auto submit=[&](int16_t* mono,size_t count)->Status {
        actual.insert(actual.end(),mono,mono+count);return success();
    };
    assert(pcm24.render(input.data(),3,false,submit)==success());
    assert(pcm24.render(input.data()+3,input.size()-3,false,submit)==success());
    assert(pcm24.render(nullptr,0,true,submit)==success());
    assert(actual==reference);

    static_assert(SC_AUDIO_PREPARE==78&&SC_AUDIO_DRAIN==79&&SC_AUDIO_WRITE==15);
    auto& audio=coreS3Audio();
    const PcmFormat mono{24000,1};
    assert(std::get<Failure>(audio.preparePlayback(mono))==Failure::cancelled);
    assert(audio.acquire({40,2048})==success());
    assert(std::get<Failure>(audio.preparePlayback({7999,1}))==Failure::unsupported_capability);
    assert(std::get<Failure>(audio.preparePlayback({24000,2}))==Failure::unsupported_capability);
    assert(!opens);
    assert(audio.preparePlayback(mono)==success());
    assert(audio.preparePlayback(mono)==success()&&opens==1);
    assert(pinnedCalls==0);
    assert(std::get<Failure>(prepareCoreS3LocalSpeech(audio,mono))==Failure::device_busy);
    assert(std::get<Failure>(audio.preparePlayback({16000,1}))==Failure::device_busy);
    assert(audio.playbackStats().submittedFrames==0&&audio.playbackStats().outputFrames==0);
    assert(audio.abortPlayback()==success());join();
    assert(closes==1&&frames==0);

    // Release an unused prepared stream, with no priming or emitted audio.
    assert(audio.acquire({40,2048})==success());
    assert(audio.preparePlayback(mono)==success());
    assert(audio.release()==success());join();
    assert(opens==2&&closes==2&&frames==0);

    // Failure reserving output is reported before the worker/model can begin.
    assert(audio.acquire({40,2048})==success());
    failOpen=true;
    assert(std::get<Failure>(audio.preparePlayback(mono))==Failure::provider_failed);
    failOpen=false;failTask=true;
    assert(std::get<Failure>(audio.preparePlayback(mono))==Failure::resource_exhausted);
    failTask=false;
    assert(audio.abortPlayback()==success());join();
    assert(opens==4&&closes==3&&frames==0);

    // Prepared and legacy-lazy paths both submit exactly the requested PCM.
    int16_t pcm[512]{};
    for(bool prepare:{true,false}) {
        assert(audio.acquire({40,2048})==success());
        if(prepare)assert(audio.preparePlayback(mono)==success());
        assert(audio.write(mono,pcm,512)==success());
        assert(audio.release()==success());join();
        assert(audio.playbackStats().submittedFrames==512);
        assert(audio.playbackStats().outputFrames==1024);
    }
    assert(opens==6&&closes==5&&frames==2048);
    // Only a selected local model requests fixed feeder placement, under the same lease.
    const auto previousOpens=opens.load(), previousCloses=closes.load();
    assert(audio.acquire({40,2048})==success());
    assert(prepareCoreS3LocalSpeech(audio,mono)==success());
    assert(prepareCoreS3LocalSpeech(audio,mono)==success()&&pinnedCalls==1);
    assert(std::get<Failure>(audio.preparePlayback(mono))==Failure::device_busy);
    assert(audio.abortPlayback()==success());join();
    assert(opens==previousOpens+1&&closes==previousCloses+1);
    assert(audio.acquire({40,2048})==success());
    assert(audio.preparePlayback(mono)==success()&&pinnedCalls==1);
    assert(audio.release()==success());join();
    assert(opens==previousOpens+2&&closes==previousCloses+2);
    assert(audio.acquire({40,2048})==success());
    failTask=true;
    assert(std::get<Failure>(prepareCoreS3LocalSpeech(audio,mono))==Failure::resource_exhausted);
    failTask=false;
    assert(audio.abortPlayback()==success());join();
    assert(opens==previousOpens+3&&closes==previousCloses+3);
    assert(audio.acquire({40,2048})==success());
    assert(audio.preparePlayback(mono)==success());
    assert(audio.release()==success());join();
    assert(opens==previousOpens+4&&closes==previousCloses+4&&pinnedCalls==2);
}
