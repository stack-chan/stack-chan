#include "stackchan/mod_loader.hpp"
#include "stackchan_mp3.hpp"
#include "stackchan/preference_abi.h"
#include <arpa/inet.h>
#include <sys/socket.h>
#include <unistd.h>
#include <algorithm>
#include <cassert>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace {
struct Host {
    ModMp3 mp3;
    int port;
    std::vector<uint8_t> body;
    std::vector<std::string> paths;
    std::vector<sc_drawer_button> buttons;
    std::string view;
    size_t cursor{},samples{};
    bool http{},leased{},timer{},registered{};
    bool get(const std::string& url) {
        const auto base = "http://127.0.0.1:" + std::to_string(port);
        assert(url.rfind(base + "/",0)==0);
        auto path=url.substr(base.size());
        paths.push_back(path);
        int fd=socket(AF_INET,SOCK_STREAM,0);
        sockaddr_in addr{};addr.sin_family=AF_INET;addr.sin_addr.s_addr=htonl(INADDR_LOOPBACK);addr.sin_port=htons(port);
        assert(fd>=0 && !connect(fd,reinterpret_cast<sockaddr*>(&addr),sizeof(addr)));
        std::string req="GET "+path+" HTTP/1.0\r\nHost: localhost\r\nConnection: close\r\n\r\n";
        assert(send(fd,req.data(),req.size(),0)==ssize_t(req.size()));
        std::string received;char chunk[2048];ssize_t n;
        while ((n=recv(fd,chunk,sizeof(chunk),0))>0) received.append(chunk,n);
        close(fd);
        auto split=received.find("\r\n\r\n");
        assert(split!=received.npos && n==0);
        body.assign(received.begin()+split+4,received.end());cursor=0;
        return received.substr(9,3)=="200";
    }
};
int32_t call(void* state,uint32_t op,uint8_t* bytes,uint32_t size) {
    auto& h=*static_cast<Host*>(state);
    switch (op) {
    case SC_PREF_GET: return SC_UNAVAILABLE;
    case SC_NETWORK: {uint32_t connected=1;std::memcpy(bytes,&connected,4);return SC_OK;}
    case SC_MINI_APP_REGISTER: h.registered=true;return SC_OK;
    case SC_MINI_APP_SET_VIEW: {
        sc_mini_app_view v;std::memcpy(&v,bytes,sizeof(v));h.view=v.text;return SC_OK;
    }
    case SC_DRAWER_SET: h.buttons.resize(size/sizeof(sc_drawer_button));std::memcpy(h.buttons.data(),bytes,size);return SC_OK;
    case SC_EFFECT: case SC_DRAWER_OPEN: case SC_BALLOON_HIDE: case SC_BALLOON_SHOW: return SC_OK;
    case SC_SCHEDULE: h.timer=true;return SC_OK;
    case SC_AUDIO_ACQUIRE: assert(!h.leased);h.leased=true;return SC_OK;
    case SC_AUDIO_RELEASE: assert(h.leased);h.leased=false;return SC_OK;
    case SC_AUDIO_VOLUME: return SC_OK;
    case SC_HTTP_OPEN: {
        assert(!h.http);sc_http_open r;std::memcpy(&r,bytes,sizeof(r));
        r.status=h.get({reinterpret_cast<char*>(bytes+sizeof(r)),r.url_size})?200:404;
        std::memcpy(bytes,&r,sizeof(r));h.http=true;return SC_OK;
    }
    case SC_HTTP_READ: {
        assert(h.http);
        size_t n=std::min({size-sizeof(sc_http_read),size_t(193),h.body.size()-h.cursor});
        sc_http_read read{uint32_t(n)};std::memcpy(bytes,&read,sizeof(read));
        if(n) std::memcpy(bytes+sizeof(read),h.body.data()+h.cursor,n);
        h.cursor+=n;return SC_OK;
    }
    case SC_HTTP_CLOSE: h.http=false;return SC_OK;
    case SC_MP3_OPEN: return h.mp3.open();
    case SC_MP3_CLOSE: h.mp3.close();return SC_OK;
    case SC_MP3_FEED: return h.mp3.feed(bytes,size);
    case SC_MP3_PUMP: {
        sc_media_frame f;std::memcpy(&f,bytes,sizeof(f));const int16_t* pcm{};
        auto code=h.mp3.next(f,pcm);if(pcm && !f.discard){assert(h.leased);h.samples+=f.frames;}
        std::memcpy(bytes,&f,sizeof(f));return code;
    }
    default: return SC_UNAVAILABLE;
    }
}
}
int main(int argc,char** argv) {
    assert(argc==4);
    std::ifstream input(argv[1],std::ios::binary);
    std::vector<uint8_t> wasm{std::istreambuf_iterator<char>(input),{}};
    Host host{};host.port=std::stoi(argv[2]);stackchan::mod_loader::Module mod;
    assert(mod.open(wasm.data(),wasm.size(),call,&host));
    auto event=[&](uint32_t kind){if(!mod.event(kind)){fprintf(stderr,"event %u: %s\n",kind,mod.error());abort();}};
    auto tick=[&]{assert(host.timer);host.timer=false;event(SC_TIMER);};
    auto tap=[&](unsigned x,unsigned y){event(SC_MINI_APP_TOUCH_BASE+(x<<8)+y);};
    event(SC_LAUNCH);event(SC_CONTEXT_CREATED);
    if(std::string(argv[3])=="podcast") {
        assert(host.registered && host.paths.empty());
        event(SC_MINI_APP_CREATE_BASE+1);
        while(host.timer) tick();
        assert(host.paths.size()==1 && host.view.find("Episode 1")!=std::string::npos);
        tap(32,55);assert(host.view.find("Episode 4")!=std::string::npos);
        tap(270,165);assert(host.view.find("Episode 5")!=std::string::npos);
        tap(32,20);assert(host.view.find("Episode 5")!=std::string::npos);
        tap(45,94);
        while(!host.samples) tick();
        assert(host.paths.back()=="/episode5.mp3");
        tap(45,94);assert(!host.leased && !host.http);
        tap(45,94);while(!host.leased) tick();
        event(SC_MINI_APP_DISPOSE_BASE+1);
        auto first=host.samples;while(host.samples==first) tick();
        event(SC_MINI_APP_CREATE_BASE+1);
        tap(245,94);assert(!host.leased && !host.http);
    } else {
        assert(host.buttons.size()==1);
        while(!host.samples) tick();
        assert(host.paths.back()=="/groovesalad-128-mp3");
        event(SC_DRAWER_ACTION_BASE+1);assert(host.buttons.size()==9);
        event(SC_DRAWER_ACTION_BASE+11);
        auto first=host.samples;while(host.samples==first) tick();
        assert(host.paths.back()=="/dronezone-128-mp3");
        event(SC_DRAWER_ACTION_BASE+1);event(SC_DRAWER_ACTION_BASE+2);
        assert(!host.leased && !host.http);
    }
    event(SC_CLOSE);
}
