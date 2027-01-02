#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include "../../../../../../libraries/shapoui/viewport3d.hpp"

namespace face {
using namespace shapoco::gfx3d;
struct Pose {
    float left = 1, right = 1, mouth = 0;
    float x = 0, y = 0, z = 0, yaw = 0, pitch = 0, roll = 0;
    float zoom = 1;
    int brow = 0;
    float strength = 0, smile = 0;
    float gazeX[2]{}, gazeY[2]{};
};

inline float breath(int ms) {
    return 4 * sinf((ms % 4000) * .00157079633f);
}

inline Pose sample(int ms) {
    Pose p;
    int t = ms % 12000;
    for (int center : {1600, 5150, 9900})
        p.left = p.right = std::min(p.left, std::abs(t - center) / 120.f);
    if ((t >= 2000 && t < 3500) || (t >= 4500 && t < 10500))
        p.mouth = .5f - .5f * cosf((t - 2000) * .012566371f);
    if (t >= 4000) {
        float a = (t - 4000) * .00078539816f;
        p.yaw = .78f * sinf(a);
        p.pitch = .68f * sinf(2 * a);
        p.roll = .12f * sinf(3 * a);
        p.x = 5 * sinf(a);
        p.y = -5 * sinf(a);
        p.z = 18 * sinf(2 * a);
        p.zoom += .12f * sinf(3 * a);
    }
    p.y += breath(ms);
    return p;
}

struct Rect {
    int x, y, r, b;
    Rect united(Rect q) const {
        return {std::min(x, q.x), std::min(y, q.y), std::max(r, q.r), std::max(b, q.b)};
    }
};

// A closed vertical span per LCD column is sufficient for an upright book.
struct BookMask {
    uint16_t top[480]{}, bottom[480]{};
    void clear() {
        std::fill_n(top, 480, 480);
        std::fill_n(bottom, 480, 0);
    }
    bool covers(int x, int y) const { return top[x] <= y && y <= bottom[x]; }
};
struct Canvas {
    uint16_t* pixels;
    int w, h;

    Graphics3D* renderer = nullptr;

    Vertex vertices[97]{};
    uint16_t indices[3 * 95]{};
    void mesh(const vec2f* points, int n, float depth) {
        int count = 0;
        for (int i = 0; i < n; i++) {
            vertices[i].position = {points[i].x - 160, 120 - points[i].y, depth};
            vertices[i].normal = {0, 0, 1};
            if (i >= 2) {
                indices[count++] = 0;
                indices[count++] = i - 1;
                indices[count++] = i;
            }
        }
        VertexBuffer vb{uint16_t(n), vertices};
        Material white{};
        white.diffuse = white.ambient = {1, 1, 1, 1};
        white.flags = MaterialFlags::DOUBLE_SIDED;
        renderer->putPrimitive({PrimitiveType::TRIANGLES, 0, uint16_t(count), &vb, indices, &white});
    }
    // Fill convex projected contours at pixel centres, with a half-open bottom edge.
    void polygon(const mat4f& m, vec2f* points, int n, float depth) {
        if (renderer)
            return mesh(points, n, depth);
        float low = h, high = 0;
        for (int i = 0; i < n; i++) {
            auto& q = points[i];
            if (!projectToScreen(m, {q.x - 160, 120 - q.y, depth}, w, h, q))
                return;
            low = std::min(low, q.y);
            high = std::max(high, q.y);
        }
        for (int y = std::max(0, int(ceilf(low - .5f))); y < h && y + .5f < high; ++y) {
            float l = w, r = 0;
            for (int i = 0, j = n - 1; i < n; j = i++) {
                auto a = points[j], b = points[i];
                if ((a.y > y + .5f) == (b.y > y + .5f))
                    continue;
                float x = a.x + (b.x - a.x) * (y + .5f - a.y) / (b.y - a.y);
                l = std::min(l, x);
                r = std::max(r, x);
            }
            for (int x = std::max(0, int(ceilf(l - .5f))); x < w && x + .5f < r; ++x)
                pixels[y * w + x] = 0xffff;
        }
    }

    void eye(const mat4f& m, float x, float y, float open, float smile) {
        float lid = 12 - 2 * roundf(12 * open);
        if (smile > 0) {
            // Stack-chan happy: top lid travels 60%, lower edge at row 14 of 24.
            lid = (lid + 12) * (1 - .4f * smile) - 12;
            float bottom = 12 - 10 * smile;
            if (lid >= bottom || lid >= 8)
                return;
            float lo = asinf(std::max(-1.f, lid / 8)), hi = asinf(std::min(1.f, bottom / 8));
            vec2f contour[96];
            for (int i = 0; i < 48; i++) {
                float a = lo + (hi - lo) * i / 47;
                float dx = 8 * cosf(a), v = y + 8 * sinf(a);
                contour[i] = {x + dx, v};
                contour[95 - i] = {x - dx, v};
            }
            polygon(m, contour, 96, 0);
            return;
        }
        if (lid >= 8)
            return;
        float start = asinf(std::max(-1.f, lid / 8));
        vec2f arc[97];
        for (int i = 0; i <= 96; i++) {
            float a = start + (3.14159265f - 2 * start) * i / 96;
            arc[i] = {x + 8 * cosf(a), y + 8 * sinf(a)};
        }
        polygon(m, arc, 97, 0);
    }

    BookMask bookMask{};
    vec2f eyeAnchor[2]{};
    Rect previous{0, 0, 480, 480};
    Rect projected{};
    Rect draw(Pose p, bool partial = false, Rect extra = {480, 480, 0, 0}) {
        constexpr float distance = 540;
        // Rotate around the centre of a virtual cube behind the face.
        constexpr float halfSide = 145;
        float zoom = std::min(w / 320.f, h / 240.f);
        float fov = 2 * atanf(h / (2 * distance * zoom));
        auto model = mat4f::translation(p.x, p.y, p.z - distance - halfSide) *
                     mat4f::rotation(p.roll, {0, 0, 1}) * mat4f::rotation(p.pitch, {1, 0, 0}) *
                     mat4f::rotation(p.yaw, {0, 1, 0}) * mat4f::translation(0, 0, halfSide) *
                     mat4f::scaling(p.zoom, p.zoom, p.zoom);
        auto m = mat4f::perspective(fov, float(w) / h, 1, 1100) * model;
        Rect area{0, 0, w, h};
        {
            // All three contours lie in this local rectangle. Their projection
            // and the previous frame cover both the new ink and the old ink.
            Rect bounds{w, h, 0, 0};
            float ex = p.brow ? 94.f : 79.f;
            for (float x : {-ex, ex})
                for (float y : {-59.f, p.brow ? 66.f : 36.f}) {
                    vec2f q{};
                    projectToScreen(m, {x, y, 0}, w, h, q);
                    int u = std::clamp(int(q.x), 0, w - 1), v = std::clamp(int(q.y), 0, h - 1);
                    bounds = bounds.united(
                        {std::max(0, u - 3), std::max(0, v - 3), std::min(w, u + 4), std::min(h, v + 4)});
                }
            bounds = bounds.united(extra);
            projected = bounds;
        }
        if (partial) area = previous.united(projected);
        previous = partial ? projected : area;
        if (!renderer)
            for (int j = area.y; j < area.b; j++)
                std::fill(pixels + j * w + area.x, pixels + j * w + area.r, 0);
        if (renderer) {
            renderer->beginScene();
            renderer->disableParallelLight();
            renderer->enableEnvironmentLight({1, 1, 1, 1});
            renderer->setPerspectiveProjection(fov, float(w) / h, 1, 1100);
            renderer->loadIdentity();
            renderer->transform(model);
        }

        if (p.brow && p.strength > 0) {
            for (int side : {-1, 1}) {
                float center = 160 + side * (p.brow == 1 ? 64 : 70);
                float y = (side < 0 ? 93 : 96) - 22 - 7 * (1 - p.strength);
                float slope = p.brow == 3 ? 7 : p.brow == 2 ? -8 : -3;
                float r = 2.5f * p.strength;
                vec2f bar[4];
                for (int i = 0; i < 4; i++) {
                    float u = i == 0 || i == 3 ? -1 : 1;
                    bar[i] = {center + side * u * 16, y + slope * u + (i < 2 ? -r : r)};
                }
                polygon(m, bar, 4, 0);
            }
        }
        projectToScreen(m, {-70, 27, 0}, w, h, eyeAnchor[0]);
        projectToScreen(m, {70, 24, 0}, w, h, eyeAnchor[1]);
        eye(m, 90 + p.gazeX[0], 93 + p.gazeY[0], p.left, p.smile);
        eye(m, 230 + p.gazeX[1], 96 + p.gazeY[1], p.right, p.smile);
        float width = 90 - 40 * p.mouth, height = 8 + 50 * p.mouth;
        float x = 115 + roundf((90 - width) / 2), y = 119 + roundf((58 - height) / 2);
        float right = x + roundf(width), bottom = y + roundf(height);
        vec2f corners[] = {{x, y}, {right, y}, {right, bottom}, {x, bottom}};
        polygon(m, corners, 4, 0);
        if (renderer) {
            renderer->endScene();
            // Keep the full projection when only the union of old and new ink needs updating.
            const shapoui::Band frame{pixels, w, h, w, 0, 0};
            const auto band = frame.clip({area.x, area.y, area.r - area.x, area.b - area.y});
            shapoui::Viewport3D viewport{*renderer};
            viewport.prepare(shapoui::Viewport3D::Background::black);
            if (band.pixels)
                viewport.paint(band, {0, 0, w, h});
            viewport.finish();
        }
        return area;
    }
};
} // namespace face
