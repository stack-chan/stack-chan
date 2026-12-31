#include <stackchan/mod.hpp>
#include <stackchan/child_abi.h>
using namespace stackchan;
static MainCanvas<1> frame;
extern "C" __attribute__((export_name("stackchan_abi_version"))) int32_t stackchan_abi_version(){return 1;}
extern "C" __attribute__((export_name("stackchan_event"))) int32_t stackchan_event(uint32_t){
#if BAD==0
    stackchan_call(SC_HTTP_OPEN,nullptr,0);
#elif BAD==1
    stackchan_call(SC_CAMERA_CAPTURE,nullptr,0);
#elif BAD==2
    stackchan_call(SC_TORQUE,nullptr,0);
#elif BAD==3
    stackchan_call(SC_CHILD_OPEN,nullptr,0);
#elif BAD==4
    stackchan_call(SC_MAIN_CANVAS,reinterpret_cast<void*>(0xffffffffu),100);
#elif BAD==5
    while(true){__asm__ volatile("");}
#elif BAD==6
    frame.canvas.clear(1,0xffff);MainScreenHandle{1}.present(frame);
#elif BAD==7
    frame.canvas.clear(1,0xffff);frame.canvas.rect(319,195,3,3,0);MainScreenHandle{1}.present(frame);return 0;
#elif BAD==8
    frame.canvas.clear(1,0xffff);MainScreenHandle{777}.present(frame);return 0;
#endif
    frame.canvas.clear(1,0xffff);
    MainScreenHandle{1}.present(frame);
    return 0;
}
