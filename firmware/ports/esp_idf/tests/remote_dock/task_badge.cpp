#include "../../../../core/conversation/usb_mouth.hpp"
#include "../../main/stackchan_task_badge.hpp"
#include "stackchan/usb_audio_wire.hpp"
#include <array>
#include <cassert>
#include <fstream>

int main(int argc, char** argv) {
    stackchan::conversation::UsbPlaybackMouth mouth;
    mouth.start(UINT32_MAX - 60);
    const int16_t tone[]{-1000, 1000}, silence[]{0, 0};
    mouth.samples(tone, 2);
    assert(mouth.step(63) == 0 && mouth.step(64) == 5);
    mouth.samples(silence, 2);
    assert(mouth.step(65) == 0);
    mouth.stop();
    assert(mouth.step(190) == -1);
    assert(argc == 2);
    std::array<uint8_t, 1024> atlas{};
    std::ifstream stream(argv[1], std::ios::binary);
    assert(stream.read(reinterpret_cast<char*>(atlas.data()), atlas.size()));
    std::array<uint16_t, 28 * 28> pixels{};
    stackchan::usb::TaskBadge badge;
    constexpr uint32_t original[] = {0xffe7d4e1, 0xe791df9f, 0x20903da5, 0xa8a109f9};
    auto draw = [&](uint32_t now) {
        for (int y = 0; y < 28; y += 7)
            badge.draw({pixels.data() + 28 * y, 28, 7, 28, 252, 8 + y}, now, atlas.data());
        return stackchan::usb::crc(reinterpret_cast<const uint8_t*>(pixels.data()), sizeof(pixels));
    };
    uint32_t start = UINT32_MAX - 300;
    for (unsigned step = 0; step < 5; ++step) {
        uint32_t now = start + step * 250;
        badge.update(true, now);
        assert(draw(now) == original[step % 4]);
        assert(draw(now + 249) == original[step % 4]);
    }
    badge.update(false, start + 1050);
    pixels.fill(0xbeef);
    draw(start + 1050);
    assert(std::all_of(pixels.begin(), pixels.end(), [](uint16_t pixel) { return pixel == 0xbeef; }));
    badge.update(true, start + 1300);
    assert(draw(start + 1300) == original[0]);

    using stackchan::usb::MediaStatus;
    stackchan::usb::StatusBadge status;
    auto statusPixels = [&](uint32_t now) {
        for (int y = 0; y < 28; y += 7)
            for (int x = 0; x < 28; x += 7)
                status.draw({pixels.data() + y * 28 + x, 7, 7, 28, 284 + x, 8 + y}, now, atlas.data());
        return stackchan::usb::crc(reinterpret_cast<const uint8_t*>(pixels.data()), sizeof(pixels));
    };
    constexpr uint32_t recognizing[] = {0x9be64287, 0x540f202e, 0x0171897c, 0x2b3c5fd5};
    constexpr uint32_t connecting[] = {0x20a943fd, 0x428931e0, 0xf19a24e5, 0x9d420b9e};
    for (auto state : {MediaStatus::recognizing, MediaStatus::connecting}) {
        const auto* expected = state == MediaStatus::recognizing ? recognizing : connecting;
        for (unsigned i = 0; i < 5; ++i) {
            uint32_t now = start + i * 250;
            status.update(state, now);
            assert(status.frame(now) == int(i % 4));
            assert(statusPixels(now) == expected[i % 4]);
            assert(statusPixels(now + 249) == expected[i % 4]);
        }
        start += 1234;
    }
    status.update(MediaStatus::speaking, start);
    assert(statusPixels(start) == 0xeda6441c);
    status.update(MediaStatus::listening, start);
    assert(statusPixels(start + 1000) == 0x4fb2edb6);
    status.update(MediaStatus::error, start);
    assert(statusPixels(start) == 0x85949caf);
    status.update(MediaStatus::idle, start);
    pixels.fill(0xbeef);
    statusPixels(start);
    assert(status.frame(start) == -1);
    assert(std::all_of(pixels.begin(), pixels.end(), [](uint16_t pixel) { return pixel == 0xbeef; }));
}
