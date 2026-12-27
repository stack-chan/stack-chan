#pragma once
#include <cstdint>
namespace stackchan::thumbnail {
constexpr unsigned width = 64;
struct Image {
    uint16_t pixels[width * width]{};
};
} // namespace stackchan::thumbnail
