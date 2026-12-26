#include "stackchan/scene.hpp"

namespace {
using namespace stackchan;
Status play(StackchanContext&) {
    sc_animation animation{};
    animation.plan = {1600, 1, {{0, 1}}};
    animation.count = 3;
    animation.hands_mask = 1;
    auto& start = animation.keys[0];
    start.scale = 1;
    start.hands[0].x = 70;
    start.hands[0].y = 240;
    auto& wave = animation.keys[1];
    wave = start;
    wave.ms = 800;
    wave.roll = .12f;
    wave.yaw = -.18f;
    wave.scale = 1.08f;
    wave.hands[0].y = 132;
    wave.hands[0].roll = .45f;
    wave.hands[0].curl[3] = .6f;
    animation.keys[2] = start;
    animation.keys[2].ms = 1600;
    return scene::animate(animation);
}
Status close(StackchanContext&) {
    return scene::stop();
}
constexpr Mod mod{nullptr, play, play, close};
} // namespace
STACKCHAN_MOD(mod)
