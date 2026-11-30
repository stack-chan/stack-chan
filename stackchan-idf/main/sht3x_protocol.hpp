#pragma once
#include "../sdk/include/stackchan/units_abi.h"
namespace stackchan::unit {
inline bool shtChecksum(const uint8_t* p) {
    uint8_t crc=0xff;
    for(int i=0;i<2;++i) {
        crc^=p[i];
        for(int bit=0;bit<8;++bit) crc=(crc&0x80) ? uint8_t((crc<<1)^0x31) : uint8_t(crc<<1);
    }
    return crc==p[2];
}
inline sc_sht3x_sample decodeSht(const uint8_t (&bytes)[6]) {
    sc_sht3x_sample sample{};
    if(shtChecksum(bytes)) {
        sample.valid|=1;
        sample.temperature_centi=(int32_t(bytes[0]*256+bytes[1])*17500+32767)/65535-4500;
    }
    if(shtChecksum(bytes+3)) {
        sample.valid|=2;
        sample.humidity_centi=(int32_t(bytes[3]*256+bytes[4])*10000+32767)/65535;
    }
    return sample;
}
template<class Bus,class Delay> bool sampleSht(Bus& io,Delay delay,sc_sht3x_sample& out) {
    const uint8_t command[]{0x24,0x00};
    if(!io.write(0x44,command,sizeof(command))) return false;
    delay(20);
    uint8_t bytes[6]{};
    if(!io.read(0x44,bytes,sizeof(bytes))) return false;
    out=decodeSht(bytes);return true;
}
}
