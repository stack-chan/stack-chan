#include <stackchan/mod.hpp>
using namespace stackchan;
static MainCanvas<1> flat;
static MainScene3D<1> scene;
static unsigned tick;
extern "C" __attribute__((export_name("stackchan_abi_version"))) int32_t stackchan_abi_version(){return 1;}
extern "C" __attribute__((export_name("stackchan_event"))) int32_t stackchan_event(uint32_t event) {
    if(event==SC_LAUNCH) tick=0;
    else if(event==SC_TIMER) ++tick;
    else return SC_INVALID;
    if(tick&1) {
        scene.scene.clear(0x001f);
        scene.scene.triangle({-1,-1,0},{1,-1,0},{0,1,0},0xf800);
        return MainScreenHandle{1}.present(scene).error();
    }
    flat.canvas.clear(1,0x07e0);
    return MainScreenHandle{1}.present(flat).error();
}
