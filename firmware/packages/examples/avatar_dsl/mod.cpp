#include "stackchan/mod.hpp"
namespace {
using namespace stackchan;
constexpr AvatarBytecode<1775> standard{"avds-default", {
#include "default_face.inc"
}};
constexpr AvatarBytecode<998> aokko{"avds-aokko", {
#include "aokko_face.inc"
}};
constexpr AvatarBytecode<1978> omega{"avds-omega", {
#include "omega_mouth.inc"
}};
unsigned index;
Status start(StackchanContext& ctx) {
    auto s=ctx.ui.registerFace(standard);
    if (s.isOk()) s=ctx.ui.registerFace(aokko);
    if (s.isOk()) s=ctx.ui.registerFace(omega);
    if (s.isOk()) s=ctx.ui.setFaceMotionEnabled(false);
    if (s.isOk()) s=ctx.face.setMouthOpen(.5f);
    if (s.isOk()) s=ctx.ui.setFace("avds-default");
    return s;
}
Status next(StackchanContext& ctx) {
    switch (++index%5) {
    case 1: return ctx.ui.setFace("avds-aokko");
    case 2: return ctx.ui.setFace("avds-omega");
    case 3: return ctx.ui.unregisterFace("avds-omega");
    case 4: return ctx.ui.registerFace(omega);
    default: return ctx.ui.setFace("avds-default");
    }
}
constexpr Mod mod{nullptr,start,next,nullptr};
}
STACKCHAN_MOD(mod)
