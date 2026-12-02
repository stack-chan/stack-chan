#include "stackchan/mod.hpp"
namespace {
using namespace stackchan;
constexpr auto slime =
#include "slime.inc"
;
unsigned index;
Status start(StackchanContext& ctx) {
    auto result=ctx.ui.registerFace(slime);
    if (result.isOk()) result=ctx.ui.setFaceMotionEnabled(false);
    if (result.isOk()) result=ctx.ui.setFace("image-avatar-lite-slime");
    return result;
}
Status next(StackchanContext& ctx) {
    ++index;
    auto result=ctx.face.setEmotion(index%3==1 ? Emotion::sad : index%3==2 ? Emotion::angry : Emotion::neutral);
    if (result.isOk()) result=ctx.face.setMouthOpen(index%3==1 ? 1 : 0);
    if (result.isOk()) result=ctx.face.setEyeOpen(Eye::left,index%3==2 ? 0 : 1);
    return result;
}
constexpr Mod mod{nullptr,start,next,nullptr};
}
STACKCHAN_MOD(mod)
