#include "avatar3d.hpp"
#include "avatar3d/hands.hpp"
#include "../../../libraries/shapoui/shapoui.hpp"
#include <cstdlib>
#include <new>
#ifdef ESP_PLATFORM
#include <esp_heap_caps.h>
#include <esp_log.h>
#endif

namespace stackchan::avatar3d {
template <class T> static T* allocate() {
#ifdef ESP_PLATFORM
    void* memory = heap_caps_malloc(sizeof(T), MALLOC_CAP_8BIT | MALLOC_CAP_SPIRAM);
#else
    void* memory = std::malloc(sizeof(T));
#endif
    return memory ? new (memory) T : nullptr;
}

template <class T> static void release(T*& value) {
    if (!value)
        return;
    value->~T();
    std::free(value);
    value = nullptr;
}

int reactionScene(std::string_view hand, std::string_view prop) {
    if (!hand.empty() && !prop.empty())
        return -1;
    if (prop.empty()) {
        if (hand == "clap")
            return ui::Clap;
        if (hand == "thinking")
            return ui::Think;
        if (hand == "rock-paper-scissors")
            return ui::Janken;
        return -1;
    }
    constexpr std::string_view keys[] = {"sing",        "read-book",      "play-guitar",   "drink-mug",
                                         "play-bongos", "scratch-record", "type-keyboard", "pilot-joysticks",
                                         "turn-wheel",  "take-photo",     "whisk-bowl",    "paint-brush",
                                         "water-plant", "use-magnifier"};
    static_assert(sizeof(keys) / sizeof(keys[0]) == ui::Loupe - ui::Mic + 1);
    for (int i = 0; i <= ui::Loupe - ui::Mic; ++i)
        if (prop == keys[i])
            return ui::Mic + i;
    return -1;
}

int effectScene(std::string_view key) {
    if (key == "heart")
        return ui::Love;
    if (key == "angry")
        return ui::Angry;
    if (key == "tear")
        return ui::Cry;
    if (key == "sweat")
        return ui::Worried;
    if (key == "sleepy")
        return ui::Sleep;
    return -1;
}

struct Layers {
    uint8_t arena[460800];
    face::Graphics3D graphics;

    Layers() { graphics.init(320, 240, arena, sizeof(arena)); }
};

struct Renderer::Frame {
    enum Part { Face, Gesture, Effect, BackHand, FrontHand, PartCount };
    shapoui::Projection<PartCount> tree;
    uint16_t facePixels[320 * 240];
    face::Canvas canvas{facePixels, 320, 240};
    Layers* layers = nullptr;
    hands::Motion hands;
    ui::GestureState state;
    uint32_t revision = UINT32_MAX;
    int activeScene = -1;
    int reaction = -1;
    struct HandLayer {
        hands::HandTile<2> tile;
        hands::Placement last{};
        // Integer-pixel translation preserves coverage. Half-pixel changes do not.
        bool matches(const hands::Placement& h) const {
            return last.visible && !((last.x ^ h.x) & 1) && !((last.y ^ h.y) & 1) && last.yaw == h.yaw &&
                   last.pitch == h.pitch && last.roll == h.roll && last.from == h.from && last.to == h.to &&
                   last.mix == h.mix;
        }
    } handLayers[2];
    // Object coordinates start 40 pixels inside the 320-pixel surface.
    scene::InkRow overlay[240];
    bool hasOverlay = false;
    bool previousMono = false;

    struct SceneKey {
        uint32_t revision;
        bool curls;
        int gesture, reaction, effect, front;
        uint16_t fg, bg;
        face::Pose pose;
        hands::Placement hand[2];

        bool operator==(const SceneKey& b) const {
            if (curls || b.curls || revision != b.revision || gesture != b.gesture || reaction != b.reaction ||
                effect != b.effect || front != b.front || fg != b.fg || bg != b.bg)
                return false;
            const auto& p = pose;
            const auto& q = b.pose;
            if (p.x != q.x || p.y != q.y || p.z != q.z || p.yaw != q.yaw || p.pitch != q.pitch ||
                p.roll != q.roll || p.zoom != q.zoom || p.left != q.left || p.right != q.right ||
                p.mouth != q.mouth || p.brow != q.brow || p.strength != q.strength || p.smile != q.smile)
                return false;
            for (int i = 0; i < 2; ++i) {
                if (p.gazeX[i] != q.gazeX[i] || p.gazeY[i] != q.gazeY[i]) return false;
                const auto& a = hand[i];
                const auto& h = b.hand[i];
                if (a.visible != h.visible) return false;
                if (a.visible && (a.x != h.x || a.y != h.y || a.yaw != h.yaw || a.pitch != h.pitch ||
                                  a.roll != h.roll || a.from != h.from || a.to != h.to || a.mix != h.mix))
                    return false;
            }
            return true;
        }
    };
    shapoui::Viewport3D::Cache<SceneKey> cache;

    Frame() {
        for (auto& layer : handLayers)
            layer.tile.init();
        state.wideFace = true;
        state.controls.manual = true;
    }

    ~Frame() { release(layers); }

    bool render(const Input& in, Touch touch) {
        const bool revisionChanged = revision != in.revision || activeScene != in.scene;
        activeScene = in.scene;
        if (revisionChanged || reaction != in.reaction) {
            revision = in.revision;
            reaction = in.reaction;
            const int selected = reaction < 0 ? in.scene : reaction;
            state.cycling = selected == ui::Reset;
            state.gesture = state.cycling ? ui::Frown : ui::Gesture(selected);
            state.gestureStart = in.now;
            if (revisionChanged)
                state.controls = {};
            state.controls.manual = state.gesture != ui::Demo;
            hands = hands::Motion{};
        }
        state.lastFrame = in.now;
        state.advance(in.now);
        const int x = (touch.x - 40) * 2, y = touch.y * 2;
        bool grabbed = hands.handle(state, touch.count, x, y);
        uint32_t controlTime = state.gesture == ui::Demo ? in.now - state.gestureStart : in.now;
        auto pose = state.controls.update(controlTime, grabbed ? 0 : touch.count, x, y, (touch.x2 - 40) * 2,
                                          touch.y2 * 2);
        pose.y += -face::breath(controlTime % 12000) - in.motion.breathOffset;
        for (int i = 0; i < 2; i++) {
            auto gaze = i ? in.motion.right : in.motion.left;
            pose.gazeX[i] = roundf(2 * std::clamp(gaze.x, -1.f, 1.f));
            pose.gazeY[i] = roundf(2 * std::clamp(gaze.y, -1.f, 1.f));
        }
        if (in.turn) {
            float angle = float((in.now - state.gestureStart) % 3600) * .00174532925f;
            pose.yaw = .43f * sinf(angle);
            pose.pitch = .25f * sinf(2 * angle);
        }
        pose.left = in.left;
        pose.right = in.right;
        pose.mouth = in.mouth;
        pose.smile = in.emotion == Emotion::happy;
        if (in.emotion == Emotion::angry || in.emotion == Emotion::sad || in.emotion == Emotion::doubtful) {
            pose.brow = in.emotion == Emotion::angry ? 2 : in.emotion == Emotion::sad ? 3 : 1;
            pose.strength = 1;
        }
        if (in.emotion == Emotion::sleepy) {
            pose.left *= .5f;
            pose.right *= .5f;
        }
        if (reaction < 0)
            state.applyExpression(pose, in.now - state.gestureStart);
        if (in.speaking || in.mouth > 0)
            pose.mouth = in.mouth;
        sc_visual_key key;
        const bool animated = in.visual && in.visual->sample(in.clockMs, key);
        const unsigned mask = animated ? in.visual->animation.hands_mask : 0;
        if (animated) {
            pose.x += key.x;
            pose.y += key.y;
            pose.z += key.z;
            pose.yaw += key.yaw;
            pose.pitch += key.pitch;
            pose.roll += key.roll;
            pose.zoom *= key.scale;
        }
        const bool square =
            mask || state.gesture != ui::None || in.effect >= 0 || in.tracked.left || in.tracked.right;
        bool rotated = pose.yaw || pose.pitch || pose.roll;
        if (rotated) {
            if (!layers)
                layers = allocate<Layers>();
            if (!layers || !layers->graphics.isInitialized())
                return false;
            canvas.renderer = &layers->graphics;
        } else {
            if (revisionChanged)
                release(layers);
            canvas.renderer = nullptr;
        }
        // Clear only the previous and current face bounds on the monochrome path.
        // A full draw initializes the 320x240 bounds and clears any prior palette.
        const bool mono = in.palette.primary == 0xffff && in.palette.secondary == 0;
        // Both hands are siblings of the square stage: they can extend into its side margins.
        constexpr shapoui::Rect screen{0, 0, 320, 240};
        constexpr shapoui::Rect stage{40, 0, 240, 240};
        const bool extra = in.effect >= 0 && in.effect != state.gesture;
        hands::Placement placements[2];
        if (square) {
            hands.update(state, in.now);
            for (int side = 0; side < 2; ++side) {
                placements[side] = hands.current[side];
                auto& h = placements[side];
                const auto& tracked = side ? in.tracked.right : in.tracked.left;
                if (tracked && unsigned(tracked->shape) < 5 && std::isfinite(tracked->rotation)) {
                    h = {};
                    h.visible = true;
                    h.x = (tracked->position.x - 40) * 2 - hands::size;
                    h.y = tracked->position.y * 2 - hands::size;
                    h.roll = side ? -tracked->rotation : tracked->rotation;
                    h.from = h.to = int(tracked->shape);
                }
                if (mask & (1u << side)) {
                    const auto& target = key.hands[side];
                    h = {};
                    h.visible = true;
                    h.x = int(target.x * 2) - 80 - hands::size;
                    h.y = int(target.y * 2) - hands::size;
                    h.yaw = target.yaw;
                    h.pitch = target.pitch;
                    h.roll = side ? -target.roll : target.roll;
                }
            }
        }
        // Sample even on cache hits: touch, gesture transitions and visual tracks
        // must keep advancing. Procedural props and finger curls have extra inputs.
        const SceneKey keyNow{revision, mask != 0, state.gesture, reaction, in.effect, int(hands.front),
                              in.palette.primary, in.palette.secondary, pose, {placements[0], placements[1]}};
        const bool procedural = mask || state.gesture >= ui::Angry || state.gesture == ui::Demo || in.effect >= 0;
        if (!revisionChanged && !procedural && cache.reuse(keyNow)) return true;
        if (hasOverlay) {
            for (int y = 0; y < 240; ++y) {
                auto& row = overlay[y];
                if (mono && row.left < row.right)
                    std::fill_n(facePixels + y * 320 + (40 + row.left), row.right - row.left, 0);
                row = {};
            }
        }
        hasOverlay = square;
        const auto sideOf = [&](unsigned part) { return part == FrontHand ? hands.front : 1 - hands.front; };
        const unsigned count = square ? PartCount : 1;
        if (!tree.layout(screen, count, [&](unsigned part) -> shapoui::Node {
                if (part == Face)
                    return {0, screen, true};
                if (part == Gesture)
                    return {Face + 1, stage, true};
                if (part == Effect)
                    return {Gesture + 1, {0, 0, extra ? stage.w : 0, stage.h}, true};
                const auto& h = placements[sideOf(part)];
                const int x = stage.x + (h.x + (h.x > 0)) / 2, y = (h.y + (h.y > 0)) / 2;
                constexpr int size = hands::HandTile<2>::size;
                return {Face + 1, {x, y, h.visible ? size : 0, size}, true};
            }))
            return false;

        // Composite once into the retained face image. LCD bands read it without advancing motion.
        auto* ink = square ? overlay : nullptr;
        tree.paint({facePixels, screen.w, screen.h, screen.w, 0, 0},
                   [&](unsigned part, shapoui::Band band, shapoui::Rect bounds) {
            switch (part) {
            case Face:
                paintFace(pose, mono, in.palette);
                break;
            case Gesture:
                for (auto& eye : canvas.eyeAnchor) {
                    eye.x = (eye.x - bounds.x) * 2;
                    eye.y = (eye.y - bounds.y) * 2;
                }
                scene::paint(canvas, state, in.palette.secondary,
                             {band.pixels, nullptr, band.height, band.stride, ink});
                break;
            case Effect: {
                ui::GestureState fx{};
                fx.gesture = ui::Gesture(in.effect);
                fx.gestureStart = in.effectStart;
                fx.lastFrame = in.now;
                fx.wideFace = true;
                scene::paint(canvas, fx, in.palette.secondary,
                             {band.pixels, nullptr, band.height, band.stride, ink});
                break;
            }
            case BackHand:
            case FrontHand: {
                const int side = sideOf(part);
                const float* curls = mask & (1u << side) ? key.hands[side].curl : nullptr;
                paintHand(side, placements[side], curls, band, bounds, ink);
                break;
            }
            }
        });
        const auto r = canvas.projected;
        shapoui::Rect bounds{r.x, r.y, r.r - r.x, r.b - r.y};
        if (square) {
            for (int y = 0; y < 240; ++y) {
                const auto row = overlay[y];
                if (row.left < row.right)
                    bounds.include({40 + row.left, y, row.right - row.left, 1});
            }
        }
        if (cache.valid && cache.previous.bg != in.palette.secondary) cache.valid = false;
        cache.publish(keyNow, screen, bounds);
        return true;
    }

    void paintFace(const face::Pose& pose, bool mono, expression::Palette palette) {
        canvas.draw(pose, previousMono && mono);
        previousMono = mono;
        if (canvas.renderer) {
            const auto stats = layers->graphics.getStats();
            if (stats.triDropped || stats.spanDropped) {
                canvas.renderer = nullptr;
                canvas.draw(pose);
            }
        }
        if (!mono)
            for (auto& pixel : facePixels)
                pixel = pixel ? palette.primary : palette.secondary;
    }

    void paintHand(int side, const hands::Placement& h, const float* curls, shapoui::Band band,
                   shapoui::Rect bounds, scene::InkRow* ink) {
        auto& layer = handLayers[side];
        auto& tile = layer.tile;
        const bool dynamic = curls || state.gesture == ui::Demo;
        if (dynamic || !layer.matches(h)) {
            tile.draw(side, h, state, curls);
            layer.last = h;
            layer.last.visible = !dynamic;
        }
        const int left = band.originX - tree.bounds[Gesture].x;
        const int srcX = band.originX - bounds.x, srcY = band.originY - bounds.y;
        const bool behindBook = state.gesture == ui::Book && !side;
        for (int row = 0; row < band.height; ++row) {
            const int y = band.originY + row;
            if (ink)
                ink[y].include(left, left + band.width);
            auto* dst = band.pixels + row * band.stride;
            const auto* src = tile.color + (srcY + row) * tile.size + srcX;
            for (int x = 0; x < band.width; ++x) {
                const auto color = src[x];
                if (color && !(behindBook && unsigned(left + x) < 480 && canvas.bookMask.covers(left + x, y)))
                    dst[x] = color;
            }
        }
    }
};

shapoui::Rect Renderer::damage() const {
    return frame ? frame->cache.dirty : shapoui::Rect{};
}

size_t Renderer::storage() const {
    return frame ? sizeof(Frame) + (frame->layers ? sizeof(Layers) : 0) : 0;
}

Renderer::~Renderer() {
    release(frame);
}

bool Renderer::prepare(const Input& in, Touch touch) {
    if (in.scene < 0 || in.scene > ui::Reset) {
        release(frame);
        return false;
    }
    if (in.revision && failedRevision == in.revision)
        return false;
    if (!frame)
        frame = allocate<Frame>();
    if (frame && frame->render(in, touch))
        return true;
    release(frame);
    failedRevision = in.revision;
#ifdef ESP_PLATFORM
    ESP_LOGW("avatar3d", "No PSRAM for scene, using classic face");
#endif
    return false;
}

void Renderer::draw(expression::Surface band) const {
    const auto bounds = frame->canvas.previous;
    for (int y = 0; y < band.height; ++y) {
        auto* dst = band.pixels + y * band.stride;
        if (frame->previousMono)
            std::fill_n(dst, band.width, 0);
        const int row = band.originY + y;
        auto ink = frame->overlay[row];
        if (row >= bounds.y && row < bounds.b)
            ink.include(bounds.x - 40, bounds.r - 40);
        const int left = std::max(band.originX, 40 + ink.left);
        const int right = std::min(band.originX + band.width, 40 + ink.right);
        if (left < right)
            std::copy_n(frame->facePixels + row * 320 + left, right - left, dst + (left - band.originX));
    }
}
} // namespace stackchan::avatar3d
