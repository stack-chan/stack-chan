#include "face_parts.hpp"
#include <algorithm>
#include <array>
#include <cmath>

namespace stackchan::expression {
namespace {
extern "C" const uint8_t _binary_face_masks_bin_start[];
struct XY {
    float x, y;
};

template <class Pixel> void region(Surface s, float left, float top, float right, float bottom, Pixel pixel) {
    const int x0 = std::max(s.originX, int(std::floor(left)));
    const int x1 = std::min(s.originX + s.width, int(std::ceil(right)));
    for (int y = std::max(s.originY, int(std::floor(top)));
         y < std::min(s.originY + s.height, int(std::ceil(bottom))); ++y) {
        auto *row = s.pixels + (y - s.originY) * s.stride;
        for (int x = x0; x < x1; ++x)
            pixel(x, y, row[x - s.originX]);
    }
}

uint16_t blend(uint16_t a, uint16_t b, unsigned opacity) {
    const auto channel = [=](int shift, int mask) {
        return (((a >> shift & mask) * (255 - opacity) + (b >> shift & mask) * opacity + 127) / 255) << shift;
    };
    return uint16_t(channel(11, 31) | channel(5, 63) | channel(0, 31));
}

void mask(Surface s, int offset, int pitch, int w, int h, int x, int y, uint16_t color) {
    region(s, x, y, x + w, y + h, [&](int px, int py, uint16_t &dst) {
        const unsigned opacity = _binary_face_masks_bin_start[offset + (py - y) * pitch + px - x];
        if (opacity)
            dst = opacity == 255 ? color : blend(dst, color, opacity);
    });
}

void imageEye(Surface s, int cx, int cy, float open, EyeGaze gaze, Palette p) {
    const auto offset = [](float v) { return int(std::round(std::clamp(v * 8.f, -4.f, 4.f))); };
    mask(s, 0, 16, 16, 16, cx - 8 + offset(gaze.x), cy - 8 + offset(gaze.y), p.primary);
    const int variant = 1 + int(std::round(open * 5));
    mask(s, 256 + 24 * variant, 168, 24, 24, cx - 12, cy - 12, p.secondary);
}

#include "face_mask_offsets.inc"

constexpr uint16_t rgb565(uint32_t rgb) {
    return uint16_t(((rgb >> 8) & 0xf800) | ((rgb >> 5) & 0x07e0) | ((rgb >> 3) & 31));
}

struct AvatarExpression {
    uint32_t head, eye, mouth, hand;
    int leftEye, rightEye, mouthMask, leftHand, rightHand;
};

void imageAvatar(Surface s, Emotion emotion, float left, float right, float mouth, int dy) {
    constexpr AvatarExpression normal{0xffe18e,    0x2a3757,       0x96444e,
                                      0xff9a3d,    EyeLeftNormal,  EyeLeftNormal,
                                      MouthNormal, HandLeftNormal, HandRightNormal};
    constexpr AvatarExpression happy{0xffd97e,     0x24384c,    0xdc506e,      0xff8a2a,      EyeLeftHappy,
                                     EyeLeftHappy, MouthNormal, HandLeftHappy, HandRightHappy};
    constexpr AvatarExpression sad{0xb8dcff,      0x264876, 0x485b87,       0x6faee6,       EyeLeftSad,
                                   EyeLeftNormal, MouthSad, HandLeftNormal, HandRightNormal};
    constexpr AvatarExpression angry{0xffa882,      0x5c2a2a,   0x78242d,       0xf0603d,       EyeLeftNormal,
                                     EyeLeftNormal, MouthAngry, HandLeftNormal, HandRightNormal};
    const auto &e = emotion == Emotion::angry                              ? angry
                    : emotion == Emotion::happy || emotion == Emotion::hot ? happy
                    : emotion == Emotion::sad || emotion == Emotion::cold || emotion == Emotion::sleepy
                        ? sad
                        : normal;
    mask(s, HeadNormal, 200, 200, 120, 60, 60 + dy, rgb565(e.head));
    mask(s, e.leftHand, 42, 42, 36, 52, 140 + dy, rgb565(e.hand));
    mask(s, e.rightHand, 42, 42, 36, 226, 140 + dy, rgb565(e.hand));
    mask(s, e.leftEye + 28 * int(std::round(3 * left)), 112, 28, 28, 104, 96 + dy, rgb565(e.eye));
    mask(s, e.rightEye + 28 * int(std::round(3 * right)), 112, 28, 28, 188, 96 + dy, rgb565(e.eye));
    mask(s, e.mouthMask + 80 * int(std::round(3 * mouth)), 320, 80, 32, 120, 130 + dy, rgb565(e.mouth));
}

void sunglasses(Surface s, int offset) {
    constexpr int base = 256 + 168 * 24 + 480 * 40;
    region(s, 34, 67 + offset, 286, 119 + offset, [&](int x, int y, uint16_t &dst) {
        const auto shade = _binary_face_masks_bin_start[base + (y - 67 - offset) * 252 + x - 34];
        if (shade)
            dst = shade == 2 ? 0xffff : 0;
    });
}

void ellipse(Surface s, XY c, float a, float b, float angle, uint16_t color) {
    const float co = std::cos(angle), si = std::sin(angle);
    const float rx = std::abs(a * co) + std::abs(b * si), ry = std::abs(a * si) + std::abs(b * co);
    region(s, c.x - rx, c.y - ry, c.x + rx, c.y + ry, [&](int x, int y, uint16_t &dst) {
        float dx = x + .5f - c.x, dy = y + .5f - c.y;
        float u = (dx * co + dy * si) / a, v = (-dx * si + dy * co) / b;
        if (u * u + v * v <= 1)
            dst = color;
    });
}

struct Curve {
    XY p[4];
    XY at(float t) const {
        const float u = 1 - t, w0 = u * u * u, w1 = 3 * t * u * u, w2 = 3 * t * t * u, w3 = t * t * t;
        return {w0 * p[0].x + w1 * p[1].x + w2 * p[2].x + w3 * p[3].x,
                w0 * p[0].y + w1 * p[1].y + w2 * p[2].y + w3 * p[3].y};
    }
};

void segment(Surface s, XY p, XY q, float radius, uint16_t color) {
    const float dx = q.x - p.x, dy = q.y - p.y, len2 = dx * dx + dy * dy;
    region(s, std::min(p.x, q.x) - radius, std::min(p.y, q.y) - radius, std::max(p.x, q.x) + radius,
           std::max(p.y, q.y) + radius, [&](int x, int y, uint16_t &dst) {
               const float u = x + .5f - p.x, v = y + .5f - p.y;
               const float t = len2 ? std::clamp((u * dx + v * dy) / len2, 0.f, 1.f) : 0.f;
               const float nx = u - t * dx, ny = v - t * dy;
               if (nx * nx + ny * ny <= radius * radius)
                   dst = color;
           });
}

void stroke(Surface s, Curve curve, float radius, uint16_t color) {
    XY p = curve.p[0];
    for (unsigned i = 1; i <= 12; ++i) {
        XY q = curve.at(i / 12.f);
        segment(s, p, q, radius, color);
        p = q;
    }
}

// These two cubic halves form a single contour with at most one filled span per row.
void fillCurves(Surface s, Curve a, Curve b, uint16_t color) {
    std::array<XY, 25> points;
    points[0] = a.p[0];
    for (unsigned i = 1; i <= 12; ++i) {
        points[i] = a.at(i / 12.f);
        points[12 + i] = b.at(i / 12.f);
    }
    const auto bounds =
        std::minmax_element(points.begin(), points.end(), [](XY l, XY r) { return l.y < r.y; });
    for (int y = std::max(s.originY, int(std::floor(bounds.first->y)));
         y < std::min(s.originY + s.height, int(std::ceil(bounds.second->y))); ++y) {
        float lo = 1000, hi = -1000;
        XY p = points.back();
        for (auto q : points) {
            if ((p.y > y + .5f) != (q.y > y + .5f)) {
                const float x = p.x + (q.x - p.x) * (y + .5f - p.y) / (q.y - p.y);
                lo = std::min(lo, x);
                hi = std::max(hi, x);
            }
            p = q;
        }
        int left = std::max(s.originX, int(std::ceil(lo - .5f))),
            right = std::min(s.originX + s.width, int(std::ceil(hi - .5f)));
        if (left < right)
            std::fill_n(s.pixels + (y - s.originY) * s.stride + left - s.originX, right - left, color);
    }
}

void dog(Surface s, Emotion emotion, float l, float r, float mouth, Palette p, FaceMotion motion) {
    const int offset = motion.breathOffset;
    for (int i = 0; i < 2; ++i) {
        const int cx = i ? 230 : 90, cy = (i ? 96 : 93) + offset, side = i ? -1 : 1;
        float open = i ? r : l;
        drawFaceEye(s, cx, cy, 10, !i, emotion, open, i ? motion.right : motion.left, p.primary);
        const float d = emotion == Emotion::angry ? 1.2f : emotion == Emotion::sad ? -1.f : 1.f;
        ellipse(s, {float(cx + 8 * side), cy - 20 - open * 2}, 12, 5, .392699f * side * d, p.primary);
    }
    const float open = std::round(mouth * 12) / 12, w = 50 + 20 * open, h = 8 + 24 * open, x = 160 - w / 2,
                y = 136 + offset - h / 2;
    stroke(s, {{{x, y}, {x, y + 20}, {160, y + 20}, {160, y}}}, 1.5f, p.primary);
    stroke(s, {{{160, y}, {160, y + 20}, {x + w, y + 20}, {x + w, y}}}, 1.5f, p.primary);
    if (h > 16)
        stroke(s,
               {{{x + w / 4, y + 16}, {x + w / 8, y + h}, {x + w * 7 / 8, y + h}, {x + w * 3 / 4, y + 16}}},
               1.5f, p.primary);
    const float noseY = 136 + offset - (8 + 16 * open) / 2;
    fillCurves(
        s, {{{152, noseY - 16}, {157.333f, noseY - 17.333f}, {162.667f, noseY - 17.333f}, {168, noseY - 16}}},
        {{{168, noseY - 16}, {166, noseY - 4}, {154, noseY - 4}, {152, noseY - 16}}}, p.primary);
}

void jitomeEye(Surface s, float cx, int side, float open, EyeGaze gaze, Palette p) {
    constexpr float rx = 15.99f, top = 131.25f;
    const float h = 31.9f * (1 + .08f * std::clamp(gaze.y, -1.f, 1.f)),
                x = cx + 3.895f * std::clamp(gaze.x, -1.f, 1.f);
    const float bottom = top + h, shoulder = top + h * .84f, cy = 127 + (h + 1) * (1 - open);
    fillCurves(s, {{{x - rx, top}, {x - rx, shoulder}, {x - rx * .65f, bottom}, {x, bottom}}},
               {{{x, bottom}, {x + rx * .65f, bottom}, {x + rx, shoulder}, {x + rx, top}}}, p.primary);
    region(s, cx - 32.5f, 55, cx + 32.5f, cy + 4.25f, [&](int, int, uint16_t &dst) { dst = p.secondary; });
    region(s, cx - 20.5f, cy - 2.25f, cx + 20.5f, cy + 2.25f,
           [&](int, int, uint16_t &dst) { dst = p.primary; });
    segment(s, {cx + side * 18.5f, cy}, {cx + side * 24.5f, cy - 2.2f}, 1.575f, p.primary);
    const float by = 112.5f + 2 * (1 - open);
    stroke(s, {{{cx - 12.71f, by}, {cx - 4.24f, by - .5f}, {cx + 4.24f, by - .5f}, {cx + 12.71f, by}}}, .75f,
           p.primary);
}
} // namespace

std::optional<FaceDesign> faceDesign(std::string_view key) {
    constexpr std::string_view keys[]{"simple", "small-face",   "dog",     "image",
                                      "jitome", "deal-with-it", "relaxed", "stackchan-demo"};
    for (unsigned i = 0; i < std::size(keys); ++i)
        if (key == keys[i])
            return static_cast<FaceDesign>(i);
    return std::nullopt;
}

void drawFaceDesign(Surface s, FaceDesign design, Emotion emotion, float left, float right, float mouth,
                    Palette palette, FaceMotion motion) {
    left = std::clamp(left, 0.f, 1.f);
    right = std::clamp(right, 0.f, 1.f);
    mouth = std::clamp(mouth, 0.f, 1.f);
    const int dy = motion.breathOffset;
    switch (design) {
    case FaceDesign::imageAvatar:
        imageAvatar(s, emotion, left, right, mouth, dy);
        break;
    case FaceDesign::simple:
        drawFace(s, emotion, left, right, mouth, palette, motion);
        break;
    case FaceDesign::small:
        drawFaceEye(s, 96, 113 + dy, 4, true, emotion, left, motion.left, palette.primary);
        drawFaceEye(s, 152, 114 + dy, 4, false, emotion, right, motion.right, palette.primary);
        drawRectMouth(s, 124, 140 + dy, mouth, 20, 36, 3, 23, palette.primary);
        break;
    case FaceDesign::dog:
        dog(s, emotion, left, right, mouth, palette, motion);
        break;
    case FaceDesign::image:
        imageEye(s, 90, 93 + dy, left, motion.left, palette);
        imageEye(s, 230, 96 + dy, right, motion.right, palette);
        mask(s, 256 + 168 * 24 + 80 * int(std::round(mouth * 5)), 480, 80, 40, 120, 128 + dy,
             palette.primary);
        break;
    case FaceDesign::jitome: {
        jitomeEye(s, 102.5f + 4 / 1.5f, -1, left, motion.left, palette);
        jitomeEye(s, 217.5f - 4 / 1.5f, 1, right, motion.right, palette);
        const float h = (.9f + (.14f + .86f * mouth) * 12) * .67f * (1 + .05f * mouth);
        fillCurves(s, {{{154, 174}, {154, 174.5f - h}, {166, 174.5f - h}, {166, 174}}},
                   {{{166, 174}, {166, 174.5f + h}, {154, 174.5f + h}, {154, 174}}}, palette.primary);
        break;
    }
    case FaceDesign::sunglasses:
        sunglasses(s, dy);
        drawRectMouth(s, 160, 148 + dy, mouth, 50, 90, 8, 58, palette.primary);
        break;
    case FaceDesign::relaxed: {
        for (int i = 0; i < 2; ++i) {
            const float x = i ? 230 : 90, y = 89 + dy + (i ? 3 : 2), control = 107 + dy;
            stroke(s,
                   {{{x - 20, y},
                     {x - 6.667f, (y + 2 * control) / 3},
                     {x + 6.667f, (y + 2 * control) / 3},
                     {x + 20, y}}},
                   2.5f, palette.primary);
        }
        const float y = 154 + dy;
        stroke(s, {{{144, y}, {154.667f, y - 8}, {165.333f, y - 8}, {176, y}}}, 2, palette.primary);
        break;
    }
    }
}
} // namespace stackchan::expression
