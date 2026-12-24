#pragma once
#include "controls.hpp"
#include "gestures.hpp"
namespace ui {
enum Panel : uint8_t { Hidden, Bar, Drawer };
enum Capture : uint8_t { Idle, Face, Edge, Menu, Ignore };
constexpr int sceneCount = Reset - Frown;
constexpr bool singleHand(Gesture g) {
    return g == Mic || g == Mug || g == Loupe;
}
constexpr bool usesHand(Gesture g, int side) {
    if (g == Water)
        return !side;
    return side || !singleHand(g);
}
enum Axis : uint8_t { Pending, Vertical, Horizontal };
struct MenuState {
    static constexpr int left = 208, top = 86, bottom = 456, row = 66;
    static constexpr int handRow = 61;
    static constexpr int limit = 9 * row - (bottom - top);
    face::Controls controls;
    Panel panel = Hidden;
    Capture capture = Idle;
    Axis axis = Pending;
    bool handTab = false, sceneTab = false;
    static constexpr int sceneRows = Reset - Frown + 1;
    int rows() const { return sceneTab ? sceneRows : handTab ? 6 : 9; }
    int pitch() const { return handTab || sceneTab ? handRow : row; }
    int listTop() const { return top + (sceneTab ? handRow : 0); }
    int maxScroll() const { return std::max(0, rows() * pitch() - (bottom - listTop())); }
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
        if (enabled[1])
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
    int x0 = 0, y0 = 0, scroll = 0, base = 0, selected = 0;
    bool enabled[3] = {true, true, true};
    float knob[3] = {1, 1, 1};
    uint32_t lastFrame = 0;
    bool closing = false;
    uint32_t since = 0;
    float reveal = 0, from = 0;
    int hitX = 0, hitY = 0;
    bool dragging = false;
    float duration = 1;
    int travel() const { return panel == Drawer ? 288 : 106; }
    int offset() const { return int((1 - reveal) * travel()); }
    void settle(bool close, uint32_t now) {
        dragging = false;
        closing = close;
        since = now;
        from = reveal;
        duration = std::max(1.f, 115.f * (close ? reveal : 1 - reveal));
    }
    void show(Panel next, uint32_t now) {
        closing = next == Hidden;
        if (!closing) {
            panel = next;
            reveal = 0;
        }
        settle(closing, now);
    }
    void animate(uint32_t now) {
        float step = std::min(1.f, (now - lastFrame) / 130.f);
        lastFrame = now;
        for (int i = 0; i < 3; i++)
            knob[i] = std::clamp(float(enabled[i]), knob[i] - step, knob[i] + step);
        if (panel == Hidden || dragging)
            return;
        float t = std::min(1.f, (now - since) / duration);
        float rest = (1 - t) * (1 - t);
        reveal = closing ? from * rest : 1 - (1 - from) * rest;
        if (closing && t >= 1) {
            panel = Hidden;
            closing = false;
        }
    }
    void choose(int i, uint32_t now) {
        if (i >= 6) {
            enabled[i - 6] = !enabled[i - 6];
            return;
        }
        controls = {};
        selected = i;
        controls.manual = i != 0;
        if (i == 2 || i == 3)
            controls.held.yaw = i == 2 ? -.7f : .7f;
        if (i == 4 || i == 5)
            controls.held.pitch = i == 4 ? -.64f : .64f;
        show(Hidden, now);
    }
    void tap(uint32_t now) {
        if (panel == Bar) {
            if (hitY < 10 || hitY >= 88 || hitX < 10 || hitX >= 396)
                show(Hidden, now);
            else if (hitX >= 258)
                show(Drawer, now);
            else if (hitX >= 158)
                choose(1, now);
            else
                choose(0, now);
        } else if (hitX < left || hitX >= 472 || hitY < 8 || hitY >= 472 || (hitY < top && hitX >= 408))
            show(Hidden, now);
        else if (hitY < top) {
            sceneTab = hitX >= left + 151;
            handTab = !sceneTab && hitX >= left + 80;
            scroll = 0;
        } else if (hitY < bottom) {
            if (sceneTab && hitY < listTop()) {
                cycling = !cycling;
                gesture = cycling ? Frown : None;
                gestureStart = now;
                scroll = 0;
                choose(1, now);
                return;
            }
            int item = (scroll + hitY - listTop()) / pitch();
            if (item >= rows())
                return;
            if (sceneTab) {
                cycling = false;
                gesture = Gesture(Frown + item);
                if (gesture == Reset)
                    gesture = None;
                gestureStart = now;
                choose(1, now);
                return;
            }
            if (!handTab)
                choose(item, now);
            else if (item < 6) {
                cycling = false;
                gesture = Gesture(item);
                gestureStart = now;
                if (item <= 2) {
                    controls = {};
                    controls.manual = true;
                    selected = 1;
                } else if (gesture == Demo) {
                    controls = {};
                    selected = 0;
                }
                show(Hidden, now);
            }
        }
    }
    face::Pose update(uint32_t now, int n = 0, int x = 0, int y = 0, int x2 = 0, int y2 = 0) {
        int displayedOffset = offset();
        animate(now);
        advance(now);
        if (n && capture == Idle) {
            axis = Pending;
            x0 = x;
            y0 = y;
            base = scroll;
            if (panel != Hidden) {
                // Invert the translation once at contact, before the sheet moves again.
                hitX = x - (panel == Drawer ? displayedOffset : 0);
                hitY = y + (panel == Bar ? displayedOffset : 0);
                capture = Menu;
                if (closing)
                    settle(false, now);
            } else
                capture = (n == 1 && (y < 28 || x >= 452)) ? Edge : Face;
            if (capture != Face)
                controls.pending = false;
        }
        if (n > 1 && capture != Face) {
            if (dragging)
                settle(true, now);
            capture = Ignore;
        }
        if (n && (capture == Edge || capture == Menu)) {
            int dx = x - x0, dy = y - y0;
            if (axis == Pending && std::max(abs(dx), abs(dy)) >= 5)
                axis = abs(dx) > abs(dy) ? Horizontal : Vertical;
            if (capture == Edge) {
                if (y0 < 28 && axis == Vertical && dy > 0)
                    panel = Bar;
                if (x0 >= 452 && axis == Horizontal && dx < 0)
                    panel = Drawer;
                if (panel != Hidden) {
                    dragging = true;
                    reveal = std::clamp(float(panel == Drawer ? -dx : dy) / travel(), 0.f, 1.f);
                }
            } else if (panel == Drawer && axis == Vertical && hitX >= left && hitY >= listTop() &&
                       hitY < bottom) {
                // Rebase at each sample so reversing at a limit has no dead travel.
                scroll = std::clamp(base - dy, 0, maxScroll());
                base = scroll;
                y0 = y;
            } else if ((panel == Drawer && axis == Horizontal && dx >= 44) ||
                       (panel == Bar && axis == Vertical && dy <= -32)) {
                show(Hidden, now);
                capture = Ignore;
            }
        }
        if (!n && capture == Edge && dragging)
            settle(reveal * travel() < 31.99f, now);
        if (!n && capture == Menu && axis == Pending)
            tap(now);
        bool routed = capture == Face;
        auto pose = controls.update(now, routed ? n : 0, x, y, x2, y2);
        if (routed && controls.manual)
            selected = 10;
        if (!n)
            capture = Idle;
        if (!enabled[0])
            pose.left = pose.right = 1;
        if (!enabled[1])
            pose.mouth = 0;
        if (!enabled[2])
            pose.y -= face::breath(now % 12000);
        applyExpression(pose, now - gestureStart);
        return pose;
    }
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
    bool use3d(uint32_t now, const face::Pose& p) const {
        return controls.manual ? (p.yaw || p.pitch || p.roll) : now % 12000 >= 4000;
    }
};
} // namespace ui
