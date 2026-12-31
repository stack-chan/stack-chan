#include "child_module.hpp"
#include "stackchan/drawer_model.hpp"
#include <algorithm>
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <thread>
#include <vector>
using namespace stackchan;
using namespace std::chrono;
using Clock=steady_clock;
using Bytes=std::vector<uint8_t>;
static Bytes read(const std::filesystem::path& p){std::ifstream f(p,std::ios::binary);return {std::istreambuf_iterator<char>(f),{}};}
static void ppm(const std::filesystem::path& p, const std::array<uint16_t,320*240>& pixels){
    std::ofstream f(p,std::ios::binary);f<<"P6\n320 240\n255\n";
    for(uint16_t c:pixels){char rgb[]{char(((c>>11)&31)*255/31),char(((c>>5)&63)*255/63),char((c&31)*255/31)};f.write(rgb,3);}
}
struct Fixture {
    std::filesystem::path output;
    expression::DrawerModel drawer;
    child::Module child;
    mod_loader::Module parent;
    unsigned delay=50, frameCount=0, totalRequests=0;
    unsigned currentChannel=0, downloaded=0, offset=0;
    bool badFirst=true, noForbidden=true;
    std::vector<unsigned> shown;
    std::vector<double> times, frameTimes, httpTimes;
    unsigned stationFrames{};
    bool record{}, newStation{};
    std::vector<double> switches;
    Clock::time_point tune{},start=Clock::now();
    Bytes response;
    std::array<uint16_t,320*240> pixels{};
    explicit Fixture(std::filesystem::path p):output(std::move(p)){}
    void render(){
        auto snap=drawer.snapshot();
        pixels.fill(0);
        expression::drawDrawer({pixels.data(),320,240,320},snap);
        if(shown.empty() || shown.back()!=currentChannel){
            shown.push_back(currentChannel);
            switches.push_back(duration<double,std::milli>(Clock::now()-tune).count());
            if(record)std::cout<<"channel "<<currentChannel<<" rendered after "<<switches.back()<<"ms\n";
            stationFrames=0;newStation=true;
        }
        ++frameCount; ++stationFrames;
    }
    static int32_t present(void* ctx,uint32_t op,uint8_t* data,uint32_t n){
        auto& f=*static_cast<Fixture*>(ctx);
        if(op!=SC_MAIN_CANVAS || n<sizeof(uint32_t))return SC_INVALID;
        uint32_t session{};std::memcpy(&session,data,sizeof(session));
        if(!f.drawer.setMainCanvas(session,false,data+sizeof(session),n-sizeof(session)))return SC_INVALID;
        f.render();return SC_OK;
    }
    static int32_t dispatch(void* ctx,uint32_t op,uint8_t* data,uint32_t n){
        auto& f=*static_cast<Fixture*>(ctx);
        switch(op){
        case SC_MAIN_OPEN: {
            if(n!=sizeof(sc_mini_app_view))return SC_INVALID;
            sc_mini_app_view view{};std::memcpy(&view,data,n);
            if(!f.drawer.setMain(view))return SC_IO;
            std::memcpy(data,&view,n);return SC_OK;
        }
        case SC_MAIN_CURRENT: {
            const auto s=f.drawer.currentMain();if(n!=sizeof(s))return SC_INVALID;std::memcpy(data,&s,n);return SC_OK;
        }
        case SC_MAIN_TEXT: {
            sc_mini_app_view view{};if(n!=sizeof(view))return SC_INVALID;std::memcpy(&view,data,n);
            return f.drawer.setMainText(view)?SC_OK:SC_INVALID;
        }
        case SC_MAIN_CLOSE: {
            uint32_t s{};if(n!=sizeof(s))return SC_INVALID;std::memcpy(&s,data,n);f.drawer.closeMain(s);f.child.reconcile(0);return SC_OK;
        }
        case SC_SCHEDULE: if(n!=sizeof(f.delay))return SC_INVALID;std::memcpy(&f.delay,data,n);return SC_OK;
        case SC_VOICE_TIMING: {
            sc_voice_timing v{};v.now_us=1000+duration_cast<microseconds>(Clock::now()-f.start).count();
            if(n!=sizeof(v))return SC_INVALID;std::memcpy(data,&v,n);return SC_OK;
        }
        case SC_HTTP_OPEN: {
            sc_http_open h{};if(n<sizeof(h))return SC_INVALID;std::memcpy(&h,data,sizeof(h));
            if(h.method || h.authorization_size || h.body_size || h.content_type_size || n!=sizeof(h)+h.url_size)return SC_INVALID;
            const std::string url(reinterpret_cast<char*>(data)+sizeof(h),h.url_size);
            const char* urls[]{"http://127.0.0.1:18765/pudding.wasm","http://127.0.0.1:18765/elevator.wasm","http://127.0.0.1:18765/chair.wasm"};
            unsigned channel=3;for(unsigned i=0;i<3;++i)if(url==urls[i])channel=i;
            if(channel==3)return SC_INVALID;
            f.tune=Clock::now();f.currentChannel=channel;++f.totalRequests;f.response.clear();f.offset=0;
            // The fixture permits only fixed loopback URLs. No guest-supplied shell command.
            const std::string command=std::string("curl --noproxy '*' --fail --silent --max-time 2 ")+urls[channel];
            FILE* pipe=popen(command.c_str(),"r");if(!pipe)return SC_IO;
            uint8_t buffer[1024];size_t count;while((count=fread(buffer,1,sizeof(buffer),pipe)))f.response.insert(f.response.end(),buffer,buffer+count);
            h.status=pclose(pipe)==0?200:500;
            f.httpTimes.push_back(duration<double,std::milli>(Clock::now()-f.tune).count());
            if(f.badFirst){f.badFirst=false;if(!f.response.empty())f.response.back()^=1;}
            std::memcpy(data,&h,sizeof(h));return SC_OK;
        }
        case SC_HTTP_READ: {
            if(n<=sizeof(sc_http_read))return SC_INVALID;
            unsigned count=std::min<unsigned>(n-sizeof(sc_http_read),f.response.size()-f.offset);
            sc_http_read h{count};std::memcpy(data,&h,sizeof(h));if(count)std::memcpy(data+sizeof(h),f.response.data()+f.offset,count);
            f.offset+=count;return SC_OK;
        }
        case SC_HTTP_CLOSE: f.response.clear();f.offset=0;return SC_OK;
        case SC_CHILD_OPEN:case SC_CHILD_FRAME:case SC_CHILD_CLOSE:
            return f.child.call(op,data,n,f.drawer.currentMain(),present,&f);
        default: f.noForbidden=false;return SC_UNAVAILABLE;
        }
    }
    bool event(uint32_t kind){
        child.beginParentEvent();
        child.reconcile(drawer.currentMain());
        const auto oldFrames=frameCount;
        auto begin=Clock::now();
        auto ok=parent.event(kind);
        child.reconcile(drawer.currentMain());
        const double ms=duration<double,std::milli>(Clock::now()-begin).count();
        if(kind==SC_TIMER){times.push_back(ms);if(frameCount!=oldFrames && !newStation)frameTimes.push_back(ms);}
        if(record && frameCount!=oldFrames){
            if(newStation)ppm(output/("channel-"+std::to_string(currentChannel)+".ppm"),pixels);
            if((stationFrames&1)==1)ppm(output/("clip-"+std::to_string(currentChannel)+"-"+std::to_string(stationFrames)+".ppm"),pixels);
        }
        newStation=false;
        if(!ok)std::cerr<<"parent error "<<parent.error()<<" for "<<kind<<"\n";
        return ok;
    }
};
static Bytes packet(const Bytes& wasm,uint32_t session){
    sc_child_open h{session,SC_CHILD_CANVAS,{}};
    auto hash=child::sha256(wasm.data(),wasm.size());std::memcpy(h.sha256,hash.data(),hash.size());
    Bytes result(sizeof(h)+wasm.size());std::memcpy(result.data(),&h,sizeof(h));std::memcpy(result.data()+sizeof(h),wasm.data(),wasm.size());return result;
}
static void guardTests(Fixture& f){
    sc_mini_app_view view{};assert(f.drawer.setMain(view));
    auto now=[&](){std::this_thread::sleep_for(milliseconds(41));f.child.beginParentEvent();};
    for(unsigned i=0;i<9;++i){auto raw=read(f.output/("bad"+std::to_string(i)+".wasm"));
        assert(child::childProfile(raw.data(),raw.size()));
        auto bytes=packet(raw,view.handle);
        now();auto frames=f.frameCount;assert(f.child.call(SC_CHILD_OPEN,bytes.data(),bytes.size(),view.handle,Fixture::present,&f)!=SC_OK);
        assert(!f.child.active() && f.frameCount==frames);}
    auto wasm=read(f.output/"pudding.wasm");
    assert(child::childProfile(wasm.data(),wasm.size()));
    for(auto bytes : {Bytes{0,97,115,109,1,0,0,0,1,3,0xff,0xff,0x3f},Bytes{0,97,115,109,1,0,0,0,3,3,0xff,0xff,0x3f},Bytes{0,97,115,109,1,0,0,0,5,4,1,1,1,8}})
        assert(!child::childProfile(bytes.data(),bytes.size()));
    auto excessive=wasm;
    child::Reader r{excessive.data()+8,excessive.data()+excessive.size()},sec{};
    bool found=false;
    while(!r.done()){uint8_t id{};uint32_t n{};assert(r.byte(id)&&r.leb(n)&&r.sub(n,sec));
        if(id==5){assert(sec.end-sec.p==4 && sec.p[0]==1 && sec.p[1]==1 && sec.p[3]==2);
            excessive[size_t(sec.p-excessive.data())+3]=8;found=true;break;}}
    assert(found && !child::childProfile(excessive.data(),excessive.size()));
    auto memory=packet(excessive,view.handle);now();
    assert(f.child.call(SC_CHILD_OPEN,memory.data(),memory.size(),view.handle,Fixture::present,&f)!=SC_OK);
    auto good=packet(wasm,view.handle), wrong=good;wrong[8]^=1;
    now();assert(f.child.call(SC_CHILD_OPEN,wrong.data(),wrong.size(),view.handle,Fixture::present,&f)!=SC_OK);
    auto oversize=good;oversize.resize(SC_CHILD_MAX_BYTES+sizeof(sc_child_open)+1);
    now();assert(f.child.call(SC_CHILD_OPEN,oversize.data(),oversize.size(),view.handle,Fixture::present,&f)!=SC_OK);
    auto malformed=packet(Bytes{1,2,3,4},view.handle);
    now();assert(f.child.call(SC_CHILD_OPEN,malformed.data(),malformed.size(),view.handle,Fixture::present,&f)!=SC_OK);
    now();assert(f.child.call(SC_CHILD_OPEN,good.data(),good.size(),view.handle,Fixture::present,&f)==SC_OK);
    assert(f.child.call(SC_CHILD_FRAME,nullptr,0,view.handle,Fixture::present,&f)==SC_BUSY);
    sc_mini_app_view replacement{};assert(f.drawer.setMain(replacement));f.child.reconcile(replacement.handle);assert(!f.child.active());
    now();assert(f.child.call(SC_CHILD_FRAME,nullptr,0,replacement.handle,Fixture::present,&f)!=SC_OK);
    f.child.reset();f.drawer.reset();f.shown.clear();f.times.clear();f.switches.clear();f.frameCount=0;f.newStation=false;f.record=true;
    std::cout<<"guards 9 executable traps/forbidden guests, memory profile, hash, size, scope and lifetime pass\n";
}
int main(int argc,char** argv){
    std::cout.setf(std::ios::unitbuf);
    assert(argc==2);
    Fixture f(argv[1]);guardTests(f);
    auto parent=read(f.output/"player.wasm");
    assert(f.parent.open(parent.data(),parent.size(),Fixture::dispatch,&f));
    assert(f.event(SC_CONTEXT_CREATED));
    bool tapped=false, autoSeen=false;auto start=Clock::now();unsigned afterTap=0;
    while(Clock::now()-start<seconds(12)){
        std::this_thread::sleep_for(milliseconds(f.delay?f.delay:50));
        assert(f.event(SC_TIMER));
        if(f.shown.size()>=2 && f.stationFrames>=30 && !tapped){autoSeen=true;afterTap=f.shown.size();assert(f.event(SC_MAIN_TOUCH_BASE+(140u<<8)+90));tapped=true;}
        if(tapped && f.shown.size()>afterTap && f.stationFrames>=30)break;
    }
    assert(autoSeen && tapped && f.shown.size()>=3 && f.shown[0]==1 && f.shown[1]==2 && f.shown[2]==0);
    assert(f.totalRequests>=4 && f.frameCount>=75 && f.noForbidden);
    assert(f.event(SC_CLOSE));assert(!f.child.active() && f.response.empty());
    auto report=[](const char* name,std::vector<double> v){
        assert(!v.empty());std::sort(v.begin(),v.end());
        auto p=[&](double q){return v[std::min(v.size()-1,size_t(std::ceil(q*v.size())-1))];};
        std::cout<<name<<" samples="<<v.size()<<" p95="<<p(.95)<<"ms p99="<<p(.99)<<"ms max="<<v.back()<<"ms\n";
    };
    std::cout<<"frames="<<f.frameCount<<"\n";report("all timer",f.times);report("steady nested frame (with native rendering)",f.frameTimes);report("loopback HTTP GET",f.httpTimes);
}
