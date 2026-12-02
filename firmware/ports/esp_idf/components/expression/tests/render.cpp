#include "stackchan/expression.hpp"
#include <algorithm>
#include <array>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>

using namespace stackchan::expression;

int main(int argc, char **argv) {
    constexpr int width = 320, height = 240;
    using Frame = std::array<uint16_t, width * height>;
    Frame actual{}, tiled{};
    Surface surface{actual.data(), width, height, width};
    if (argc >= 2) {
        if (argc == 3 && std::string_view(argv[2]) == "icons") {
            actual.fill(0x1082);
            const char *names[]{"apps",     "back", "camera",     "check",   "close",   "clock",
                                "language", "menu", "microphone", "offline", "palette", "play",
                                "retry",    "scan", "settings",   "volume",  "wifi"};
            for (int i = 0; i < 17; ++i)
                for (int row = 0; row < 2; ++row) {
                    Point position{int16_t(16 + i % 8 * 36), int16_t(8 + i / 8 * 36 + row * 112)};
                    assert(drawDrawerIcon(surface, names[i], position, row == 0));
                }
        } else
            drawHandProp(surface, "play-bongos", 160);
        FILE *output = std::fopen(argv[1], "wb");
        assert(output);
        assert(std::fwrite(actual.data(), sizeof(actual), 1, output) == 1);
        return std::fclose(output);
    }
    auto draw = [](Surface s, unsigned time) {
        drawFace(s, stackchan::Emotion::angry, 1.f, .6f, .3f);
        assert(drawHandAnimation(s, "clap", time));
        assert(drawHandProp(s, "sing", time));
        assert(drawEmoticon(s, "listening", time));
    };
    draw(surface, 211);
    for (int y = 0; y < height; y += 8) {
        draw(Surface{tiled.data() + width * y, width, 8, width, 0, y}, 211);
    }
    assert(tiled == actual);
    Frame previous = actual;
    actual.fill(0);
    draw(surface, 0);
    assert(previous != actual);
    for (const char *name : {"sing", "read-book", "play-guitar", "drink-mug", "play-bongos", "scratch-record",
                             "type-keyboard", "pilot-joysticks", "turn-wheel", "take-photo", "whisk-bowl",
                             "paint-brush", "water-plant", "use-magnifier"}) {
        actual.fill(0);
        assert(drawHandProp(surface, name, 0));
        assert(std::any_of(actual.begin(), actual.end(), [](uint16_t pixel) { return pixel != 0; }));
    }
    for (const char *name : {"heart", "angry", "sweat", "tear", "sleepy", "gloom", "thinking", "idea",
                             "listening", "surprised", "blush", "shiver"}) {
        actual.fill(0);
        assert(drawEmoticon(surface, name, 0));
        assert(std::any_of(actual.begin(), actual.end(), [](uint16_t pixel) { return pixel != 0; }));
    }
    actual.fill(0);
    assert(drawEmoticon(surface, "surprised", 640));
    assert((actual == Frame{}));
    assert(!drawHandAnimation(surface, "missing", 0));
    assert(!drawEmoticon(surface, "missing", 0));
    const EffectRect region{10, 20, 50, 60};
    bool animated = false;
    for (unsigned t = 0; t < 1450; t += 100) {
        actual.fill(0);
        assert(drawEmoticon(surface, "sleepy", t, 0xffff, region));
        bool visible = false;
        for (int y = 0; y < height; ++y)
            for (int x = 0; x < width; ++x)
                if (actual[y * width + x]) {
                    assert(x >= 10 && x < 60 && y >= 20 && y < 80);
                    visible = true;
                }
        assert(visible);
        if (t && actual != tiled)
            animated = true;
        tiled = actual;
        actual.fill(0);
        for (int y = 0; y < height; y += 8)
            assert(drawEmoticon({actual.data() + y * width, width, 8, width, 0, y}, "sleepy", t, 0xffff,
                                region));
        assert(actual == tiled);
    }
    assert(animated);
    assert(!drawEmoticon(surface, "sleepy", 0, 0xffff, EffectRect{-1, 0, 10, 10}));
    assert(!drawEmoticon(surface, "sleepy", 0, 0xffff, EffectRect{310, 0, 20, 5}));
    assert(!drawEmoticon(surface, "sleepy", 0, 0xffff, EffectRect{0, 0, 0, 10}));
    assert(!drawHandProp(surface, "missing", 0));
    using stackchan::Emotion;
    auto face = [&](Emotion emotion, float open) {
        actual.fill(0);
        drawFace(surface, emotion, open, open, 0);
        return std::count(actual.begin(), actual.end(), uint16_t(0xffff));
    };
    auto neutral = face(Emotion::neutral, 1);
    assert(face(Emotion::doubtful, 1) == neutral && face(Emotion::cold, 1) == neutral &&
           face(Emotion::hot, 1) == neutral);
    assert(face(Emotion::sleepy, 1) < neutral && face(Emotion::happy, 1) < neutral);
    face(Emotion::angry, 1);
    previous = actual;
    face(Emotion::sad, 1);
    assert(previous != actual);
    assert(face(Emotion::neutral, 0) == 90 * 8);
    actual.fill(0);
    drawFace(surface, Emotion::neutral, 0, 0, 1);
    assert(std::count(actual.begin(), actual.end(), uint16_t(0xffff)) == 50 * 58);
    uint16_t pixel = 0x07e0;
    assert(drawHandProp(Surface{&pixel, 1, 1, 1}, "sing", 0, {}, Point{-80, 0}));
    assert(pixel == 0x07e0);
}
