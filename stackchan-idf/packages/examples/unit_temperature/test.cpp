#include "../../../../host/targets/esp_idf/sht3x_protocol.hpp"
#include <cassert>
#include <cstring>
using namespace stackchan::unit;
struct Bus {
    bool present=true,failRead=false,wrote=false,waited=false;
    uint8_t bytes[6]{0xbe,0xef,0x92,0,0,0x81};
    bool write(unsigned address,const uint8_t* cmd,unsigned n) {assert(address==0x44&&n==2&&cmd[0]==0x24&&cmd[1]==0);wrote=true;return present;}
    bool read(unsigned address,uint8_t* out,unsigned n){assert(address==0x44&&wrote&&waited&&n==6);std::memcpy(out,bytes,n);return !failRead;}
};
int main(){
    Bus bus;sc_sht3x_sample sample{};
    auto sampleOnce=[&]{return sampleSht(bus,[&](unsigned delay){assert(delay>=16);bus.waited=true;},sample);};
    assert(sampleOnce() && sample.valid==3 && sample.temperature_centi==8552 && sample.humidity_centi==0);
    bus.bytes[5]^=1;assert(sampleOnce()&&sample.valid==1);
    bus.bytes[2]^=1;assert(sampleOnce()&&sample.valid==0);
    bus.present=false;bus.waited=false;assert(!sampleOnce()&&!bus.waited);
    bus.present=true;bus.failRead=true;assert(!sampleOnce());
}
