#include "face_parts.hpp"
#include "stackchan/expression.hpp"

#include <algorithm>
#include <cmath>

namespace stackchan::expression {
extern "C" const uint8_t _binary_sprites_bin_start[];
namespace {
constexpr auto spriteData=_binary_sprites_bin_start;

struct Sprite {
    unsigned offset;
    int w, h;
};
struct DrawerIcon {
    std::string_view name;
    Sprite sprite;
};
struct PropStep {
    Sprite sprite;
    unsigned endMs;
};
struct Prop {
    std::string_view name;
    Point position;
    uint16_t colors[3];
    const PropStep *steps;
    int count;
};
struct Icon {
    int x, y, w, h;
};
struct PoseStep {
    Icon icon;
    int dx, top, alpha;
};
struct IconPose {
    std::string_view name;
    int x, y, w, h, spread;
    bool once;
    const PoseStep *steps;
    unsigned count;
};
#include "sprites.inc"
#include "music_notes.inc"

unsigned read16(const uint8_t *p) { return p[0] | (unsigned(p[1]) << 8); }

void drawMask(Surface s, Sprite sprite, int x, int y, const uint16_t *colors) {
    x -= s.originX;
    y -= s.originY;
    if (x >= s.width || x + sprite.w <= 0)
        return;
    const auto *index = spriteData + sprite.offset;
    const auto *rows = index + (sprite.h + 1) * 2;
    for (int row = std::max(0, -y); row < std::min(sprite.h, s.height - y); ++row) {
        const auto *end = rows + read16(index + (row + 1) * 2);
        auto *line = s.pixels + (y + row) * s.stride;
        for (const auto *span = rows + read16(index + row * 2); span < end; span += 3) {
            int start = x + span[0];
            int left = std::max(0, start), right = std::min(start + span[1], s.width);
            if (left < right)
                std::fill(line + left, line + right, colors[span[2] - 1]);
        }
    }
}

uint16_t blend(uint16_t src, uint16_t dst, int alpha) {
    if (alpha == 255)
        return src;
    auto channel = [&](int shift, int mask) {
        int a = (src >> shift) & mask, b = (dst >> shift) & mask;
        return ((a * alpha + b * (255 - alpha) + 127) / 255) << shift;
    };
    return channel(11, 31) | channel(5, 63) | channel(0, 31);
}

void drawIcon(Surface s, Icon icon, int x, int y, int alpha, int left, int top, int w, int h) {
    int minX = std::max({s.originX, left, x}), maxX = std::min({s.originX + s.width, left + w, x + icon.w});
    int minY = std::max({s.originY, top, y}), maxY = std::min({s.originY + s.height, top + h, y + icon.h});
    if (!alpha || minX >= maxX || minY >= maxY)
        return;
    for (int py = minY; py < maxY; ++py) {
        auto *dst = s.pixels + (py - s.originY) * s.stride + minX - s.originX;
        const auto *pixel =
            spriteData + iconOffset + 3 * ((icon.y + py - y) * iconStride + icon.x + minX - x);
        for (int px = minX; px < maxX; ++px, ++dst, pixel += 3) {
            if (pixel[2])
                *dst = blend(read16(pixel), *dst, (pixel[2] * alpha + 127) / 255);
        }
    }
}

constexpr float eighthTurn = 0.7853981633974483f;
} // namespace

int handSprite(const HandState& pose, bool left) {
    if (!std::isfinite(pose.rotation) || unsigned(pose.shape) > unsigned(HandShape::sideOpen))
        return -1;
    float octants = std::fmod(pose.rotation / eighthTurn, 8.0f);
    int column = (int(std::floor(octants + 0.5f)) + 8) % 8;
    int row = int(pose.shape) + (left ? 5 : 0);
    return row * 8 + column;
}

void drawHandSprite(Surface s, int sprite, int x, int y, Palette palette) {
    if (unsigned(sprite) >= std::size(hands)) return;
    uint16_t colors[]{palette.primary, palette.secondary};
    drawMask(s, hands[sprite], x, y, colors);
}

namespace {
struct GestureFrame {
    HandShape shape;
    int x, y;
    float leftOctant;
    unsigned hold, transition;
};
constexpr GestureFrame rps[] = {{HandShape::fist, 48, 150, 1, 520, 380},
                                {HandShape::peace, 48, 142, 1, 620, 420},
                                {HandShape::open, 48, 141, 1, 620, 420}};
constexpr GestureFrame clap[] = {{HandShape::sideOpen, 108, 193, -1, 90, 150},
                                 {HandShape::sideOpen, 124, 193, 0, 50, 120}};
constexpr GestureFrame think[] = {{HandShape::point, 114, 168, 1, 720, 620},
                                  {HandShape::point, 120, 172, 1, 820, 620}};

template <size_t N>
HandPairState gesture(const GestureFrame (&frames)[N], uint32_t elapsed, bool left) {
    unsigned period = 0;
    for (const auto &frame : frames)
        period += frame.hold + frame.transition;
    unsigned phase = elapsed % period;
    for (size_t i = 0; i < N; ++i) {
        const auto &start = frames[i];
        const auto &end = frames[(i + 1) % N];
        unsigned duration = start.hold + end.transition;
        if (phase >= duration) {
            phase -= duration;
            continue;
        }
        bool moving = phase >= start.hold;
        float t = moving ? float(phase - start.hold) / end.transition : 0;
        float eased = t < 0.5f ? 2 * t * t : 1 - 2 * (1 - t) * (1 - t);
        auto interpolate = [&](float a, float b) { return a + (b - a) * eased; };
        int16_t x = std::lround(interpolate(start.x, end.x)), y = std::lround(interpolate(start.y, end.y));
        float rotation = interpolate(start.leftOctant, end.leftOctant) * eighthTurn;
        auto shape = moving ? end.shape : start.shape;
        HandPairState poses;
        if (left)
            poses.left = HandState{shape, {x, y}, rotation};
        poses.right = HandState{shape, {static_cast<int16_t>(320 - x), y}, -rotation};
        return poses;
    }
    return {};
}
} // namespace

namespace {
float bounded(float value, float low, float high) {
    return std::isfinite(value) ? std::clamp(value, low, high) : low;
}

} // namespace

void drawFaceEye(Surface s, int cx, int cy, int radius, bool left, Emotion emotion, float open, EyeGaze gaze,
             uint16_t color) {
    const int lidSize = radius == 4 ? 12 : 24;
    int irisX = cx + std::lround(2 * bounded(gaze.x, -1, 1));
    int irisY = cy + std::lround(2 * bounded(gaze.y, -1, 1));
    float closed = lidSize * (12 - std::lround(12 * bounded(open, 0, 1))) / 12.f;
    float h1 = closed, h2 = closed;
    int lowerEdge = lidSize;
    switch (emotion) {
    case Emotion::sad:
    case Emotion::angry:
        h1 = (lidSize + closed) / 2;
        if (left != (emotion == Emotion::sad))
            std::swap(h1, h2);
        break;
    case Emotion::sleepy:
        h1 = h2 = (lidSize + closed) / 2;
        break;
    case Emotion::happy:
        h1 = h2 = closed * .6f;
        lowerEdge = std::lround(lidSize * .6f);
        break;
    default:
        break;
    }
    int x0 = std::max(s.originX, irisX - radius), x1 = std::min(s.originX + s.width, irisX + radius);
    int y0 = std::max(s.originY, irisY - radius), y1 = std::min(s.originY + s.height, irisY + radius);
    for (int y = y0; y < y1; ++y) {
        float dy = y + 0.5f - irisY;
        float row = y + 0.5f - (cy - lidSize / 2);
        if (row >= lowerEdge)
            continue;
        for (int x = x0; x < x1; ++x) {
            float dx = x + 0.5f - irisX;
            float lid = h1 + (h2 - h1) * (x + 0.5f - (cx - lidSize / 2)) / lidSize;
            if (row >= lid && dx * dx + dy * dy <= radius * radius)
                s.pixels[(y - s.originY) * s.stride + x - s.originX] = color;
        }
    }
}
EffectRect mouthBounds(int cx, int cy, float mouthOpen, int minWidth, int maxWidth,
                   int minHeight, int maxHeight) {
    float open = bounded(mouthOpen, 0, 1);
    float w = maxWidth + (minWidth - maxWidth) * open;
    float h = minHeight + (maxHeight - minHeight) * open;
    int left = cx - maxWidth / 2 + std::lround((maxWidth - w) / 2);
    int top = cy - maxHeight / 2 + std::lround((maxHeight - h) / 2);
    return {int16_t(left), int16_t(top), int16_t(std::lround(w)), int16_t(std::lround(h))};
}

void drawRectMouth(Surface s, int cx, int cy, float mouthOpen, int minWidth, int maxWidth,
                   int minHeight, int maxHeight, uint16_t color) {
    const auto box = mouthBounds(cx, cy, mouthOpen, minWidth, maxWidth, minHeight, maxHeight);
    const int top = box.top;
    int x0 = std::max(int(box.left), s.originX), x1 = std::min(box.left + box.width, s.originX + s.width);
    if (x0 >= x1)
        return;
    int y1 = std::min(top + box.height, s.originY + s.height);
    for (int y = std::max(top, s.originY); y < y1; ++y) {
        auto *row = s.pixels + (y - s.originY) * s.stride;
        std::fill(row + x0 - s.originX, row + x1 - s.originX, color);
    }
}

void drawFace(Surface s, Emotion emotion, float leftOpen, float rightOpen, float mouthOpen, Palette palette,
              FaceMotion motion) {
    int offset = motion.breathOffset;
    drawFaceEye(s, 90, 93 + offset, 8, true, emotion, leftOpen, motion.left, palette.primary);
    drawFaceEye(s, 230, 96 + offset, 8, false, emotion, rightOpen, motion.right, palette.primary);
    drawRectMouth(s, 160, 148 + offset, mouthOpen, 50, 90, 8, 58, palette.primary);
}

bool hasDrawerIcon(std::string_view name) {
    for (const auto& icon : drawerIcons)
        if (icon.name == name)
            return true;
    return false;
}
bool drawDrawerIcon(Surface s, std::string_view name, Point topLeft, bool enabled) {
    return drawDrawerIcon(s, name, topLeft, enabled, 0xffff);
}
bool drawDrawerIcon(Surface s, std::string_view name, Point topLeft, bool enabled, uint16_t ink) {
    constexpr auto rgb = [](unsigned value) -> uint16_t {
        return ((value >> 8) & 0xf800) | ((value >> 5) & 0x7e0) | ((value >> 3) & 31);
    };
    uint16_t colors[]{enabled ? ink : rgb(0xb8c0c8),
                      rgb(0x101214),
                      rgb(0x42bde8),
                      rgb(0xef6262),
                      rgb(0x42bde8),
                      rgb(0x42c878),
                      rgb(0xf0b44c)};
    for (const auto &icon : drawerIcons)
        if (icon.name == name) {
            drawMask(s, icon.sprite, topLeft.x, topLeft.y, colors);
            return true;
        }
    return false;
}

void drawHandPose(Surface s, const HandPairState &pair, Palette palette) {
    auto draw = [&](const HandState& pose, bool left) {
        drawHandSprite(s, handSprite(pose, left), pose.position.x - 44, pose.position.y - 44, palette);
    };
    if (pair.left) draw(*pair.left, true);
    if (pair.right) draw(*pair.right, false);
}

HandPairState sampleHands(std::string_view name, uint32_t ms) {
    if (name == "rock-paper-scissors") return gesture(rps, ms, true);
    if (name == "clap") return gesture(clap, ms, true);
    if (name == "thinking") return gesture(think, ms, false);
    return {};
}

bool drawHandAnimation(Surface s, std::string_view name, uint32_t ms, Palette palette) {
    const auto poses = sampleHands(name, ms);
    drawHandPose(s, poses, palette);
    return poses.left || poses.right || name == "none";
}

bool drawHandProp(Surface s, std::string_view name, uint32_t ms, Palette palette,
                  std::optional<Point> position) {
    for (const auto &prop : props) {
        if (name != prop.name)
            continue;
        auto p = position.value_or(prop.position);
        auto time = ms % prop.steps[prop.count - 1].endMs;
        const auto *frame = prop.steps;
        while (time >= frame->endMs)
            ++frame;
        uint16_t colors[]{prop.colors[0], prop.colors[1], prop.colors[2], palette.primary, palette.secondary};
        drawMask(s, frame->sprite, p.x, p.y, colors);
        return true;
    }
    return false;
}

bool drawEmoticon(Surface s, std::string_view name, uint32_t ms, uint16_t primary) {
    return drawEmoticon(s, name, ms, primary, {});
}
bool hasEmoticon(std::string_view name) {
    for (const auto& pose : iconPoses)
        if (name == pose.name)
            return true;
    return name == "music-notes" || name == "sleepy" || name == "tear" || name == "sweat";
}
bool drawEmoticon(Surface s, std::string_view name, uint32_t ms, uint16_t primary,
                  std::optional<EffectRect> bounds) {
    if (bounds) {
        if (!bounds->valid())
            return false;
        const int x = std::max(s.originX, int(bounds->left)), y = std::max(s.originY, int(bounds->top));
        const int right = std::min(s.originX + s.width, int(bounds->left) + bounds->width);
        const int bottom = std::min(s.originY + s.height, int(bounds->top) + bounds->height);
        if (right <= x || bottom <= y)
            return hasEmoticon(name);
        s = {s.pixels + (y - s.originY) * s.stride + x - s.originX, right - x, bottom - y, s.stride, x, y};
    }
    if (name == "music-notes") {
        const unsigned tick = ms / 150 * 150 % 1800;
        auto note = [&](int x, int y, unsigned offset, int variant) {
            if (bounds) {
                x = bounds->left + x * bounds->width / 320;
                y = bounds->top + y * bounds->height / 240;
            }
            const unsigned time = (tick + offset) % 1800;
            if (time >= 1200)
                return;
            const float progress = time / 1200.f;
            const int rise =
                std::lround((bounds ? 30.f * bounds->height / 240 : 30.f) * progress * (2 - progress));
            const int top = y - rise;
            const int opacity = std::lround(255 * (1 - progress));
            const auto* mask = musicNotes[variant - 1];
            for (int py = std::max(top, s.originY); py < std::min(top + 32, s.originY + s.height); ++py)
                for (int px = std::max(x, s.originX); px < std::min(x + 32, s.originX + s.width); ++px) {
                    auto& pixel = s.pixels[(py - s.originY) * s.stride + px - s.originX];
                    pixel = blend(primary, pixel, (mask[(py-top)*32 + px-x] * opacity + 127) / 255);
                }
        };
        note(12, 72, 0, 2);
        note(276, 104, 900, 1);
        return true;
    }
    for (const auto &pose : iconPoses) {
        if (name != pose.name)
            continue;
        unsigned tick = ms / 64;
        const auto &step = pose.steps[pose.once ? std::min(tick, pose.count - 1) : tick % pose.count];
        const int left = bounds ? bounds->left : pose.x, top = bounds ? bounds->top : pose.y;
        const int width = bounds ? bounds->width : pose.w, height = bounds ? bounds->height : pose.h;
        int x = left + (width - step.icon.w) / 2 + step.dx;
        auto draw = [&](int dx) {
            drawIcon(s, step.icon, x + dx, top + step.top + (height - pose.h) / 2, step.alpha, left, top,
                     width, height);
        };
        draw(-pose.spread);
        if (pose.spread)
            draw(pose.spread);
        return true;
    }
    bool bubble = name == "sleepy", tear = name == "tear";
    if (!bubble && !tear && name != "sweat")
        return false;
    unsigned period = bubble ? 1450 : tear ? 1080 : 1280;
    int x = bubble ? 16 : tear ? 60 : 8, y = bubble ? 8 : tear ? 96 : 50;
    int w = bubble ? 60 : tear ? 200 : 64, h = bubble ? 68 : tear ? 66 : 76;
    if (bounds) {
        x = bounds->left;
        y = bounds->top;
        w = bounds->width;
        h = bounds->height;
    }
    for (int i = 0; i < 2; ++i) {
        float p = float((ms % period + i * period / 2) % period) / period;
        int direction = i ? 1 : -1;
        Icon icon;
        float cx, cy;
        if (bubble) {
            if (p >= 0.91f)
                continue;
            float t = std::min(1.f, p / 0.8f);
            icon = p < 0.8f ? icon_sleepyBubble : icon_sleepyPop;
            cx = w / 2 + direction * (3 + 24 * t * (1 - t));
            cy = h - 13 - (h - 26) * t;
        } else if (tear) {
            if (p >= 0.9f)
                continue;
            float t = std::min(1.f, p / 0.76f);
            icon = p >= 0.76f ? icon_tearSplash : p >= 0.1375f ? icon_tear : icon_smallTear;
            cx = w * (i ? .85f : .15f) + direction * (2 + 5 * t * t);
            cy = 14 + (h - 30) * t * t;
        } else {
            if (p >= 0.9f)
                continue;
            float t = p / .9f;
            icon = p >= .2975f ? icon_sweat : icon_smallSweat;
            cx = w * (i ? .5f : .2f);
            cy = 6 + (h - icon_sweat.h - 10) * t * t + icon.h / 2;
        }
        drawIcon(s, icon, x + std::lround(cx - icon.w / 2.f), y + std::lround(cy - icon.h / 2.f), 255, x, y,
                 w, h);
    }
    return true;
}

} // namespace stackchan::expression
