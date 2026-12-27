#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace stackchan::camera {
inline void copyRgb(const uint8_t* source, size_t sourceWidth, size_t sourceHeight,
                    size_t width, size_t height, bool littleEndian,
                    size_t offset, uint8_t* destination, size_t length) {
    if (sourceWidth == width && sourceHeight == height && !littleEndian) {
        std::memcpy(destination, source + offset, length);
        return;
    }
    const size_t stride = width * 2;
    while (length) {
        const size_t y = (offset / stride) * sourceHeight / height;
        const size_t column = offset % stride;
        const size_t count = std::min(length, stride - column);
        const uint8_t* row = source + y * sourceWidth * 2;
        for (size_t i = 0; i < count; ++i) {
            const size_t byte = column + i;
            const size_t x = (byte / 2) * sourceWidth / width;
            destination[i] = row[x * 2 + ((byte & 1) ^ unsigned(littleEndian))];
        }
        offset += count;
        destination += count;
        length -= count;
    }
}
}
