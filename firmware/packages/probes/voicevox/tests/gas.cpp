#include "stackchan/mod_loader.hpp"
#include "stackchan/mod_abi.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace {
struct Host {
    unsigned request{}, cursor{}, samples{}, cycle{};
    std::vector<uint8_t> query{'{','}'}, wave;
    bool leased{}, timer{};
};
constexpr unsigned frames = 120013;
void put32(std::vector<uint8_t>& out, uint32_t value) {
    for (unsigned b=0;b<4;++b) out.push_back(uint8_t(value>>(8*b)));
}
int32_t call(void* context, uint32_t op, uint8_t* data, uint32_t size) {
    auto& host = *static_cast<Host*>(context);

    if (op == SC_HTTP_OPEN) {
        sc_http_open header;
        std::memcpy(&header,data,sizeof(header));
        header.status = 200;
        std::memcpy(data,&header,sizeof(header));
        ++host.request;
        host.cycle = host.cursor = 0;
        return SC_OK;
    }
    if (op == SC_HTTP_READ) {
        const auto& payload = host.request == 1 ? host.query : host.wave;
        const unsigned fragments[] = {9, 1331, 2048, 113};
        sc_http_read header{std::min<uint32_t>(fragments[host.cycle++ % 4],
            std::min<uint32_t>(size - sizeof(sc_http_read), payload.size() - host.cursor))};
        std::memcpy(data,&header,sizeof(header));
        if (header.count) std::memcpy(data+sizeof(header),payload.data()+host.cursor,header.count);
        host.cursor += header.count;
        return SC_OK;
    }
    if (op == SC_EMOTION) return SC_OK;
    if (op == SC_SCHEDULE) { host.timer = true; return SC_OK; }
    if (op == SC_HTTP_CLOSE) return SC_OK;
    if (op == SC_AUDIO_ACQUIRE) { assert(!host.leased); host.leased = true; return SC_OK; }
    if (op == SC_AUDIO_RELEASE) { assert(host.leased); host.leased = false; return SC_OK; }
    if (op == SC_AUDIO_WRITE) {
        assert(host.leased && size > 4 && size <= 2052);
        host.samples += (size-4)/2;
        return SC_OK;
    }
    return SC_UNAVAILABLE;
}
}

int main(int argc,char**argv) {
    assert(argc==2);
    std::ifstream file(argv[1],std::ios::binary);
    std::vector<uint8_t> wasm{std::istreambuf_iterator<char>(file),{}};
    Host h;
    h.query.assign(12000, ' ');
    h.query.front() = '{';
    h.query.back() = '}';
    h.wave = {'R','I','F','F'};
    put32(h.wave, 36 + frames*2);
    const uint8_t riff[]={'W','A','V','E','f','m','t',' ',16,0,0,0,1,0,1,0};
    h.wave.insert(h.wave.end(),std::begin(riff),std::end(riff));
    put32(h.wave,24000); put32(h.wave,48000);
    const uint8_t data[]={2,0,16,0,'d','a','t','a'};
    h.wave.insert(h.wave.end(),std::begin(data),std::end(data));
    put32(h.wave,frames*2); h.wave.resize(h.wave.size()+frames*2);
    stackchan::mod_loader::Module mod;
    assert(mod.open(wasm.data(),wasm.size(),call,&h));
    assert(mod.event(SC_LAUNCH) && mod.event(SC_CONTEXT_CREATED));
    if (!mod.event(SC_TOUCH_ENDED)) {
        std::fprintf(stderr,"%s at %u samples, POST %u, cursor %u\n",mod.error(),h.samples,h.request,h.cursor);
        return 1;
    }
    while (h.timer) {
        h.timer = false;
        if (!mod.event(SC_TIMER)) { std::fprintf(stderr,"%s at %u samples\n",mod.error(),h.samples); return 1; }
    }
    assert(mod.event(SC_CLOSE) && h.samples==frames && !h.leased);
}


