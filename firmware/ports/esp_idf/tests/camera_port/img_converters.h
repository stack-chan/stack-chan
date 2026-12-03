#pragma once

#include <cstddef>
#include <cstdint>

enum pixformat_t : std::uint8_t { PIXFORMAT_RGB565 };

inline bool fmt2jpg_cb(std::uint8_t*, std::size_t, std::uint16_t, std::uint16_t, pixformat_t, std::uint8_t,
                       std::size_t (*)(void*, std::size_t, const void*, std::size_t), void*) {
    return false;
}
