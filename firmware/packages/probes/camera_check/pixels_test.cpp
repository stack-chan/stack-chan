#include "../../../ports/esp_idf/main/camera_pixels.hpp"
#include <array>
#include <cassert>

int main() {
    constexpr uint8_t source[]{1,2, 3,4, 5,6, 7,8,
                               9,10, 11,12, 13,14, 15,16,
                               17,18, 19,20, 21,22, 23,24};
    constexpr uint8_t scaled[]{1,2, 3,4, 5,6, 9,10, 11,12, 13,14};
    std::array<uint8_t, sizeof(source)> result{};
    for (int little = 0; little < 2; ++little) {
        for (size_t start = 0; start < sizeof(scaled); ++start) {
            for (size_t end = start; end <= sizeof(scaled); ++end) {
                result.fill(0);
                stackchan::camera::copyRgb(source, 4, 3, 3, 2, little, start, result.data(), end - start);
                for (size_t i = start; i < end; ++i) assert(result[i-start] == scaled[i ^ little]);
                assert(result[end-start] == 0);
            }
        }
    }
    stackchan::camera::copyRgb(source, 4, 3, 4, 3, false, 5, result.data(), 17);
    assert(std::memcmp(source + 5, result.data(), 17) == 0);
}
