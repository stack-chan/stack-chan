#pragma once
#include "controls.hpp"
#include "gestures.hpp"
namespace ui {
constexpr bool singleHand(Gesture g) {
    return g == Mic || g == Mug || g == Loupe;
}
constexpr bool usesHand(Gesture g, int side) {
    if (g == Water)
        return !side;
    return side || !singleHand(g);
}
struct GestureState {
    face::Controls controls;
    bool cycling = false;
    bool wideFace = false;
    static constexpr uint32_t period = 2400;
    void expression(face::Pose& p, uint32_t elapsed) const {
        float a = (elapsed % period) * 6.2831853f / period;
        float lift = .5f - .5f * cosf(a);
        float enter = std::min(1.f, elapsed / 180.f);
        auto rise = [](float t) { return std::clamp(t, 0.f, 1.f); };
        auto focus = [&](float amount) {
            p.brow = 1;
            p.strength = amount * enter;
        };
        float joy = 0, voice = 0;
        switch (gesture) {
        case Clap:
            joy = 1;
            voice = .34f * std::max(0.f, cosf((int(elapsed % 410) - 190) * .015325f));
            break;
        case Think:
            focus(.65f + .24f * cosf(a));
            break;
        case Janken:
            joy = rise((elapsed % 2980) / 300.f);
            voice = .26f * joy;
            break;
        case Free:
        case Love:
            joy = 1;
            break;
        case Mic:
            joy = 1;
            voice = .14f + .55f * fabsf(sinf(3 * a));
            break;
        case Book:
            focus(.38f + .46f * lift);
            break;
        case Guitar:
        case Bongo:
        case DJ:
        case Keys:
            joy = 1;
            voice = (gesture == Bongo ? .3f : .2f) * (.5f + .5f * cosf((gesture == Guitar ? 4 : 8) * a));
            break;
        case Mug:
            joy = rise((int(elapsed % period) - 920) / 370.f);
            break;
        case Lever:
            focus(.45f + .5f * fabsf(sinf(a)));
            break;
        case Wheel:
            focus(.7f * fabsf(sinf(a)));
            joy = 1 - fabsf(sinf(a));
            break;
        case Camera:
            joy = 1;
            p.left *= 1 - rise((1.1f - fabsf(a - 3.141593f)) / .55f);
            break;
        case Whisk:
            joy = .8f + .2f * cosf(3 * a);
            break;
        case Paint:
        case Water:
            joy = rise((lift - .15f) * 2);
            focus(.55f * (1 - joy));
            break;
        case Loupe:
            focus(.78f);
            p.left *= 1 - .6f * lift;
            break;
        default:
            return;
        }
        p.smile = joy * enter;
        p.mouth = voice * enter;
    }
    void advance(uint32_t now) {
        if (!cycling)
            return;
        uint32_t steps = (now - gestureStart) / period;
        if (!steps)
            return;
        gesture = Gesture(Frown + (gesture - Frown + steps) % (Reset - Frown));
        gestureStart += steps * period;
    }
    Gesture gesture = Demo;
    uint32_t gestureStart = 0;
    uint32_t lastFrame = 0;
    void applyExpression(face::Pose& pose, uint32_t elapsed) const {
        if (gesture == Sleep)
            pose.left = pose.right = .24f;
        if (gesture >= Frown && gesture <= Worried) {
            pose.brow = gesture - Frown + 1;
            pose.strength = std::min(1.f, elapsed / 180.f);
        }
        if (gesture >= Frown)
            pose.mouth *= .24f;
        expression(pose, elapsed);
    }
};
} // namespace ui
