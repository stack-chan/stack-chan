#include <stackchan/mod.hpp>
#include <stackchan/child.hpp>
#include "catalog.generated.hpp"

#ifndef TV_ORIGIN
#define TV_ORIGIN "https://example.invalid"
#endif
using namespace stackchan;

namespace tv {
enum class State { stopped, opening, reading, launching, playing, failed };
State state=State::stopped;
MainScreenHandle screen{};
unsigned channel{}, failures{}, received{};
uint64_t deadline{}, switchAt{};
bool zap{}, httpOpen{};
ChildArtifact<SC_CHILD_MAX_BYTES> download;
ChildCanvas child;
RetainedScene foreground{};
Http::Request<256> request{};
Http::Chunk<1024> chunk{};
Http http;
uint64_t clock(){
    auto result=detail::read<sc_voice_timing>(SC_VOICE_TIMING);
    return result.isOk()?result.value().now_us/1000:0;
}
void release(){
    if(httpOpen){http.close();httpOpen=false;}
    child.close();
    received=0;
}
void stop(){
    release();
    if (foreground.token) foreground.close();
    foreground={};
    state=State::stopped;screen={};
}
Status schedule(StackchanContext& ctx,unsigned ms=50){return ctx.lifecycle.schedule(ms);}
void next(bool failed){
    release();channel=(channel+1)%catalogCount;
    if(failed && ++failures>=catalogCount){state=State::failed;screen.setText("No channels. Tap to retry.");return;}
    if(!failed)failures=0;
    state=State::opening;
}
Status setup(StackchanContext& ctx){
    MainScreen view{};
    view.text="MEANINGLESS TV - loading...";
    view.onTouch=[](void*,MainScreenHandle,uint16_t,uint16_t){zap=true;};
    view.onClose=[](void*){stop();};
    const auto result=ctx.ui.setMain(view);
    if(result.isErr())return Status::ok({});
    screen=result.value(); state=State::opening;
    return schedule(ctx);
}
Status advance(StackchanContext& ctx){
    if(state==State::stopped)return Status::ok({});
    const auto t=clock();
    if(!t){stop();return Status::ok({});}
    if(zap){zap=false;if(state==State::failed)failures=0;next(false);return schedule(ctx);}
    if(state==State::failed)return schedule(ctx);
    if(state==State::opening){
        char url[256]{};
        constexpr char origin[]=TV_ORIGIN;
        const auto& c=catalog[channel];
        static_assert(sizeof(origin)<=sizeof(url));
        unsigned length=0;
        while(c.path[length]) {
            if(length>=sizeof(url)-sizeof(origin)) {next(true);return schedule(ctx);}
            ++length;
        }
        unsigned n=0;
        for(unsigned i=0;i<sizeof(origin)-1;++i)url[n++]=origin[i];
        for(unsigned i=0;i<length;++i)url[n++]=c.path[i];
        deadline=t+3000;
        screen.setText("Tuning channel...");
        auto opened=http.open(request,Http::Method::get,{url,n});
        httpOpen=opened.isOk();
        if(!httpOpen || opened.value()!=200 || clock()>=deadline){next(true);return schedule(ctx);}
        received=0; state=State::reading;
        return schedule(ctx,10);
    }
    if(state==State::reading){
        if(t>=deadline){next(true);return schedule(ctx);}
        const auto result=http.read(chunk);
        if(result.isErr() || clock()>=deadline){next(true);return schedule(ctx);}
        const auto bytes=result.value();
        const auto& c=catalog[channel];
        if(bytes.size>c.length-received){next(true);return schedule(ctx);}
        if(bytes.size){
            detail::copy(download.binary+received,bytes.data,bytes.size);
            received+=bytes.size;
            return schedule(ctx,10);
        }
        http.close();httpOpen=false;
        if(received!=c.length){next(true);return schedule(ctx);}
        state=State::launching;
        return schedule(ctx);
    }
    if(state==State::launching){
        if(t>=deadline){next(true);return schedule(ctx);}
        if (catalog[channel].permission == SC_CHILD_RETAINED && !foreground.token) {
            auto opened = RetainedScene::open(SC_SCENE3D_FOREGROUND,screen);
            if (opened.isErr()) { next(true); return schedule(ctx); }
            foreground = opened.value();
        }
        const auto launched=child.open(screen,download,received,catalog[channel].hash,static_cast<ChildDraw>(catalog[channel].permission));
        if(launched.isErr()){
            if(launched.error()!=SC_BUSY)next(true);
            return schedule(ctx);
        }
        state=State::playing;failures=0;switchAt=t+5000;
        return schedule(ctx);
    }
    if(t>=switchAt){next(false);return schedule(ctx);}
    const auto result=child.frame();
    if(result.isErr() && result.error()!=SC_BUSY)next(true);
    return schedule(ctx);
}
Status close(StackchanContext&){stop();return Status::ok({});}
constexpr Mod mod{.onContextCreated=setup,.onClose=close,.onTimer=advance};
}
STACKCHAN_MOD(tv::mod)
