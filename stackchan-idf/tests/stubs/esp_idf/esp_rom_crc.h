#pragma once
#include <zlib.h>
#include <cstdint>
inline uint32_t esp_rom_crc32_le(uint32_t checksum, const uint8_t* data, size_t size) {
    return crc32(checksum, data, size);
}
