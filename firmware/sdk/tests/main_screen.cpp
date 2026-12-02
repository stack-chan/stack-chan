#include "stackchan/mod.hpp"
#include <cassert>
#include <cstring>
using namespace stackchan;
uint32_t mounted, serial;
extern "C" int32_t stackchan_call(uint32_t op,void* bytes,uint32_t size) {
    if (op==SC_MAIN_OPEN) {
        mounted=++serial;
        static_cast<sc_mini_app_view*>(bytes)->handle=mounted;
    } else if (op==SC_MAIN_CURRENT) std::memcpy(bytes,&mounted,4);
    else if (op==SC_MAIN_CLOSE) {
        if (*static_cast<uint32_t*>(bytes)==mounted) mounted=0;
    } else if (op==SC_MAIN_SHOW_FACE || op==SC_MINI_APP_LAUNCHER) mounted=0;
    else return SC_INVALID;
    return SC_OK;
}
UI ui;
unsigned hidden,closed,closedB;
MainScreenHandle follow;
void openFollow(void*) {
    ++closed;
    auto result=ui.setMain({"follow"});
    assert(result.isOk());
    follow=result.value();
}
void dismissOld(void*) { ++closedB; assert(ui.showFace().isOk()); }
int main() {
    MainScreen first{"A",nullptr,nullptr,[](void*) { ++hidden; },openFollow,nullptr};
    auto a=ui.setMain(first).value();
    auto b=ui.setMain({"B",nullptr,nullptr,nullptr,dismissOld,nullptr}).value();
    assert(hidden==1 && closed==1 && closedB==1 && mounted==follow.session);
    a.close(); b.close();
    assert(mounted==follow.session);
    follow.close(); follow.close();
    assert(mounted==0);
    a=ui.setMain({"A",nullptr,nullptr,nullptr,dismissOld,nullptr}).value();
    auto next=ui.setMain({"successor"}).value();
    assert(mounted==next.session && closedB==2);
    auto closedDuringShow=ui.setMain({"self",nullptr,[](void*,MainScreenHandle h){h.close();}}).value();
    assert(!mounted && closedDuringShow.session);
    next=ui.setMain({"last",nullptr,nullptr,nullptr,dismissOld,nullptr}).value();
    ui.miniApps.openLauncher();
    assert(!mounted && closedB==3);
    ui.setMain({"shutdown",nullptr,nullptr,nullptr,dismissOld,nullptr});
    dispatch({},SC_CLOSE);
    assert(!mounted && closedB==4 && ui.setMain({}).isErr());
}
