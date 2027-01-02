#pragma once
#include "acting.hpp"
#include <stackchan/face_frame_abi.h>
#include <stackchan/scene3d_v2_abi.h>

namespace standard_face {
inline float clamp(float value, float low, float high) {
    return value < low ? low : value > high ? high : value;
}
using Head = acting::face::Pose;

class Controls {
    bool manual{};
    uint32_t previous{}, start{}, lastTap{};
    bool moved{}, multi{}, pending{};
    float x0{}, y0{}, span{};
    Head held{}, anchor{};
    static float squared(float x, float y) { return x*x+y*y; }
public:
    void cancelTap(){ pending=false; }
    void select(bool automatic) { manual = !automatic; }
    Head update(const sc_face_frame& input, uint32_t now,bool grabbed) {
        const auto live = manual ? held : acting::face::sample(now);
        const auto n = grabbed ? 0 : input.contacts;
        // Gesture distances use the original 480-unit interaction plane.
        const float x = input.x*2.f, y = input.y*2.f;
        if (n && !previous) {
            start = now;
            moved = multi = false;
            x0 = x;
            y0 = y;
            anchor = live;
        }
        if (n == 2) {
            const float distance = __builtin_sqrtf(squared(x-input.x2*2.f,y-input.y2*2.f));
            const float center = (y+input.y2*2.f)*.5f;
            if (previous != 2) {
                if (manual) anchor = held;
                span = distance;
                y0 = center;
            }
            multi = manual = true;
            held = anchor;
            const float pinch = (distance-span)*(1.f/210);
            const float drag = (y0-center)*(1.f/220);
            const float delta = __builtin_fabsf(pinch)>__builtin_fabsf(drag) ? pinch : drag;
            held.zoom = clamp(anchor.zoom+delta,.55f,1.35f);
        } else if (n == 1 && !multi) {
            moved = moved || squared(x-x0,y-y0)>81;
            if (moved) {
                manual = true;
                held = anchor;
                held.yaw = clamp(anchor.yaw+(x-x0)*.006f,-1.1f,1.1f);
                held.pitch = clamp(anchor.pitch+(y-y0)*.006f,-.9f,.9f);
            }
        } else if (!n && previous) {
            if (!multi && !moved && now-start<=240) {
                if (pending && start-lastTap<=320 && squared(x0-lastX,y0-lastY)<42*42) {
                    manual = true;
                    held = {};
                    pending = false;
                } else {
                    pending = true;
                    lastTap = now;
                    lastX = x0;
                    lastY = y0;
                }
            } else pending = false;
        }
        previous = n;
        return manual ? held : live;
    }
private:
    float lastX{}, lastY{};
};

// The public track and gesture bounds keep half-angles within ±1.575 radians.
struct HalfAngle {
    float s, c;
    explicit HalfAngle(float angle) {
        const float x = angle*.5f, t = x*x;
        s = x*(1+t*(-1.f/6+t*(1.f/120+t*(-1.f/5040+t*(1.f/362880-t*(1.f/39916800))))));
        c = 1+t*(-.5f+t*(1.f/24+t*(-1.f/720+t*(1.f/40320-t*(1.f/3628800)))));
    }
};
inline void orient(sc_scene3d_node& head, Head held, const sc_face_frame& input) {
    const auto& key = input.visual;
    const HalfAngle x(held.pitch+(input.animated ? key.pitch : 0));
    const HalfAngle y(held.yaw+(input.animated ? key.yaw : 0));
    const HalfAngle z(held.roll+(input.animated ? key.roll : 0));
    // Local yaw, then pitch, then roll around the virtual cube centre.
    head.x = z.c*x.s*y.c-z.s*x.c*y.s;
    head.y = z.c*x.c*y.s+z.s*x.s*y.c;
    head.z = z.c*x.s*y.s+z.s*x.c*y.c;
    head.w = z.c*x.c*y.c-z.s*x.s*y.s;
}
}
