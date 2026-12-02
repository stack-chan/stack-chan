#include "stackchan/expression.hpp"
#include "stackchan/saccade.hpp"
#include <algorithm>
#include <array>
#include <cassert>
#include <fstream>

using namespace stackchan;
using namespace stackchan::expression;
using Framebuffer = std::array<uint16_t, 320 * 240>;

int main(int argc, char **argv) {
    assert(argc == 2);
    assert(!faceDesign("unknown"));
    Framebuffer whole{}, tiled{};
    FaceMotion motion{{.5f, -.5f}, {-.25f, .25f}, -3};
    for (auto name :
         {"simple", "small-face", "dog", "image", "jitome", "deal-with-it", "relaxed", "stackchan-demo"}) {
        for (auto emotion : {Emotion::neutral, Emotion::angry, Emotion::happy, Emotion::sad}) {
            whole.fill(0);
            tiled.fill(0);
            auto design = faceDesign(name).value();
            drawFaceDesign({whole.data(), 320, 240, 320}, design, emotion, .3f, .8f, .5f, {}, motion);
            assert(std::any_of(whole.begin(), whole.end(), [](uint16_t p) { return p != 0; }));
            for (int y = 0; y < 240; y += 13) {
                for (int x = 0; x < 320; x += 37) {
                    drawFaceDesign(
                        {tiled.data() + y * 320 + x, std::min(37, 320 - x), std::min(13, 240 - y), 320, x, y},
                        design, emotion, .3f, .8f, .5f, {}, motion);
                }
            }
            assert(whole == tiled);
        }
    }
    whole.fill(0);
    drawFaceDesign({whole.data(), 320, 240, 320}, FaceDesign::imageAvatar, Emotion::happy, 0, 1, 1, {}, {});
    std::ofstream(argv[1], std::ios::binary).write(reinterpret_cast<char *>(whole.data()), sizeof(whole));

    Saccade motionDriver(123);
    EyeGaze previous = motionDriver.sample(0);
    unsigned last = 0, moves = 0;
    for (unsigned t = 1; t < 20000; ++t) {
        auto gaze = motionDriver.sample(t);
        if (gaze.x != previous.x || gaze.y != previous.y) {
            assert(t - last >= 300 && t - last <= 2000);
            last = t;
            ++moves;
            previous = gaze;
        }
    }
    assert(moves >= 9);
}
