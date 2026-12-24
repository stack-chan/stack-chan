#pragma once
#include "scene.hpp"

namespace hands {
constexpr int size = 136;
struct Placement {
    int x = 0, y = 0;
    bool visible = false;
    float yaw = 0, pitch = 0, roll = 0;
    int from = 3, to = 3;
    float mix = 0;
    face::Rect rect() const { return {x, y, x + size, y + size}; }
};

inline float ease(float t) {
    t = std::clamp(t, 0.f, 1.f);
    return t * t * (3 - 2 * t);
}

// Coordinates refer to the centre of each hand. Durations come from hands.ts.
inline Placement sample(ui::Gesture gesture, uint32_t elapsed, int side, bool wideFace = false) {
    Placement p;
    if (gesture >= ui::Frown && gesture < ui::Mic)
        return p;

    if (!ui::usesHand(gesture, side))
        return p;
    if (gesture == ui::None || (gesture == ui::Think && !side))
        return p;
    p.visible = true;
    const int sign = side ? 1 : -1;
    float x = 240 + sign * 149, y = 401;
    if (gesture >= ui::Mic) {
        scene::Rig rig(elapsed, wideFace);
        auto wrist = rig.wrist(gesture, side);
        x = wrist.x;
        y = wrist.y;
        p.yaw = 2.83f;
        p.from = p.to = 0;
        if (gesture == ui::Book) {
            p.roll = side ? 1.24f : rig.pageRoll();
            if (!side)
                p.yaw = rig.pageYaw;
            p.from = p.to = side ? 4 : 7;
        } else if (gesture == ui::Keys) {
            p.roll = rig.keyRoll;
            p.yaw = scene::pi;
            p.from = p.to = 6;

        } else if (gesture == ui::DJ) {
            p.roll = side ? 2.82f : scene::pi - .25f * rig.scratch;
            if (side)
                p.yaw = scene::pi;
            p.from = p.to = side ? 6 : 4;
        } else if (gesture == ui::Lever)
            p.roll = scene::pi * .5f + sign * rig.shaftTilt(side);
        else if (gesture == ui::Bongo) {
            p.roll = scene::pi - .23f;
            p.pitch = .4f + .38f * rig.beat(side);
            p.from = p.to = 4;
        } else if (gesture == ui::Guitar) {
            p.roll = side ? atan2f(71.f, 228.f) : 1.76f + .35f * sinf(rig.phase * 4);
            if (!side)
                p.from = p.to = 7;
        } else if (gesture == ui::Wheel)
            p.roll = 1.57f - sign * rig.steer();
        else if (gesture == ui::Camera) {
            p.roll = side ? 1.48f : 1.24f;
            if (!side) {
                p.yaw = scene::pi;
                p.from = p.to = 6;
            }
        } else if (gesture == ui::Mic)
            p.roll = scene::pi * .5f + rig.micTilt();
        else if (gesture == ui::Mug) {
            p.roll = 1.35f + .17f * rig.sip();
            p.yaw = 2.82f - .58f * rig.sip();
            p.pitch = -.45f * rig.sip();
        } else if (gesture == ui::Whisk)
            p.roll = side ? atan2f(68.f, 55.f) : 1.18f;
        else if (gesture == ui::Paint) {
            p.roll = side ? atan2f(.819f, .574f) : 1.4f;
            if (!side)
                p.from = p.to = 4;
        } else if (gesture == ui::Water)
            p.roll = scene::pi * .5f - .4f * rig.lift();
        else if (gesture == ui::Loupe)
            p.roll = scene::pi * .5f + atan2f(48.f, 69.f);
        else
            p.roll = 1.36f;
    } else if (gesture == ui::Clap) {
        int t = elapsed % 410;
        float closed = t < 150 ? 1 - ease(t / 150.f) : ease((t - 240) / 120.f);
        x = 240 + sign * (66 - 41 * closed);
        y = 376 - 5 * closed;
        p.roll = -.785398f * (1 - closed);
        p.yaw = -1.24f - .33f * closed;
        p.pitch = .1f * (1 - closed);
        p.from = p.to = 4;
    } else if (gesture == ui::Think) {
        int t = elapsed % 2780;
        float down = t < 620 ? 1 - ease(t / 620.f) : ease((t - 1340) / 620.f);
        x = 299 - 6 * down;
        y = 339 + 6 * down;
        p.from = p.to = 5;
        // Rotate the whole hand so its longitudinal axis points left.
        p.roll = 1.57079633f;
        p.yaw = 3.14159265f - .32f + .24f * down;
        p.pitch = .14f;
    } else if (gesture == ui::Janken) {
        int t = elapsed % 2980;
        int i = t < 900 ? 0 : (t < 1940 ? 1 : 2);
        constexpr int order[] = {3, 0, 2, 3};
        constexpr int start[] = {0, 900, 1940};
        constexpr float heights[] = {141, 150, 142, 141};
        p.from = order[i];
        p.to = order[i + 1];
        p.mix = ease((t - start[i]) / (i ? 420.f : 380.f));
        float swing = 4 * p.mix * (1 - p.mix);
        x = 240 + sign * (168 - 9 * swing);
        y = 60 + 1.5f * (heights[i] + (heights[i + 1] - heights[i]) * p.mix) - 10 * swing;
        p.roll = .7f - .15f * swing;
        p.yaw = -.2f - .32f * swing;
        p.pitch = .25f * swing;
    } else if (gesture == ui::Demo) {
        int phase = (elapsed + side * 420) % 12000;
        float t = phase * .000523598776f;
        p.yaw = .96f * sinf(t * 2);
        p.pitch = .4f * sinf(t * 3);
        p.roll = .38f * sinf(t * 5);
        y = 406 + 6 * sinf(t * 4);
        constexpr int keys[] = {3, 0, 1, 2, 3, 0, 3};
        p.from = keys[phase / 2000];
        p.to = keys[phase / 2000 + 1];
        p.mix = (int(phase % 2000) - 380) / 930.f;
    } else {
        p.roll = .21f;
        p.yaw = -.22f;
    }
    p.x = int(roundf(x)) - size / 2;
    p.y = int(roundf(y)) - size / 2;
    return p;
}

struct Motion {
    Placement current[2]{};
    int dx[2]{}, dy[2]{}, front = 1, drag = -1, grabX = 0, grabY = 0;
    uint32_t start = 0;
    Placement source[2]{};
    ui::Gesture active = ui::Demo;
    bool handle(ui::MenuState& menu, int count, int x, int y) {
        if (menu.gesture >= ui::Mic)
            return false;
        if (drag < 0 && count == 1 && menu.panel == ui::Hidden && menu.capture == ui::Idle && x < 452 &&
            y >= 28) {
            for (int i : {front, 1 - front}) {
                auto& p = current[i];
                int u = x - p.x - 68, v = y - p.y - 68;
                if (p.visible && u * u + v * v < 52 * 52) {
                    drag = front = i;
                    grabX = x - p.x;
                    grabY = y - p.y;
                    menu.controls.pending = false;
                    break;
                }
            }
        }
        if (drag < 0)
            return false;
        if (count != 1) {
            drag = -1;
            return false;
        }
        auto base = sample(active, start, drag);
        dx[drag] = std::clamp(x - grabX, 0, 480 - size) - base.x;
        dy[drag] = std::clamp(y - grabY, 0, 480 - size) - base.y;
        return true;
    }
    uint32_t lastSelection = 0;
    void update(const ui::MenuState& menu, uint32_t now, int count = 2) {
        if (lastSelection != menu.gestureStart || menu.gesture != active) {
            source[0] = current[0];
            source[1] = current[1];
            lastSelection = menu.gestureStart;
            active = menu.gesture;
            drag = -1;
            front = 1;
            dx[0] = dx[1] = dy[0] = dy[1] = 0;
        }
        uint32_t t = now - menu.gestureStart;
        for (int i = 0; i < 2; i++) {
            Placement p = sample(active, t, i, menu.wideFace);
            if (active < ui::Mic && t < 180 && lastSelection && source[i].visible && p.visible && i != drag &&
                !dx[i] && !dy[i]) {
                const auto& old = source[i];
                float f = ease(t / 180.f);
                p.x = old.x + int(roundf((p.x - old.x) * f));
                p.y = old.y + int(roundf((p.y - old.y) * f));
                p.yaw = old.yaw + (p.yaw - old.yaw) * f;
                p.pitch = old.pitch + (p.pitch - old.pitch) * f;
                p.roll = old.roll + (p.roll - old.roll) * f;
            }
            if (i == drag) {
                auto previous = sample(active, start, i);
                dx[i] += previous.x - p.x;
                dy[i] += previous.y - p.y;
            }
            p.visible = p.visible && i < count;
            p.x = std::clamp(p.x + dx[i], 0, 480 - size);
            p.y = std::clamp(p.y + dy[i], 0, 480 - size);
            current[i] = p;
        }
        start = t;
    }
};
} // namespace hands
