#include "avatar3d.hpp"
#include "../examples/avatar3d/main/hands.hpp"
#include <cstdlib>
#include <cstring>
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
};

struct Renderer::Frame {
    uint16_t facePixels[320 * 240];
    face::Canvas canvas{facePixels, 320, 240};
    Layers* layers = nullptr;
    hands::Motion hands;
    ui::MenuState state;
    uint32_t revision = UINT32_MAX;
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

    Frame() {
        for (auto& layer : handLayers)
            layer.tile.init();
        state.wideFace = true;
        state.controls.manual = true;
    }

    ~Frame() { release(layers); }

    bool render(const Input& in, Touch touch) {
        const bool revisionChanged = revision != in.revision;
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
            if (!layers)
                return false;
        } else if (revisionChanged)
            release(layers);
        if (rotated) {
            layers->graphics.init(320, 240, layers->arena, sizeof(layers->arena));
            canvas.renderer = &layers->graphics;
        } else
            canvas.renderer = nullptr;
        // Clear only the previous and current face bounds on the monochrome path.
        // A full draw initializes the 320x240 bounds and clears any prior palette.
        const bool mono = in.palette.primary == 0xffff && in.palette.secondary == 0;
        if (hasOverlay) {
            for (int y = 0; y < 240; ++y) {
                auto& row = overlay[y];
                if (mono && row.left < row.right)
                    std::fill_n(facePixels + y * 320 + (40 + row.left), row.right - row.left, 0);
                row = {};
            }
        }
        hasOverlay = mono && square;
        canvas.draw(pose, previousMono && mono);
        previousMono = mono;
        if (rotated) {
            const auto stats = layers->graphics.getStats();
            if (stats.triDropped || stats.spanDropped) {
                canvas.renderer = nullptr;
                canvas.draw(pose);
            }
        }
        if (in.palette.primary != 0xffff || in.palette.secondary != 0)
            for (auto& pixel : facePixels)
                pixel = pixel ? in.palette.primary : in.palette.secondary;
        if (!square)
            return true;
        // Rasterize the rig directly into the middle 240 columns of the face.
        auto pixels = facePixels + 40;
        for (auto& eye : canvas.eyeAnchor) {
            eye.x = (eye.x - 40) * 2;
            eye.y *= 2;
        }
        canvas.pixels = pixels;
        auto* ink = mono ? overlay : nullptr;
        scene::paint(canvas, state, in.palette.secondary, 240, 320, ink);
        if (in.effect >= 0 && in.effect != state.gesture) {
            ui::MenuState fx{};
            fx.gesture = ui::Gesture(in.effect);
            fx.gestureStart = in.effectStart;
            fx.lastFrame = in.now;
            fx.wideFace = true;
            scene::paint(canvas, fx, in.palette.secondary, 240, 320, ink);
        }
        canvas.pixels = facePixels;
        hands.update(state, in.now);
        for (int side : {1 - hands.front, hands.front}) {
            auto h = hands.current[side];
            const auto& tracked = side ? in.tracked.right : in.tracked.left;
            if (tracked && unsigned(tracked->shape) < 5 && std::isfinite(tracked->rotation)) {
                h = {};
                h.visible = true;
                h.x = (tracked->position.x - 40) * 2 - hands::size;
                h.y = tracked->position.y * 2 - hands::size;
                h.roll = side ? -tracked->rotation : tracked->rotation;
                h.from = h.to = int(tracked->shape);
            }
            const float* curls = nullptr;
            if (mask & (1u << side)) {
                const auto& target = key.hands[side];
                h = {};
                h.visible = true;
                h.x = int(target.x * 2) - 80 - hands::size;
                h.y = int(target.y * 2) - hands::size;
                h.yaw = target.yaw;
                h.pitch = target.pitch;
                h.roll = side ? -target.roll : target.roll;
                curls = target.curl;
            }
            if (!h.visible)
                continue;
            auto& layer = handLayers[side];
            auto& tile = layer.tile;
            const bool dynamic = curls || state.gesture == ui::Demo;
            if (dynamic || !layer.matches(h)) {
                tile.draw<true>(side, h, nullptr, state, {}, nullptr, canvas.bookMask, 320, 40, curls);
                layer.last = h;
                layer.last.visible = !dynamic;
            }
            const int left = (h.x + (h.x > 0)) / 2, top = (h.y + (h.y > 0)) / 2;
            const int begin = std::max(0, -40 - left), end = std::min(tile.size, 280 - left);
            if (end <= begin)
                continue;
            const int first = std::max(0, -top), last = std::min(tile.size, 240 - top);
            if (first >= last)
                continue;
            const bool behindBook = state.gesture == ui::Book && !side;
            for (int j = first; j < last; ++j) {
                if (ink)
                    ink[top + j].include(left + begin, left + end);
                auto* dst = facePixels + (top + j) * 320 + (40 + left + begin);
                auto* src = tile.color + j * tile.size;
                for (int x = begin; x < end; ++x) {
                    const auto color = src[x];
                    if (color && !(behindBook && unsigned(left + x) < 480 &&
                                   canvas.bookMask.covers(left + x, top + j)))
                        dst[x - begin] = color;
                }
            }
        }
        return true;
    }
};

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
    const auto bounds = frame->previousMono ? frame->canvas.previous : face::Rect{0, 0, 320, 240};
    if (frame->previousMono) {
        if (band.stride == band.width)
            std::memset(band.pixels, 0, band.width * band.height * sizeof(uint16_t));
        else
            for (int y = 0; y < band.height; ++y)
                std::fill_n(band.pixels + y * band.stride, band.width, 0);
    }
    const int last = std::min(240, band.originY + band.height);
    for (int row = std::max(0, band.originY); row < last; ++row) {
        const bool face = row >= bounds.y && row < bounds.b;
        int left = face ? bounds.x : 320, right = face ? bounds.r : 0;
        if (frame->hasOverlay) {
            const auto& ink = frame->overlay[row];
            left = std::min(left, 40 + ink.left);
            right = std::max(right, 40 + ink.right);
        }
        left = std::max(band.originX, left);
        right = std::min(band.originX + band.width, right);
        if (left >= right)
            continue;
        auto* dst = band.pixels + (row - band.originY) * band.stride + (left - band.originX);
        std::memcpy(dst, frame->facePixels + row * 320 + left, (right - left) * sizeof(uint16_t));
    }
}
} // namespace stackchan::avatar3d
