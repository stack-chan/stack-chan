#include <stackchan/mod.hpp>
using namespace stackchan;

static MainScene3D<64> frame;
static unsigned tick;
static constexpr float wave[]{0,.383f,.707f,.924f,1,.924f,.707f,.383f,0,-.383f,-.707f,-.924f,-1,-.924f,-.707f,-.383f};

static void box(sc_point center,sc_point half,uint16_t front,uint16_t side,uint16_t top) {
    const float x=center.x, y=center.y, z=center.z, a=half.x,b=half.y,c=half.z;
    const sc_point p[]{
        {x-a,y-b,z-c},{x+a,y-b,z-c},{x+a,y+b,z-c},{x-a,y+b,z-c},
        {x-a,y-b,z+c},{x+a,y-b,z+c},{x+a,y+b,z+c},{x-a,y+b,z+c}
    };
    constexpr uint16_t frontFaces[]{0,1,2,0,2,3,4,7,6,4,6,5};
    frame.scene.mesh(p,frontFaces,front);
    frame.scene.quad(p[0],p[4],p[5],p[1],side);
    frame.scene.quad(p[1],p[5],p[6],p[2],side);
    frame.scene.quad(p[2],p[6],p[7],p[3],top);
    frame.scene.quad(p[3],p[7],p[4],p[0],side);
}
static void pudding() {
    const float x=1.1f*wave[(tick>>2)&15], z=1.1f*wave[((tick>>2)+4)&15];
    const sc_point center{x,0.7f,z};
    for(unsigned i=0;i<8;++i) {
        const unsigned a=i*2,b=((i+1)&7)*2;
        const sc_point p{x+.6f*wave[a],.1f,z+.6f*wave[(a+4)&15]};
        const sc_point q{x+.6f*wave[b],.1f,z+.6f*wave[(b+4)&15]};
        const sc_point r{x+.45f*wave[b],.7f,z+.45f*wave[(b+4)&15]};
        const sc_point s{x+.45f*wave[a],.7f,z+.45f*wave[(a+4)&15]};
        frame.scene.quad(p,q,r,s,i&1?0xfe40:0xe420);
        frame.scene.triangle(center,s,r,0x9920);
    }
    box({0,.05f,0},{.12f,.05f,.12f},0x39e7,0x39e7,0xffff);
    frame.scene.quad({-2,0,-2},{2,0,-2},{2,0,2},{-2,0,2},0x528a);
}
static void elevator() {
    const float y=.25f*wave[(tick>>1)&15];
    box({-1,0,0},{.12f,1.4f,.75f},0x8410,0x39e7,0xbdf7);
    box({1,0,0},{.12f,1.4f,.75f},0x8410,0x39e7,0xbdf7);
    box({0,-1.35f,0},{1,.1f,.75f},0x8410,0x39e7,0xbdf7);
    box({0,y,-.15f},{.65f,.65f,.4f},0x9535,0x52aa,0xc638);
    box({0,y,.35f},{.23f,.3f,.12f},0xfe85,0xa303,0xff8d);
}
static void chair() {
    const float lean=.3f*wave[(tick>>1)&15];
    box({0,-.2f,0},{.7f,.12f,.65f},0xfd20,0xa300,0xff4c);
    box({0,.45f,-.5f+lean},{.7f,.2f,.12f},0xfd20,0xa300,0xff4c);
    box({-.58f,-.7f,0},{.1f,.36f,.5f},0x6b4d,0x4208,0xbdf7);
    box({.58f,-.7f,0},{.1f,.36f,.5f},0x6b4d,0x4208,0xbdf7);
    box({0,-1.15f,0},{1.4f,.07f,1.15f},0x528a,0x39e7,0x630c);
}
extern "C" __attribute__((export_name("stackchan_abi_version"))) int32_t stackchan_abi_version(){return 1;}
extern "C" __attribute__((export_name("stackchan_event"))) int32_t stackchan_event(uint32_t event){
    if(event==SC_LAUNCH)tick=0;
    else if(event==SC_TIMER)++tick;
    else return SC_INVALID;
    frame.scene.clear(0x18c4);
    frame.scene.camera({2.6f+wave[(tick>>3)&15],2.4f,5.2f},{0,0,0});
#if TV_CHANNEL==0
    pudding();
#elif TV_CHANNEL==1
    elevator();
#else
    chair();
#endif
    return MainScreenHandle{1}.present(frame).error();
}
