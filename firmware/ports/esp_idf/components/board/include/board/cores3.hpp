#pragma once
#include <cstdint>

namespace lhal_if::v2 {
struct DisplayHandle;
}

namespace stackchan::board {
struct TouchFrame {
    struct Point {
        int32_t x, y;
    } points[2]{};
    int count{};
};

bool beginCoreS3();
lhal_if::v2::DisplayHandle display();
void readTouch(TouchFrame& frame);
} // namespace stackchan::board
