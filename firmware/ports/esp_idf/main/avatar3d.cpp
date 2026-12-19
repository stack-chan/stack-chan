#include "avatar3d.hpp"
#include "../examples/avatar3d/main/hands.hpp"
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

struct Layers {
    uint16_t arenaAndPixels[480 * 480];
    face::Graphics3D graphics;
    hands::Tile tile;
    Layers() { tile.init(); }
};

struct Renderer::Frame {
    uint16_t facePixels[320 * 240];
    face::Canvas canvas{facePixels, 320, 240};
    Layers* layers = nullptr;
    hands::Motion hands;
    ui::MenuState state;
    uint32_t revision = UINT32_MAX;
    bool square = false;

    Frame() {
        state.wideFace = true;
        state.controls.manual = true;
    }

    ~Frame() { release(layers); }

    void expandCenterSquare(uint16_t* pixels) const {
        for (int row = 0; row < 240; row++) {
            auto dest = pixels + 960 * row;
            auto src = facePixels + 320 * row + 40;
            for (int i = 0; i < 240; i++)
                dest[2 * i] = dest[2 * i + 1] = src[i];
            std::copy_n(dest, 480, dest + 480);
        }
    }

    bool render(const Input& in, Touch touch) {
        const bool revisionChanged = revision != in.revision;
        if (revisionChanged) {
            revision = in.revision;
            state.cycling = in.scene == ui::Reset;
            state.gesture = state.cycling ? ui::Frown : ui::Gesture(in.scene);
            state.gestureStart = in.now;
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
        state.applyExpression(pose, in.now - state.gestureStart);
        if (in.speaking || in.mouth > 0)
            pose.mouth = in.mouth;
        square = state.gesture != ui::None;
        bool rotated = pose.yaw || pose.pitch || pose.roll;
        if (square || rotated) {
            if (!layers)
                layers = allocate<Layers>();
            if (!layers)
                return false;
        } else if (revisionChanged)
            release(layers);
        if (rotated) {
            layers->graphics.init(320, 240, layers->arenaAndPixels, sizeof(layers->arenaAndPixels));
            canvas.renderer = &layers->graphics;
        } else
            canvas.renderer = nullptr;
        canvas.draw(pose);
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
        auto pixels = layers->arenaAndPixels;
        auto& tile = layers->tile;
        expandCenterSquare(pixels);
        for (auto& eye : canvas.eyeAnchor) {
            eye.x = (eye.x - 40) * 2;
            eye.y *= 2;
        }
        canvas.pixels = pixels;
        scene::paint(canvas, state, in.palette.secondary);
        canvas.pixels = facePixels;
        hands.update(state, in.now);
        for (int side : {1 - hands.front, hands.front}) {
            auto h = hands.current[side];
            if (!h.visible)
                continue;
            tile.draw(side, h, pixels, state, {}, nullptr, canvas.bookMask);
            for (int j = 0; j < hands::size; j++)
                std::copy_n(tile.color + j * hands::size, hands::size, pixels + (h.y + j) * 480 + h.x);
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
    for (int y = 0; y < band.height; y++) {
        int row = band.originY + y;
        auto dst = band.pixels + y * band.stride;
        auto src = frame->facePixels + row * 320;
        std::copy_n(src + band.originX, band.width, dst);
        if (!frame->square)
            continue;
        int end = std::min(280, band.originX + band.width);
        for (int col = std::max(40, band.originX); col < end; col++)
            dst[col - band.originX] = frame->layers->arenaAndPixels[row * 960 + 2 * (col - 40)];
    }
}
} // namespace stackchan::avatar3d
