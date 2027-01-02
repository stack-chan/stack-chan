#include "stackchan/mod.hpp"
#include <cassert>
#include <cstring>

namespace {
bool supported=true;
unsigned calls{};
}
extern "C" int32_t stackchan_call(uint32_t op,void* data,uint32_t size){
    assert(op==SC_AUDIO_PREPARE&&size==sizeof(uint32_t));
    uint32_t sampleRate{};
    std::memcpy(&sampleRate,data,sizeof(sampleRate));
    assert(sampleRate==24000);
    ++calls;
    return supported?SC_OK:SC_UNAVAILABLE;
}
int main(){
    static_assert(SC_AUDIO_PREPARE==78&&SC_AUDIO_DRAIN==79);
    stackchan::voice::AudioRuntime audio;
    assert(audio.preparePlayback(24000).isOk());
    supported=false;
    assert(audio.preparePlayback(24000).error()==SC_UNAVAILABLE);
    assert(calls==2);
}
