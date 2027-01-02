#include <stackchan/mod.hpp>
using namespace stackchan;
static MainCanvas<64> frame;
static unsigned tick;
static void box(unsigned x,unsigned y,unsigned w,unsigned h,uint16_t c){
    frame.canvas.rect(x,y,w,h,c);
}
static void rect(unsigned x,unsigned y,unsigned w,unsigned h,uint16_t front,uint16_t side,uint16_t top) {
    box(x+w,y-4,4,h,side);
    box(x,y,w,h,front);
    box(x+4,y-4,w-4,4,top);
}
static void pudding(){
    constexpr unsigned orbitX[]{160,180,198,211,215,211,198,180,160,140,122,109,105,109,122,140};
    constexpr unsigned orbitY[]{103,105,112,122,134,146,156,163,165,163,156,146,134,122,112,105};
    const unsigned i=(tick>>1)&15;
    box(0,145,320,4,0x8c51);
    // Orbit has a visible empty center.
    for(unsigned n=0;n<16;++n)box(orbitX[n]-2,orbitY[n]-2,4,3,0x73ad);
    box(orbitX[i]-24,orbitY[i]+8,48,6,0x39e7);
    rect(orbitX[i]-19,orbitY[i]-19,38,28,0xfe40,0xe420,0xff4c);
    box(orbitX[i]-18,orbitY[i]-18,36,7,0x9a80);
    box(152,126,16,16,0x2989);
    frame.canvas.label(4,6,"PUDDING ORBIT",0xffff);
}
static void elevator(){
    unsigned step=(tick>>1)&31; unsigned offset=step<=16?step:32-step;
    rect(66,28,188,152,0x8410,0x39e7,0xbdf7);
    box(75,37,170,136,0x1024);
    rect(85,47+offset,150,94,0x9535,0x52aa,0xc638);
    box(95,57+offset,130,74,0x2126);
    rect(113,66+offset,94,53,0x7992,0x38aa,0xbdf7);
    box(119,72+offset,82,42,0x2124);
    rect(142,82+offset,36,24,0xfe85,0xa303,0xff8d);
    box(156,86+offset,8,15,0x2124);
    frame.canvas.label(4,6,"ELEVATOR IN ELEVATOR",0xffff);
}
static void chair(){
    unsigned s=(tick>>1)&31;unsigned bend=s<=16?s:32-s;
    box(0,145,320,4,0x8408);
    box(103,142,114,7,0x39e7);
    rect(112,95,78,14,0xc58a,0x7b23,0xeed5);
    box(116,109,8,37,0x82e3);box(176,109,8,37,0x82e3);
    for(unsigned i=0;i<6;++i)box(115+i*bend/3,34+i*10,9,14,0xbd0a);
    rect(106+bend*2,37,59,20,0xd66c,0x8b43,0xef54);
    box(202,125,13,20,0x39e7);box(197,119,23,8,0x9cd3);
    frame.canvas.label(4,6,"CHAIR BOWS TO CHAIR",0xffff);
}
extern "C" __attribute__((export_name("stackchan_abi_version"))) int32_t stackchan_abi_version(){return 1;}
extern "C" __attribute__((export_name("stackchan_event"))) int32_t stackchan_event(uint32_t event){
    if(event==SC_LAUNCH)tick=0;
    else if(event==SC_TIMER)++tick;
    else return SC_INVALID;
    frame.canvas.clear(1,0x18c4);
#if TV_CHANNEL==0
    pudding();
#elif TV_CHANNEL==1
    elevator();
#else
    chair();
#endif
    return MainScreenHandle{1}.present(frame).error();
}
