#include "stackchan/expression.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <iostream>
#include <string>

namespace {
using namespace stackchan::expression;
using Image = std::array<uint16_t, 320 * 196>;
struct State {
    unsigned emotion;
    float left, right, mouth;
    int breath;
    std::string hand, prop, effect;
    uint32_t handMs, propMs, effectMs;
    int design{};
    EyeGaze gaze{}, rightGaze{};
};

uint32_t checksum(const Image& image) {
    uint32_t crc = 0xffffffffu;
    for (const auto pixel : image) {
        crc ^= pixel;
        for (int bit = 0; bit < 16; ++bit)
            crc = (crc >> 1) ^ (crc & 1 ? 0xedb88320u : 0u);
    }
    return ~crc;
}

void overlays(Surface s, const State& f) {
    drawHandAnimation(s, f.hand, f.handMs);
    drawHandProp(s, f.prop, f.propMs);
    drawEmoticon(s, f.effect, f.effectMs);
}
}

int main() {
    State f{};
    Image image{}, base{}, layer{};
    while (std::cin >> f.emotion >> f.left >> f.right >> f.mouth >> f.breath
           >> f.hand >> f.handMs >> f.prop >> f.propMs >> f.effect >> f.effectMs
           >> f.design >> f.gaze.x >> f.gaze.y >> f.rightGaze.x >> f.rightGaze.y) {
        base.fill(0);
        const Surface face{base.data(), 320, 196, 320, 0, 44};
        drawFaceDesign(face, static_cast<FaceDesign>(f.design), static_cast<stackchan::Emotion>(f.emotion), f.left, f.right, f.mouth, {},
                 {f.gaze, f.rightGaze, static_cast<int16_t>(f.breath)});
        image = base;
        overlays({image.data(), 320, 196, 320, 0, 44}, f);
        layer.fill(0);
        overlays({layer.data(), 320, 196, 320, 0, 44}, f);
        std::cout << std::hex << checksum(image) << ' ' << checksum(layer) << ' '
                  << std::dec << (base != image) << std::endl;
    }
}
