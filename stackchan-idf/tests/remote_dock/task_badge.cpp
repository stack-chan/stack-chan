#include "../../main/stackchan_task_badge.hpp"
#include "stackchan/usb_audio_wire.hpp"
#include <array>
#include <cassert>
#include <fstream>

int main(int argc, char** argv) {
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
}
