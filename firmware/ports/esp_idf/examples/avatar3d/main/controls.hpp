#pragma once
#include "face.hpp"

namespace face {
struct Controls {
    int previous = 0;
    bool manual = false, moved = false, multi = false, pending = false;
    uint32_t start = 0, lastTap = 0;
    float x0 = 0, y0 = 0, lastX = 0, lastY = 0, span = 0;
    Pose held, anchor;

    Pose update(uint32_t now, int n, float x = 0, float y = 0, float x2 = 0, float y2 = 0) {
        int t = now % 12000;
        Pose live = sample(t);
        if (n && !previous) {
            start = now;
            moved = multi = false;
            x0 = x;
            y0 = y;
            anchor = manual ? held : live;
            anchor.y = manual ? held.y : live.y - breath(t);
        }
        if (n == 2) {
            float distance = hypotf(x - x2, y - y2);
            float center = (y + y2) / 2;
            if (previous != 2) {
                if (manual)
                    anchor = held;
                span = distance;
                y0 = center;
            }
            multi = manual = true;
            held = anchor;
            float pinch = (distance - span) / 210;
            float drag = (y0 - center) / 220;
            float delta = fabsf(pinch) > fabsf(drag) ? pinch : drag;
            held.zoom = std::clamp(anchor.zoom + delta, .55f, 1.35f);
        } else if (n == 1 && !multi) {
            moved = moved || hypotf(x - x0, y - y0) > 9;
            if (moved) {
                manual = true;
                held = anchor;
                held.yaw = std::clamp(anchor.yaw + (x - x0) * .006f, -1.1f, 1.1f);
                held.pitch = std::clamp(anchor.pitch + (y - y0) * .006f, -.9f, .9f);
            }
        } else if (!n && previous) {
            if (!multi && !moved && now - start <= 240) {
                if (pending && start - lastTap <= 320 && hypotf(x0 - lastX, y0 - lastY) < 42) {
                    manual = true;
                    held = {};
                    pending = false;
                } else {
                    pending = true;
                    lastTap = now;
                    lastX = x0;
                    lastY = y0;
                }
            } else
                pending = false;
        }
        previous = n;
        if (!manual)
            return live;
        Pose result = held;
        result.y += breath(t);
        result.left = live.left;
        result.right = live.right;
        result.mouth = live.mouth;
        return result;
    }
};
} // namespace face
