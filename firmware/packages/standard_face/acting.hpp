#pragma once
#include <stdint.h>

// Freestanding math for the guest. The native renderer remains an independent oracle.
namespace acting {
template<class T> constexpr T min(T a,T b){return a<b?a:b;}
template<class T> constexpr T max(T a,T b){return a>b?a:b;}
template<class T> constexpr T clamp(T v,T a,T b){return min(max(v,a),b);}
inline float sinf(float x) {
    x -= int(x*.15915494309f+(x<0?-.5f:.5f))*6.283185307f;
    x = clamp(x,-3.14159265f,3.14159265f);
    if(x>1.57079633f) x=3.14159265f-x;
    if(x< -1.57079633f) x=-3.14159265f-x;
    float t=x*x;
    return x*(1+t*(-1.f/6+t*(1.f/120+t*(-1.f/5040+t*(1.f/362880-t*(1.f/39916800))))));
}
inline float cosf(float x){return sinf(x+1.57079633f);}
inline float fabsf(float x){return __builtin_fabsf(x);}
namespace face {
struct Pose {
    float left = 1, right = 1, mouth = 0;
    float x = 0, y = 0, z = 0, yaw = 0, pitch = 0, roll = 0;
    float zoom = 1;
    int brow = 0;
    float strength = 0, smile = 0;
    float gazeX[2]{}, gazeY[2]{};
};


inline Pose sample(unsigned ms) {
    Pose p;
    int t=ms%12000;
    if(t>=4000) {
        float a=(t-4000)*.00078539816f;
        float s=sinf(a), twice=sinf(2*a), third=sinf(3*a);
        p.yaw=.78f*s;
        p.pitch=.68f*twice;
        p.roll=.12f*third;
        p.x=5*s;
        p.y=-5*s;
        p.z=18*twice;
        p.zoom+=.12f*third;
    }
    return p;
}
}

namespace ui {
enum Gesture : uint8_t {
    Clap,
    Think,
    Janken,
    Free,
    None,
    Demo,
    Frown,
    Angry,
    Worried,
    Cry,
    Love,
    Sleep,
    Mic,
    Book,
    Guitar,
    Mug,
    Bongo,
    DJ,
    Keys,
    Lever,
    Wheel,
    Camera,
    Whisk,
    Paint,
    Water,
    Loupe,
    Reset
};
}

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

    bool cycling = false;
    bool wideFace = false;
    static constexpr uint32_t period = 2400;
    void expression(face::Pose& p, uint32_t elapsed) const {
        float a = (elapsed % period) * 6.2831853f * (1.f / period);
        float lift = .5f - .5f * cosf(a);
        float enter = min(1.f, elapsed * (1.f/180));
        auto rise = [](float t) { return clamp(t, 0.f, 1.f); };
        auto focus = [&](float amount) {
            p.brow = 1;
            p.strength = amount * enter;
        };
        float joy = 0, voice = 0;
        switch (gesture) {
        case Clap:
            joy = 1;
            voice = .34f * max(0.f, cosf((int(elapsed % 410) - 190) * .015325f));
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
            pose.strength = min(1.f, elapsed * (1.f/180));
        }
        if (gesture >= Frown)
            pose.mouth *= .24f;
        expression(pose, elapsed);
    }
};
} // namespace ui
}
