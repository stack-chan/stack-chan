#pragma once
#include "menu.hpp"
namespace scene {
using namespace ui;
using V = shapoco::gfx3d::vec3f;
constexpr float pi = 3.14159265f;

// Oblique orthographic camera. Depth recedes up the screen.
struct Point {
    float x, y;
};
inline Point project(V p) {
    return {p.x, p.y - .58f * p.z};
}
inline uint16_t color(unsigned c) {
    return ((c >> 8) & 0xf800) | ((c >> 5) & 0x7e0) | ((c >> 3) & 31);
}
struct InkRow {
    int16_t left = 480, right = 0;
    void include(int start, int end) {
        left = std::min<int>(left, start);
        right = std::max<int>(right, end);
    }
};
struct Brush {
    uint16_t* pixels;
    face::BookMask* mask = nullptr;
    int extent = 480, stride = 480;
    InkRow* ink = nullptr;
    void poly(const V* vertex, int count, unsigned c) {
        Point q[32];
        float low = 480, high = 0;
        for (int i = 0; i < count; i++) {
            q[i] = project(vertex[i]);
            // Match the even sample centers of the original 480-unit rig.
            if (extent == 240) {
                q[i].x = q[i].x * .5f + .25f;
                q[i].y = q[i].y * .5f + .25f;
            }
            low = std::min(low, q[i].y);
            high = std::max(high, q[i].y);
        }
        for (int y = std::max(0, int(ceilf(low - .5f))); y < extent && y + .5f < high; y++) {
            float a = 480, b = 0;
            for (int i = 0, j = count - 1; i < count; j = i++) {
                auto p = q[i], r = q[j];
                if ((p.y > y + .5f) == (r.y > y + .5f))
                    continue;
                float x = p.x + (r.x - p.x) * (y + .5f - p.y) / (r.y - p.y);
                a = std::min(a, x);
                b = std::max(b, x);
            }
            int x = std::max(0, int(ceilf(a - .5f))), end = std::min(extent, int(ceilf(b - .5f)));
            if (mask)
                for (int u = x; u < end; u++) {
                    mask->top[u] = std::min(mask->top[u], uint16_t(y));
                    mask->bottom[u] = std::max(mask->bottom[u], uint16_t(y));
                }
            if (x < end) {
                std::fill(pixels + stride * y + x, pixels + stride * y + end, color(c));
                if (ink)
                    ink[y].include(x, end);
            }
        }
    }
    void quad(V a, V b, V c, V d, unsigned ink) {
        V v[] = {a, b, c, d};
        poly(v, 4, ink);
    }
    void block(float x, float y, float w, float h, float depth, unsigned top, unsigned front) {
        V a{x, y, 0}, b{x + w, y, 0}, up{0, h, 0}, back{0, 0, depth};
        quad(a, b, b + back, a + back, top);
        quad(a, b, b + up, a + up, front);
    }
    void disc(V center, float r, unsigned ink, bool flat = false) {
        V v[32];
        for (int i = 0; i < 32; i++) {
            float t = i * pi / 16;
            float s = r * sinf(t);
            v[i] = center + V{r * cosf(t), flat ? 0.f : s, flat ? s : 0.f};
        }
        poly(v, 32, ink);
    }
    void rod(V a, V b, float width, unsigned ink) {
        auto p = project(a), q = project(b);
        float x = q.x - p.x, y = q.y - p.y;
        V d = V{-y, x, 0} * (width * .5f / std::max(1.f, sqrtf(x * x + y * y)));
        quad(a + d, b + d, b - d, a - d, ink);
    }
};

// The same contact coordinates drive the object surfaces and the wrists.
struct Rig {
    float phase, turn, scratch;
    bool wideFace;
    static float smooth(float v) {
        v = std::clamp(v, 0.f, 1.f);
        return v * v * (3 - 2 * v);
    }
    explicit Rig(uint32_t ms, bool wide = false)
        : phase((ms % 2400) * 2 * pi / 2400), turn(pi * smooth((phase - .45f) / 3.65f)),
          scratch(1.05f * sinf(phase * 3)), wideFace(wide) {}
    V page(float t) const { return {240 - 127 * cosf(turn), 338 + 119 * t, 43 + 48 * sinf(turn)}; }
    float arm(int side) const { return .66f * sinf(phase + side * pi * .65f); }
    V knob(int side) const {
        float a = arm(side);
        return {139.f + 202 * side + 81 * sinf(a), 433 - 98 * cosf(a), 0};
    }
    V needle() const { return {126 + 41 * sinf(scratch), 449, 71 + 41 * cosf(scratch)}; }
    float fader() const { return 244 + 32 * sinf(2 * phase); }
    int key(int side, int next = 0) const {
        int beat = int(phase * 8 / (2 * pi)) % 8;
        constexpr int tune[] = {0, 2, 4, 3, 5, 4, 2, 1};
        return 2 + 6 * side + tune[(beat + next + side * 3) % 8];
    }
    float beatTime() const {
        float beat = phase * 8 / (2 * pi);
        return beat - floorf(beat);
    }
    float press(int side) const { return sinf(pi * std::min(1.f, beatTime() / (side ? .60f : .67f))); }
    float finger(int side) const {
        return key(side) + (key(side, 1) - key(side)) * smooth((beatTime() - .67f) / .33f);
    }
    float release() const { return smooth((phase - 4.1f) / (2 * pi - 4.1f)); }
    float pageRoll() const { return .28f - .45f * sinf(turn) - .37f * sinf(pi * release()); }
    static constexpr float pageYaw = .36f;
    // Place the straight index fingertip at the moving corner. On release
    // the wrist travels back below the visible top of the book.
    Point pageContact() const {
        auto p = project(page(0));
        float back = release();
        return {p.x - 254 * back, p.y - 2 + 55 * sinf(pi * back)};
    }
    float lift() const { return .5f - .5f * cosf(phase); }
    float beat(int side) const { return .5f + .5f * cosf(4 * phase + side * pi); }
    float steer() const { return .61f * sinf(phase); }
    V wheel(float a) const {
        a += steer();
        return {240 + 95 * cosf(a), 359 + 79 * sinf(a), -16 * sinf(a)};
    }
    // The original seven holds total 2320 ms. Keep their relative timing
    // inside one 2400 ms scene. The rim stays on the lip while the base rises.
    float sip() const {
        float t = phase * (2320 / (2 * pi));
        return smooth((t - 870) / 410) * smooth((2320 - t) / 320);
    }
    float cupAngle() const { return (-20 + 75 * sip()) * pi / 180; }
    V rim() const { return {251 - 11 * sip(), 359 - 49 * sip(), 0}; }
    V cup(float x, float down, float depth = 0) const {
        float a = cupAngle();
        return rim() + V{x, down * cosf(a) - depth * sinf(a), 0};
    }
    float shutter() const { return smooth((.48f - fabsf(phase - pi)) / .23f); }
    float micTilt() const { return .67f + .13f * sinf(phase); }
    V micAxis() const { return {sinf(micTilt()), cosf(micTilt()), 0}; }
    static constexpr float keyRoll = pi - .18f;
    // Inverse of the extended index rig, yaw = pi, total length = 25.
    Point pointAt(V tip, int side, float roll) const {
        float u = 13 * cosf(roll) - 28 * sinf(roll);
        float v = 13 * sinf(roll) + 28 * cosf(roll);
        return {tip.x - (side ? 1 : -1) * 1.31f * u, tip.y + 1.31f * v};
    }
    V camera() const { return {240, 389 - 65 * smooth(lift() * 1.8f), 0}; }
    V mic() const { return {302 + 23 * cosf(phase), 326 + 11 * sinf(phase * 2), 0}; }
    V whisk() const { return {240 + 42 * cosf(phase * 3), 392, 28 * sinf(phase * 3)}; }
    V tip(float t) const { return {125 + 170 * t, 370 + 19 * sinf(2 * pi * t), 0}; }
    V lens() const {
        if (wideFace)
            return {363 + 7 * cosf(phase), 192 + 5 * sinf(phase), 0};
        return {340 + 14 * cosf(phase), 205 + 10 * sinf(phase), 0};
    }
    V can(float x, float y) const {
        float a = -.4f * lift();
        return {86 - (x - 78) * cosf(a) + y * sinf(a), 346 - 45 * lift() + (x - 78) * sinf(a) + y * cosf(a),
                0};
    }
    // A drop keeps its launch position as the can moves away.
    static V drop(V source, float t) {
        return {source.x + (360 - source.x) * t, source.y + (402 - source.y) * t * t, 0};
    }
    float shaftTilt(int side) const {
        auto k = knob(side);
        return atan2f(139 + 202 * side - k.x, 433 - k.y);
    }
    Point wrist(Gesture g, int side) const {
        switch (g) {
        case Mic:
            return project(mic() + micAxis() * 88);
        case Guitar:
            return side ? Point{333 + 28 * sinf(phase * 2), 347 - 9 * sinf(phase * 2)}
                        : Point{130, 383 + 22 * sinf(phase * 4)};
        case Mug:
            return project(cup(100, 45));
        case Bongo:
            return {side ? 336.f : 144.f, 286 + 51 * beat(side)};
        case Wheel:
            return project(wheel(side ? 0 : pi));
        case Camera:
            return side ? project(camera() + V{110, 6, 0})
                        : pointAt(camera() + V{-68, -81 + 16 * shutter(), 0}, 0, 1.24f);
        case Whisk:
            return side ? project(whisk() + V{69, -84, 0}) : Point{113, 407};
        case Paint:
            return side ? project(tip(lift()) + V{49, -70, 0}) : Point{79, 406};
        case Water:
            return project(can(78, 0));
        case Loupe:
            return project(lens() + (wideFace ? V{42, 62, 0} : V{56, 82, 0}));
        default:
            break;
        }
        if (g == Book) {
            if (side)
                return {387, 394};
            auto p = pageContact();
            float angle = pageRoll();
            float x = -13 * cosf(pageYaw) - 2 * sinf(pageYaw);
            return {p.x + 1.31f * (x * cosf(angle) - 28 * sinf(angle)),
                    p.y + 1.31f * (x * sinf(angle) + 28 * cosf(angle))};
        }
        if (g == DJ) {
            if (side)
                return pointAt({fader(), 429, 0}, 1, 2.82f);
            auto p = project(needle());
            return {p.x - 8, p.y - 27};
        }
        if (g == Keys)
            return pointAt({45.f + 26 * finger(side), 345 + 28 * press(side), 0}, side, keyRoll);
        auto p = project(knob(side));
        float a = shaftTilt(side);
        return {p.x + 26 * sinf(a), p.y + 26 * cosf(a)};
    }
};

inline void book(Brush b, const Rig& r) {
    // The reader is behind the book. Only the turning leaf and page
    // edges rise above the covers; the binding is closest to the camera.
    V hinge{240, 339, 0}, down{0, 123, 0};
    b.quad(hinge, r.page(0), r.page(1), hinge + down, 0xfff3d5);
    b.rod(hinge, r.page(0), 3, 0xe2b977);
    for (int side : {-1, 1}) {
        V inner{240.f + side * 10, 344, 0}, outer{240.f + side * 136, 344, 43};
        for (int j = 3; j > 0; j--) {
            V inset{-2.f * side * j, -3.f * j, 0};
            V a = inner + V{0, -3.f * j, 0}, d = outer + inset;
            b.quad(a, d, d + down, a + down, j == 2 ? 0xe2ba83 : 0xfff4d6);
        }
        b.quad(inner, outer, outer + down, inner + down, side < 0 ? 0x247e82 : 0x175866);
        V across = outer - inner;
        auto point = [&](float u, float v) { return inner + across * u + down * v; };
        for (float t : {.075f, .925f}) {
            b.rod(point(.07f, t), point(.93f, t), 2, 0xeabb73);
            b.rod(point(t, .07f), point(t, .93f), 2, 0xeabb73);
        }
        if (side < 0) {
            // Gold four-point star on the front cover.
            for (float s : {-1.f, 1.f})
                b.quad(point(.5f, .23f), point(.5f + s * .072f, .43f), point(.5f + s * .23f, .5f),
                       point(.5f, .5f), 0xffdf90);
            for (float s : {-1.f, 1.f})
                b.quad(point(.5f, .77f), point(.5f + s * .072f, .57f), point(.5f + s * .23f, .5f),
                       point(.5f, .5f), 0xffdf90);
            b.disc(point(.29f, .29f), 4, 0xffdf90);
            b.disc(point(.74f, .71f), 3, 0xffdf90);
        }
    }
    b.block(226, 343, 28, 125, 8, 0x34888b, 0x0b3647);
    b.block(230, 343, 5, 125, 0, 0, 0x296576);
    for (int y : {353, 360, 448, 455})
        b.block(226, y, 28, 3, 0, 0, 0xf5c577);
    b.disc({240, 405, 0}, 6, 0xf5c577);
}
inline void deck(Brush b, const Rig& r) {
    b.block(24, 454, 432, 21, 163, 0x374564, 0x18253e);
    b.block(33, 461, 414, 3, 0, 0, 0x6ce8df);
    for (int s : {0, 1}) {
        V c{s ? 358.f : 126.f, 449, 71};
        b.disc(c, 69, 0x91b3d8, true);
        for (int j = 0; j < 7; j++)
            b.disc(c, 65 - 6 * j, j % 2 ? 0x26314b : 0x121a2f, true);
        b.disc(c, 21, s ? 0xff6694 : 0x50e3c4, true);
        b.disc(c, 5, 0xfafafa, true);
        float a = s ? r.phase * 2 : r.scratch;
        V radial{sinf(a), 0, cosf(a)};
        b.rod(c + radial * 27, c + radial * 59, 5, 0xffffff);
        for (int j = 0; j < 4; j++)
            b.block(66 + 232 * s + 29 * j, 365, 21, 4, 13, 0xffbf58, 0xb6623f);
    }
    for (int i = 0; i < 5; i++)
        for (int j = 0; j < 10; j++)
            b.block(205 + i * 16, 404 - j * 4, 10, 2, 0, 0,
                    j < 5 + 4 * sinf(4 * r.phase + i) ? (j < 6 ? 0x65f4cb : 0xffad5e) : 0x172034);
    b.block(201, 433, 86, 4, 0, 0, 0x0c1523);
    b.block(r.fader() - 9, 436, 18, 7, 25, 0xf2efda, 0xaab3cb);
}
inline void keyboard(Brush b, const Rig& r) {
    b.block(23, 456, 434, 20, 188, 0xb53940, 0x712136);
    for (int i = 0; i < 16; i++) {
        float press = 0;
        for (int s : {0, 1})
            if (i == r.key(s))
                press = r.press(s);
        b.block(33 + i * 26, 429 + press * 7, 24, 5, 132, press > .6f ? 0xffcc76 : 0xfff8eb, 0xadb6c9);
    }
    // Black keys sit on the audience side, opposite the fingertips.
    for (int i = 0; i < 15; i++) {
        int k = (14 - i) % 7;
        if (k != 2 && k != 6)
            b.block(51 + i * 26, 423, 15, 8, 66, 0x364462, 0x14192c);
    }
    for (int i = 0; i < 9; i++)
        b.block(427 - i * 17, 450, 10, 3, 9, 0xffc875, 0x61223c);
    b.block(214, 450, 52, 3, 14, 0x70f3da, 0x183344);
}
inline void lever(Brush b, const Rig& r, int side) {
    float x = 139 + 202 * side;
    b.block(x - 93, 449, 186, 26, 53, 0x7996b7, 0x354865);
    for (int i = 0; i < 8; i++)
        b.block(x - 85 + 22 * i, 456, 16, 11, 0, 0, i < 4 + 4 * sinf(r.arm(side)) ? 0x67fadc : 0x172232);
    V base{x, 433, 0}, end = r.knob(side);
    b.disc(base, 31, 0x18243b, true);
    b.rod(base, end, 18, 0x697e9f);
    b.rod(base, end, 7, 0xd8e9ff);
    b.disc(end, 32, 0xa32a3e);
    b.disc(end + V{-3, -5, 0}, 27, 0xff6459);
    b.disc(end + V{-13, -15, 0}, 8, 0xffdcc1);
}

// Rotate extruded strokes about their vertical axis. Draw the rear cap first.
struct Symbol {
    Brush b;
    V origin;
    float angle, scale;
    unsigned ink, shade;
    V at(float x, float y, float z) const {
        return origin + V{x * cosf(angle) + z * sinf(angle), y, z * cosf(angle) - x * sinf(angle)} * scale;
    }
    void stroke(float x, float y, float u, float v, float radius, float z, unsigned c) {
        V a = at(x, y, z), d = at(u, v, z);
        b.rod(a, d, 2 * radius * scale, c);
        b.disc(a, radius * scale, c);
        b.disc(d, radius * scale, c);
    }
    void draw(Gesture g) {
        for (int layer = 3; layer >= 0; --layer) {
            float z = layer * 3;
            auto c = layer ? shade : ink;
            if (g == Love) {
                stroke(-13, -9, 0, 9, 15, z, c);
                stroke(13, -9, 0, 9, 15, z, c);
                b.quad(at(-25, 0, z), at(0, -8, z), at(25, 0, z), at(0, 29, z), c);
            } else if (g == Angry) {
                for (int x : {-1, 1})
                    for (int y : {-1, 1}) {
                        stroke(x * 6, y * 24, x * 10, y * 10, 4, z, c);
                        stroke(x * 10, y * 10, x * 24, y * 6, 4, z, c);
                    }
            } else if (g == Sleep) {
                stroke(-15, -17, 15, -17, 4, z, c);
                stroke(15, -17, -15, 17, 4, z, c);
                stroke(-15, 17, 15, 17, 4, z, c);
            } else if (g == Cry || g == Worried) {
                b.quad(at(0, -28, z), at(14, 3, z), at(0, 19, z), at(-14, 3, z), c);
                b.disc(at(0, 7, z), 14 * scale, c);
                if (!layer)
                    b.disc(at(-5, 4, z), 4 * scale, 0xd2fbff);
            } else {
                stroke(6, 11, 6, -21, 3, z, c);
                stroke(6, -21, 19, -13, 4, z, c);
                b.disc(at(-2, 12, z), 10 * scale, c);
            }
        }
    }
};
#include "props.inc"

// Short accents in screen space. Keep them out of the book occlusion mask.
inline void accents(Brush b, const Rig& r, Gesture g) {
    float a = r.phase;
    auto sparkle = [&](V center, float strength, unsigned ink) {
        if (strength < .04f)
            return;
        Symbol star{b, center, .7f * sinf(3 * a), strength, ink, 0};
        for (int layer : {1, 0}) {
            float z = layer * 5;
            for (int sign : {-1, 1})
                b.quad(star.at(0, sign * 18, z), star.at(4, sign * 4, z), star.at(13, 0, z),
                       star.at(-4, 0, z), layer ? 0x5c6389 : ink);
            for (int sign : {-1, 1})
                b.quad(star.at(-13, 0, z), star.at(-4, sign * 4, z), star.at(0, sign * 18, z),
                       star.at(4, 0, z), layer ? 0x5c6389 : ink);
        }
    };
    switch (g) {
    case Book: {
        float f = sinf(r.turn);
        if (f > .12f)
            for (int j : {0, 1}) {
                V edge = r.page(0) + V{-18.f, -13.f - 12 * j, 0};
                b.rod(edge, edge + V{-36 * f, 8 * f, 0}, 4 * f, 0xffe0a1);
            }
        break;
    }
    case Mug: {
        float t = std::clamp((a - 3.7f) / 2.5f, 0.f, 1.f);
        if (t > 0 && t < 1)
            Symbol{b, {112, 303 - 66 * t, 0}, .6f * sinf(a * 4), .74f * sinf(pi * t), 0xff7199, 0xad3b67}
                .draw(Love);
        break;
    }
    case Lever:
        for (int side : {0, 1}) {
            float hit = (fabsf(r.arm(side)) - .55f) * 9;
            if (hit > 0)
                for (int j : {-1, 0, 1}) {
                    V k = r.knob(side), dir{.48f * j, -1 + .13f * abs(j), 0};
                    b.rod(k + dir * 40, k + dir * (40 + 18 * hit), 5 * hit, 0xffcc63);
                }
        }
        break;
    case Wheel:
        for (int side : {-1, 1})
            for (int j = 0; j < 3; j++) {
                float t = fmodf(4 * a / (2 * pi) + j * .33f, 1.f);
                V start{240 + side * (123 + 55 * t), 294 + 99 * t, 0};
                b.rod(start, start + V{side * 17.f, 31, 0}, 5 * sinf(pi * t), j == 1 ? 0xffc75e : 0x8fddff);
            }
        break;
    case Camera:
        sparkle(r.camera() + V{88, -67, 0}, 1 - fabsf(a - pi - .45f) * 2, 0xfff6b8);
        break;
    case Whisk:
        for (int j = 0; j < 3; j++) {
            float t = fmodf(3 * a / (2 * pi) + j / 3.f, 1.f);
            V c{191 + 17 * cosf(3 * a + j) + j * 19, 374 - 55 * t, 0};
            b.disc(c, 8 * sinf(pi * t), 0xffdc91);
            b.disc(c + V{-1, -1, 0}, 5 * sinf(pi * t), 0xfffce0);
        }
        break;
    case Paint:
        sparkle(r.tip(r.lift()) + V{-16, -19, 0}, .8f * fabsf(sinf(3 * a)), 0xffa2bb);
        break;
    case Water:
        sparkle({410, 329, 0}, 1 - fabsf(a - 4.4f) * .78f, 0xe2ff83);
        sparkle({381, 303, 0}, .66f - fabsf(a - 5.f) * .74f, 0x8aeaff);
        break;
    case Loupe:
        sparkle(r.lens() + V{51, -48, 0}, 1 - fabsf(a - pi) * .85f, 0xffe778);
        break;
    default:
        break;
    }
}

inline face::Rect bounds(Gesture g) {
    if (g == Camera || g == Loupe)
        return {56, 88, 468, 480};
    if (g == Mic || g == Guitar || g == Bongo)
        return {0, 24, 480, 480};
    if (g == DJ || g == Keys)
        return {12, 28, 468, 480};
    if (g == Lever)
        return {20, 265, 460, 480};
    if (g == Book)
        return {72, 205, 410, 480};
    if (g >= Mic)
        return {0, 190, 480, 480};
    if (g == Cry)
        return {0, 0, 480, 480};
    if (g >= Angry && g <= Sleep)
        return {30, 12, 450, 360};
    return {480, 480, 0, 0};
}
inline void paint(face::Canvas& canvas, const MenuState& m, Brush b, uint16_t background) {
    auto g = m.gesture;
    if (g < Angry)
        return;
    Rig r(m.lastFrame - m.gestureStart, m.wideFace);
    float a = r.phase, spin = .55f * sinf(2 * a), pulse = 1 + .11f * sinf(3 * a);
    if (g == Book) {
        canvas.bookMask.clear();
        b.mask = &canvas.bookMask;
        book(b, r);
    }
    if (g >= Mic)
        drawProp(b, r, g, background);
    if (g == Lever)
        for (int side : {0, 1})
            lever(b, r, side);
    if (g >= Mic) {
        b.mask = nullptr;
        accents(b, r, g);
    }
    if (g == DJ || g == Keys || g == Mic || g == Guitar || g == Bongo) {
        if (g == DJ)
            deck(b, r);
        if (g == Keys)
            keyboard(b, r);
        for (int i = 0; i < 3; i++) {
            float f = fmodf(a / (2 * pi) + i / 3.f, 1.f);
            Symbol{b,
                   {(i == 1 ? 48.f : 432.f) + 9 * sinf(a + i), 148 - 91 * f, 0},
                   spin,
                   .92f * sinf(pi * f),
                   i == 1 ? 0xffbf68u : 0x61e4dau,
                   0x37528b}
                .draw(g);
        }
    } else if (g == Angry || g == Love || g == Worried) {
        bool drop = g == Worried;
        Symbol{b,     {403, drop ? 126 + 17 * sinf(a) : 94.f, 0},           spin,
               pulse, drop ? 0x6ee0ffu : g == Love ? 0xff689du : 0xff604fu, drop ? 0x2c73bfu : 0xa63754u}
            .draw(g);
    } else if (g == Cry) {
        for (int side : {-1, 1}) {
            float t = fmodf(a / pi + (side < 0 ? .5f : 0.f), 1.f);
            auto eye = canvas.eyeAnchor[side > 0];
            Symbol{b, {eye.x, eye.y + 21 + 92 * t * t, 0}, spin, .62f * sinf(pi * t), 0x6ee0ff, 0x2c73bf}
                .draw(g);
        }
    } else if (g == Sleep) {
        for (int i = 0; i < 3; i++)
            Symbol{b,        {319.f + 40 * i, 148.f - 43 * i + 6 * sinf(a + i), 0},
                   spin,     .5f + i * .2f,
                   0xb8baff, 0x625bb3}
                .draw(g);
    }
}
inline void paint(face::Canvas& canvas, const MenuState& m, uint16_t background = 0, int extent = 480,
                  int stride = 480) {
    paint(canvas, m, Brush{canvas.pixels, nullptr, extent, stride}, background);
}
} // namespace scene
