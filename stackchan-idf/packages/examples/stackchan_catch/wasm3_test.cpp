#include "stackchan/mod_loader.hpp"
#include "stackchan/mod_abi.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <vector>
using stackchan::mod_loader::Module;
struct Display {
    unsigned frames{},delay{},sprites{};
    static int32_t host(void* context,uint32_t op,uint8_t* data,uint32_t bytes) {
        auto& d=*static_cast<Display*>(context);
        switch(op) {
        case SC_MINI_APP_REGISTER:return SC_OK;
        case SC_MINI_APP_SPRITE:++d.sprites;return SC_OK;
        case SC_MINI_APP_CANVAS:{
            sc_mini_canvas h{};std::memcpy(&h,data,sizeof(h));
            assert(h.count && h.count<=128 && bytes==sizeof(h)+h.count*sizeof(sc_mini_draw));++d.frames;return SC_OK;
        }
        case SC_MINI_APP_SCHEDULE_FRAME: {sc_mini_frame_timer t{};std::memcpy(&t,data,sizeof(t));d.delay=t.delay_ms;return SC_OK;}
        default:return SC_INVALID;
        }
    }
};
int main(int argc,char** argv){
    assert(argc==2);
    std::ifstream f(argv[1],std::ios::binary);std::vector<uint8_t> file{std::istreambuf_iterator<char>(f),{}};
    assert(file.size()>20);Module mod;Display display;
    assert(mod.open(file.data()+20,file.size()-20,Display::host,&display));
    auto event=[&](unsigned e){if(!mod.event(e)){std::fprintf(stderr,"event %#x: %s\n",e,mod.error());std::fprintf(stderr,"sprites=%u frames=%u\n",display.sprites,display.frames);std::exit(1);}};
    unsigned handle=0x43;
    event(SC_CONTEXT_CREATED);event(SC_MINI_APP_CREATE_BASE+handle);assert(display.frames==1 && display.sprites==9);
    auto tap=[&](unsigned x){event(SC_MINI_APP_TOUCH_BEGIN_BASE+(x<<8)+80);};
    tap(160);tap(30);
    unsigned steps=0;
    while(display.delay && steps++<300){display.delay=0;event(SC_MINI_APP_FRAME_BASE+handle);}
    assert(steps>9 && steps<300 && !display.delay);
    tap(160);assert(display.delay==600);event(SC_MINI_APP_DISPOSE_BASE+handle);
    std::printf("PASS CATCH wasm3 (title, play, %u frames, game over, restart)\n",steps);
}
