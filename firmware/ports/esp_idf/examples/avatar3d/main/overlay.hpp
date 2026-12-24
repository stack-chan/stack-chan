#pragma once
#include "labels.hpp"
#include "menu.hpp"
#include "scene.hpp"

namespace ui {
constexpr uint16_t rgb(unsigned c) {
    return ((c >> 8) & 0xf800) | ((c >> 5) & 0x7e0) | ((c >> 3) & 31);
}
constexpr auto mint = rgb(0x66efd0), ink = rgb(0xf6f9ff), muted = rgb(0xb6c5dc);
constexpr auto surface = rgb(0x1b2331), active = rgb(0x16453f), line = rgb(0x344053);

// Composite after the face and the props.
struct Overlay {
    uint16_t* buf;
    int low = 0, high = 480, left = 0, rightEdge = 480;
    int skipLeft = 0, skipRight = 0, skipTop = 0, skipBottom = 0;
    static uint16_t blend(uint16_t a, uint16_t b, int k) {
        unsigned x = (a | (unsigned(a) << 16)) & 0x07e0f81f;
        unsigned y = (b | (unsigned(b) << 16)) & 0x07e0f81f;
        unsigned z = (x + (((y - x) * k) >> 5)) & 0x07e0f81f;
        return uint16_t(z | (z >> 16));
    }
    void box(int x, int y, int w, int h, int r, uint16_t color, int alpha = 32) {
        for (int j = std::max(y, low); j < std::min(y + h, high); j++) {
            int dy = std::max(0, r - 1 - std::min(j - y, y + h - 1 - j));
            int inset = dy ? r - int(sqrtf(float(r * r - dy * dy))) : 0;
            int l = std::max(x + inset, left), right = std::min(rightEdge, x + w - inset);
            if (l >= right)
                continue;
            auto p = buf + j * 480;
            if (alpha == 32)
                std::fill(p + l, p + right, color);
            else {
                // The opaque panel covers the middle of all three shadows.
                int stop = j >= skipTop && j < skipBottom ? std::min(right, skipLeft) : right;
                for (int i = l; i < stop; i++)
                    p[i] = blend(p[i], color, alpha);
                for (int i = std::max(stop, skipRight); i < right; i++)
                    p[i] = blend(p[i], color, alpha);
            }
        }
    }
    void text(int id, int x, int cy, uint16_t color) {
        auto l = labels[id];
        int y = cy - l.h / 2;
        for (int j = std::max(low - y, 0); j < std::min(l.h, high - y); j++)
            for (int i = std::max(0, left - x); i < l.w && x + i < rightEdge; i++) {
                int a = (l.mask[j * l.w + i] + 4) >> 3;
                if (!a)
                    continue;
                auto& pixel = buf[(j + y) * 480 + x + i];
                pixel = blend(pixel, color, a);
            }
    }
    void dot(int x, int y, int r, uint16_t color) { box(x - r, y - r, r * 2 + 1, r * 2 + 1, r, color); }
    void cross(int x, int y) {
        dot(x, y, 20, line);
        for (int i = -7; i <= 7; i++) {
            dot(x + i, y + i, 1, ink);
            dot(x - i, y + i, 1, ink);
        }
    }
    void icon(int i, int x, int y, uint16_t c) {
        if (i == 0) {
            for (int j = 0; j < 14; j++)
                box(x - 5 + j, y - 10 + j * 2 / 3, 1, 21 - j * 4 / 3, 0, c);
        } else if (i == 1) {
            box(x - 13, y - 11, 27, 23, 7, c);
            box(x - 11, y - 9, 23, 19, 5, surface);
            dot(x - 5, y - 2, 1, c);
            dot(x + 5, y - 2, 1, c);
            box(x - 4, y + 4, 9, 2, 1, c);
        } else if (i < 6) {
            int dx = (i == 3) - (i == 2), dy = (i == 5) - (i == 4);
            for (int t = -10; t <= 10; t++)
                dot(x + t * dx, y + t * dy, 1, c);
            for (int t = 0; t < 9; t++)
                for (int sign : {-1, 1})
                    dot(x + (10 - t) * dx + sign * t * dy, y + (10 - t) * dy + sign * t * dx, 1, c);
        } else if (i == 6) {
            for (int t = -11; t <= 11; t++)
                dot(x + t, y + 3 - t * t / 22, 1, c);
            for (int t : {-8, 0, 8})
                box(x + t - 1, y + 3 - t * t / 22, 3, 6, 1, c);
        } else if (i == 7) {
            box(x - 11, y - 7, 23, 15, 6, c);
            box(x - 8, y - 4, 17, 9, 3, surface);
        } else {
            for (int j = -1; j <= 1; j++)
                for (int t = -11; t <= 11; t++)
                    dot(x + t, y + j * 7 + int(2 * sinf(.24f * t)), 1, c);
        }
    }
    void card(int x, int y, int w, int h) {
        skipLeft = x;
        skipRight = x + w;
        skipTop = y + 24;
        skipBottom = y + h - 24;
        for (int k = 12; k > 0; k -= 4)
            box(x - k, y - k + 3, w + k * 2, h + k * 2, 24 + k, 0, 6);
        box(x, y, w, h, 24, rgb(0x465369));
        box(x + 1, y + 1, w - 2, h - 2, 23, surface);
    }
    void paint(const MenuState& m, face::Rect dirty = {0, 0, 480, 480}, bool tint = true) {
        if (m.panel == Hidden || m.reveal <= 0)
            return;
        int t = int(m.reveal * 32);
        auto dark = blend(0, rgb(0x101723), t);
        auto light = blend(0xffff, rgb(0xb9c8d7), t);
        low = dirty.y;
        high = dirty.b;
        left = dirty.x;
        rightEdge = dirty.r;
        if (tint)
            for (int y = low; y < high; y++) {
                auto row = buf + 480 * y;
                for (int i = left; i < rightEdge; i++)
                    row[i] = !row[i]           ? dark
                             : row[i] == 65535 ? light
                                               : blend(row[i], rgb(0x253854), t * 13 / 32);
            }
        if (m.panel == Bar) {
            int y = 49 - m.offset();
            card(10, y - 39, 460, 78);
            box(19, y - 27, 134, 54, 17, m.selected == 0 ? active : line);
            icon(0, 40, y, mint);
            text(0, 57, y, m.selected == 0 ? mint : ink);
            icon(1, 183, y, muted);
            text(1, 205, y, ink);
            box(262, y - 16, 1, 32, 0, line);
            text(11, 286, y, ink);
            cross(432, y);
            box(219, y + 31, 42, 4, 2, muted);
            return;
        }
        int x = m.left + m.offset();
        card(x, 8, 264, 464);
        box(x + 14, 21, 184, 50, 16, line);
        box(x + (m.sceneTab ? 147 : m.handTab ? 82 : 17), 24, m.sceneTab ? 56 : 62, 44, 14, active);
        text(12, x + 37, 46, m.handTab || m.sceneTab ? muted : mint);
        text(13, x + 102, 46, m.handTab ? mint : muted);
        text(20, x + 153, 46, m.sceneTab ? mint : muted);
        cross(x + 228, 47);
        box(x + 16, 80, 232, 1, 0, line);
        if (m.sceneTab) {
            box(x + 12, 89, 235, 51, 14, active);
            if (m.cycling)
                box(x + 26, 106, 17, 17, 3, mint);
            else
                icon(0, x + 35, 115, mint);
            constexpr int playLabel = 21 + MenuState::sceneRows;
            static_assert(playLabel + 2 == sizeof(labels) / sizeof(labels[0]));
            text(playLabel + int(m.cycling), x + 62, 115, mint);
        }
        low = std::max(low, m.listTop());
        high = std::min(high, m.bottom);
        int rows = m.rows();
        int pitch = m.pitch();
        int choice = m.sceneTab ? int(m.gesture) - Frown : m.handTab ? int(m.gesture) : m.selected;
        for (int i = 0; i < rows; i++) {
            int cy = m.listTop() + i * pitch + pitch / 2 - m.scroll;
            if (cy + 33 <= low || cy - 33 >= high)
                continue;
            bool selected = choice == i;
            if (selected)
                box(x + 11, cy - 28, 236, 56, 15, active);
            else if (i > 0 && choice != i - 1)
                box(x + 59, cy - pitch / 2, 175, 1, 0, line);
            if (m.sceneTab) {
                auto c = selected ? mint : muted;
                if (i < 3) {
                    for (int j = -4; j <= 4; j++)
                        for (int s : {-1, 1})
                            dot(x + 35 + s * (7 + j), cy - 4 + (i == 2 ? j : -j) / 2, 1, c);
                    for (int s : {-1, 1})
                        dot(x + 35 + s * 7, cy + 4, 2, c);
                } else
                    icon(i == Book - Frown ? 7 : i == sceneCount ? 1 : 0, x + 35, cy, c);
            } else if (m.handTab) {
                auto c = selected ? mint : muted;
                if (i == 0) {
                    box(x + 24, cy - 11, 9, 23, 4, c);
                    box(x + 37, cy - 11, 9, 23, 4, c);
                } else if (i == 1) {
                    dot(x + 24, cy, 2, c);
                    dot(x + 34, cy, 2, c);
                    dot(x + 44, cy, 2, c);
                } else if (i == 2) {
                    for (int j = 0; j <= 18; j++) {
                        dot(x + 35 - j / 2, cy + 6 - j, 2, c);
                        dot(x + 35 + j / 2, cy + 6 - j, 2, c);
                    }
                    dot(x + 35, cy + 6, 7, c);
                } else if (i == 3) {
                    box(x + 24, cy - 1, 23, 3, 1, c);
                    box(x + 34, cy - 11, 3, 23, 1, c);
                } else if (i == 4)
                    box(x + 24, cy - 1, 23, 3, 1, c);
                else
                    icon(0, x + 35, cy, c);
            } else
                icon(i, x + 35, cy, selected ? mint : muted);
            text(m.sceneTab ? 21 + i : m.handTab ? 14 + i : i, x + 62, cy, selected ? mint : ink);
            if (!m.sceneTab && !m.handTab && i >= 6) {
                float pos = m.knob[i - 6];
                int k = int(32 * pos);
                box(x + 183, cy - 13, 48, 26, 13, blend(rgb(0x516175), mint, k));
                dot(x + 196 + int(22 * pos), cy, 9, blend(ink, surface, k));
            } else if (selected) {
                for (int j = -6; j <= 12; j++)
                    dot(x + 211 + j, cy + 5 - abs(j), 1, mint);
            }
        }
        if (m.handTab)
            return;
        int span = m.bottom - m.listTop();
        int h = span * span / (rows * pitch);
        box(x + 253, m.listTop(), 3, span, 1, line);
        box(x + 253, m.listTop() + (span - h) * m.scroll / m.maxScroll(), 3, h, 1, muted);
        low = 0;
        high = 480;
    }
};

struct Display {
    Panel panel = Hidden;
    float reveal = 0;
    int scroll = 0, selected = 0;
    Gesture gesture = Demo;
    bool handTab = false, sceneTab = false, cycling = false;
    float knobs[3] = {1, 1, 1};

    face::Rect render(face::Canvas& canvas, const face::Pose& pose, const MenuState& m) {
        bool same = cycling == m.cycling && sceneTab == m.sceneTab && gesture == m.gesture &&
                    handTab == m.handTab && panel == m.panel && reveal == m.reveal && selected == m.selected;
        cycling = m.cycling;
        sceneTab = m.sceneTab;
        auto damage = canvas.draw(pose, same, scene::bounds(m.gesture));
        scene::paint(canvas, m);
        Overlay{canvas.pixels}.paint(m, damage);
        bool changed = scroll != m.scroll;
        for (int i = 0; i < 3; i++) {
            changed |= knobs[i] != m.knob[i];
            knobs[i] = m.knob[i];
        }
        if (same && changed && m.panel == Drawer && m.reveal == 1) {
            // Repaint only the opaque list interior. It needs no face or tint pass.
            face::Rect list{m.left + 10, m.listTop(), m.left + 257, m.bottom};
            Overlay{canvas.pixels}.paint(m, list, false);
            damage = damage.united(list);
        }
        gesture = m.gesture;
        handTab = m.handTab;
        scroll = m.scroll;
        selected = m.selected;
        reveal = m.reveal;
        panel = m.panel;
        return damage;
    }
};
} // namespace ui
