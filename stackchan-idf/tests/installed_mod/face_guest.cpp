#include "stackchan/balloon_model.hpp"
#include "stackchan_mod_installed.hpp"
#include <array>
#include <cassert>
#include <string_view>

using namespace stackchan;

void verifyFaceGuest(InstalledMod& mod, ExpressionState& scene, expression::BalloonModel& balloon) {
    constexpr std::array<uint16_t, 18> colors{
        0x9800, 0x9980, 0x9b20, 0x9cc0, 0x64c0, 0x34c0, 0x04c0, 0x04c6, 0x04cc,
        0x04d3, 0x0333, 0x0193, 0x0013, 0x3013, 0x6013, 0x9813, 0x980c, 0x9806,
    };
    constexpr std::array<std::string_view, 4> captions{"happyyyyyyyy", "ANGRY!!", "SAD...", "sleepy."};
    constexpr std::array emotions{Emotion::happy, Emotion::angry, Emotion::sad, Emotion::sleepy};
    expression::BalloonLayout layout{};
    uint64_t revision{};
    assert(mod.start() == mod_loader::Installed::loaded);
    assert(scene.snapshot().primary == 0xffdf);
    for (size_t second = 1; second <= 39; ++second) {
        assert(mod.timerDelayMs().has_value());
        mod.touchEnded(SC_TIMER);
        const auto frame = scene.snapshot();
        assert(frame.secondary == colors[(second - 1) % colors.size()]);
        balloon.snapshot(revision, layout);
        if (second < 3) {
            assert(!layout.width && frame.emotion == Emotion::neutral);
            continue;
        }
        const auto index = (second / 3 - 1) % emotions.size();
        assert(frame.emotion == emotions[index] && layout.lineCount == 1);
        const auto line = layout.lines[0];
        const std::string_view visible(layout.text.data() + line.begin, line.end - line.begin);
        assert(visible == captions[index]);
        assert(layout.x == 180 && layout.y == 10 && layout.width == 120);
        if (frame.emotion == Emotion::sleepy) {
            assert(frame.effect.key() == "sleepy" && frame.effectBounds);
            const auto rect = *frame.effectBounds;
            assert(rect.left == 10 && rect.top == 20 && rect.width == 50 && rect.height == 60);
        } else {
            assert(frame.effect.key().empty() && !frame.effectBounds);
        }
    }
    mod.close();
    balloon.snapshot(revision, layout);
    assert(!layout.width && !mod.timerDelayMs());
}
