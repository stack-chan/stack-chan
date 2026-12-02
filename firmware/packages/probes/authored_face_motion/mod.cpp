#include "stackchan/mod.hpp"
namespace {
using namespace stackchan;
uint32_t timeMs;
bool enabled=true;
void glance(uint32_t tick, sc_face_motion_pose& pose) {
    timeMs=(timeMs+tick)%1200;
    float t=timeMs<600 ? timeMs/600.f : (1200-timeMs)/600.f;
    pose.left_x=pose.right_x=2*t-1;
    pose.breath=t;
}
void wink(uint32_t,sc_face_motion_pose& pose) {
    pose.left_open=pose.left_x>0 ? .125f : 1.f;
    pose.mouth=pose.breath;
}
constexpr FaceMotion motions[]{glance,wink};
Status start(StackchanContext& ctx) {
    auto result=ctx.ui.setFace("image");
    if (result.isOk()) result=ctx.ui.setFaceMotions(motions);
    return result;
}
Status toggle(StackchanContext& ctx) {
    enabled=!enabled;
    return ctx.ui.setFaceMotionEnabled(enabled);
}
constexpr Mod mod{nullptr,start,toggle,nullptr};
}
STACKCHAN_MOD(mod)
