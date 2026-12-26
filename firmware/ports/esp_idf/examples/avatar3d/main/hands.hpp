#pragma once
#include "motion.hpp"
#include "overlay.hpp"

namespace hands {
using namespace shapoco::gfx3d;
using V = vec3f;
struct Pose {
    float curl[4], spread[4];
};
constexpr Pose poses[] = {
    {{.55f, .72f, .91f, 1}, {-.32f, .03f, .08f, .15f}},
    {{.28f, 0, .95f, 1}, {-.74f, .31f, 0, .15f}},
    {{.32f, 0, 0, 1}, {-.7f, -.21f, .22f, .23f}},
    {{0, 0, 0, 0}, {-.85f, -.24f, .05f, .41f}},
    {{.13f, 0, 0, 0}, {-.28f, -.05f, 0, .06f}},
    {{0, 0, .95f, 1}, {-1.53f, 0, 0, .15f}},        // Think: thumb up, index toward screen left
    {{.73f, 0, .93f, 1}, {-.46f, 0, 0, .1f}},       // Single key press
    {{.45f, 0, .54f, .77f}, {-.52f, 0, .12f, .18f}} // Page turn
};

// One reusable tile. The face and UI backing store never contains hand pixels.
template <int step> struct HandTile {
    static_assert(step == 1 || step == 2);
    static constexpr int size = hands::size / step;
    uint16_t color[size * size];
    uint8_t depth[size * size];
    uint16_t palette[256];

    void init() {
        for (int i = 0; i < 256; i++)
            palette[i] =
                ui::rgb(((117 + 138 * i / 255) << 16) | ((137 + 118 * i / 255) << 8) | (184 + 71 * i / 255));
    }
    void put(int i, float z, V n) {
        int d = int(128 + z * step * 1.8f);
        if (d <= depth[i])
            return;
        depth[i] = uint8_t(d);
        float shade = .64f - .15f * n.x - .24f * n.y + .34f * n.z;
        color[i] = palette[std::clamp(int(shade * 255), 0, 255)];
    }

    // Orthographic front intersection with a finite cylinder and its round caps.
    void capsule(V a, V b, float r) {
        V axis = b - a;
        float len = length(axis);
        axis = axis * (1 / len);
        float along = sqrtf(axis.x * axis.x + axis.y * axis.y);
        float inv = 1 / std::max(.0001f, along);
        float u = axis.x * inv, v = axis.y * inv;
        int x0 = std::max(0, int(std::min(a.x, b.x) - r)),
            x1 = std::min(size, int(std::max(a.x, b.x) + r) + 1);
        int y0 = std::max(0, int(std::min(a.y, b.y) - r)),
            y1 = std::min(size, int(std::max(a.y, b.y) + r) + 1);
        float ir = 1 / r;
        for (int y = y0; y < y1; y++)
            for (int x = x0; x < x1; x++) {
                float dx = x - a.x, dy = y - a.y;
                float across = dy * u - dx * v;
                float q = r * r - across * across;
                if (q <= 0)
                    continue;
                float h = sqrtf(q);
                float t = along < .0001f ? (axis.z > 0 ? len : 0)
                                         : std::clamp((dx * u + dy * v + axis.z * h) * inv, 0.f, len);
                dx -= axis.x * t;
                dy -= axis.y * t;
                float nz = r * r - dx * dx - dy * dy;
                if (nz <= 0)
                    continue;
                float dz = sqrtf(nz);
                put(y * size + x, a.z + t * axis.z + dz, {dx * ir, dy * ir, dz * ir});
            }
    }

    void palm(V center, V normal, float scale) {
        // Oblate ellipsoid: the thickness axis rotates with the palm.
        float r = 23 * scale, k = 23.f * 23 / (17 * 17) - 1;
        float inv = 1 / (1 + k * normal.z * normal.z);
        int lo = std::max(0, int(center.x - r)), hi = std::min(size, int(center.x + r) + 1);
        for (int y = std::max(0, int(center.y - r)); y < std::min(size, int(center.y + r) + 1); y++)
            for (int x = lo; x < hi; x++) {
                float dx = x - center.x, dy = y - center.y;
                float p = dx * normal.x + dy * normal.y;
                float b = k * normal.z * p;
                float d = b * b * inv - (dx * dx + dy * dy + k * p * p - r * r);
                if (d <= 0)
                    continue;
                float z = sqrtf(d * inv) - b * inv;
                V n = V{dx, dy, z} + normal * (k * (p + normal.z * z));
                put(y * size + x, center.z + z, normalize(n));
            }
    }

    template <bool isolated = false>
    void draw(int side, const Placement& hand, const uint16_t* background, const ui::MenuState& menu,
              const Placement& back, const uint16_t* cache, const face::BookMask& bookMask, int stride = 480,
              int margin = 0, const float* curls = nullptr) {
        std::fill_n(depth, size * size, 0);
        float yaw = hand.yaw, pitch = hand.pitch, roll = hand.roll;
        auto m = mat4f::rotation(roll, {0, 0, 1}) * mat4f::rotation(pitch, {1, 0, 0}) *
                 mat4f::rotation(yaw, {0, 1, 0});
        auto rotate = [&](V p) {
            auto q = m.transformDir(p);
            return V{side ? q.x : -q.x, -q.y, q.z};
        };
        constexpr float scale = 1.31f / step;
        const int left = (hand.x + (hand.x > 0 ? step - 1 : 0)) / step,
                  top = (hand.y + (hand.y > 0 ? step - 1 : 0)) / step;
        const float cx = 0.5f * size - (left * step - hand.x) / float(step);
        const float cy = 0.5f * size - (top * step - hand.y) / float(step);
        auto project = [&](V p) { return rotate(p) * scale + V{cx, cy, 0}; };
        palm(project({1, -11, 0}), rotate({0, 0, 1}), scale);
        const auto& a = poses[hand.from];
        const auto& b = poses[hand.to];
        for (int i = 0; i < 4; i++) {
            float f = menu.gesture == ui::Demo ? ease(hand.mix - i * 110.f / 930) : hand.mix;
            float curl = curls ? curls[i] : a.curl[i] + f * (b.curl[i] - a.curl[i]);
            float spread = a.spread[i] + f * (b.spread[i] - a.spread[i]);
            bool thumb = i == 0;
            V p = thumb ? V{-15, -13, 3} : V{float((i - 2) * 14 + 1), i == 3 ? 0.f : 3.f, float((i - 2) * 2)};
            float total = thumb ? 20.f : (i == 3 ? 22.f : 25.f);
            for (int j = 0; j < 2; j++) {
                float bend = curl * (j ? 2.65f : .69f) * (thumb ? .61f : 1);
                V dir{sinf(spread) * cosf(bend), cosf(spread) * cosf(bend), sinf(bend)};
                V next = p + dir * (total * (j ? .46f : .54f));
                capsule(project(p), project(next), (thumb ? 8.f : 7.5f) * scale);
                p = next;
            }
        }
        // Screen-space contour. A drawer occludes the hand, including while sliding.
        int clip = menu.panel == ui::Drawer ? (menu.left + menu.offset() + step - 1) / step - left : size;
        int bar = menu.panel == ui::Bar ? (88 - menu.offset() + step - 1) / step - top : 0;
        int dim = int(menu.reveal * 13);
        for (int y = 0; y < size; y++) {
            if (!isolated && unsigned(top + y) >= 480 / step)
                continue;
            const auto* row = isolated ? nullptr : background - margin + (top + y) * stride;
            for (int x = isolated ? 0 : std::max(0, -margin - left);
                 x < (isolated ? size : std::min(size, stride - margin - left)); x++) {
                int i = y * size + x;
                bool behindBook =
                    !isolated && menu.gesture == ui::Book && !side && bookMask.covers(left + x, top + y);
                if (!isolated && (x >= clip || y < bar || behindBook)) {
                    color[i] = row[left + margin + x];
                    continue;
                }
                if (!depth[i]) {
                    constexpr int radius = 4 / step, diagonal = 3 / step;
                    bool edge =
                        x >= radius && x < size - radius && y >= radius && y < size - radius &&
                        (depth[i - radius] || depth[i + radius] || depth[i - radius * size] ||
                         depth[i + radius * size] || depth[i - diagonal * size - diagonal] ||
                         depth[i - diagonal * size + diagonal] || depth[i + diagonal * size - diagonal] ||
                         depth[i + diagonal * size + diagonal]);
                    int bx = x + left - (back.x + step - 1) / step, by = y + top - (back.y + step - 1) / step;
                    bool overlap = back.visible && unsigned(bx) < size && unsigned(by) < size;
                    color[i] = edge ? ui::rgb(0x171d37)
                                    : (isolated  ? 0
                                       : overlap ? cache[by * size + bx]
                                                 : row[left + margin + x]);
                } else {
                    if (x > 0 && y > 0 && (depth[i - 1] > depth[i] + 15 || depth[i - size] > depth[i] + 15))
                        color[i] = ui::rgb(0x62769d);
                    if (dim)
                        color[i] = ui::Overlay::blend(color[i], ui::rgb(0x253854), dim);
                }
            }
        }
    }
};
using Tile = HandTile<1>;
} // namespace hands
