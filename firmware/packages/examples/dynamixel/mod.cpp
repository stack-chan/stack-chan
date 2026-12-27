#include "stackchan/dynamixel.hpp"

namespace {
using namespace stackchan;
using servos::Dynamixel;
constexpr Dynamixel pan{1}, tilt{2};
bool lit{};

Status check(StackchanContext& ctx) {
    if (pan.readPresentPosition().isErr() || tilt.readPresentPosition().isErr())
        return ctx.ui.showBalloon("Dynamixel ID 1・2 の位置を取得できません");
    auto status = pan.setLED(!lit);
    if (status.isErr())
        return status;
    status = tilt.setLED(!lit);
    if (status.isErr()) {
        pan.setLED(lit);
        return status;
    }
    lit = !lit;
    return ctx.ui.showBalloon(lit ? Text{"位置取得 OK / LED ON"} : Text{"位置取得 OK / LED OFF"});
}
Status setup(StackchanContext& ctx) {
    return ctx.ui.showBalloon("タップで位置取得・LED切替");
}
Status close(StackchanContext&) {
    if (!lit)
        return Status::ok({});
    auto first = pan.setLED(false);
    auto second = tilt.setLED(false);
    return first.isErr() ? first : second;
}
constexpr Mod mod{nullptr, setup, check, close};
} // namespace
STACKCHAN_MOD(mod)
