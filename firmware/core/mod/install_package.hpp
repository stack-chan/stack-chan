#pragma once
#include "package.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace stackchan::mod_loader {
using stackchan::package::InstallResult;
template <class Flash, class Checksum>
InstallResult installPackage(Flash& flash, unsigned active, uint32_t bootGeneration, const uint8_t* archive,
                             size_t size, Checksum checksum) {
    using namespace stackchan::package;
    if (active > 1 || !bootGeneration)
        return InstallResult::rejected;
    const auto destination = 1U - active;
    if (!archive || size < headerBytes + 8 || size > flash.capacity(destination))
        return InstallResult::rejected;
    uint8_t header[headerBytes];
    std::memcpy(header, archive, sizeof(header));
    auto put = [&](size_t offset, uint32_t value) {
        for (unsigned i = 0; i < 4; ++i)
            header[offset + i] = uint8_t(value >> (8 * i));
    };
    const auto payload = archive + headerBytes;
    const auto length = size - headerBytes;
    auto file = inspectArchive(header, size, checksum(header, 16));
    if (file.condition != Condition::valid || std::memcmp(payload, "\0asm\1\0\0\0", 8) ||
        file.checksum != checksum(payload, length))
        return InstallResult::rejected;

    uint32_t generation = bootGeneration;
    for (unsigned slot = 0; slot < 2; ++slot) {
        uint8_t current[headerBytes]{};
        if (!flash.read(slot, 0, current, sizeof(current)))
            return InstallResult::io;
        const auto info = inspect(current, flash.capacity(slot), checksum(current, 16));
        if (slot == active && (info.condition != Condition::valid || info.generation != bootGeneration))
            return InstallResult::rejected;
        if (info.condition == Condition::valid)
            generation = std::max(generation, info.generation);
    }
    if (generation == UINT32_MAX)
        return InstallResult::rejected;
    put(12, generation + 1);
    put(16, checksum(header, 16));
    if (!flash.erase(destination))
        return InstallResult::io;
    uint8_t verified[256];
    for (size_t offset = 0; offset < length; offset += sizeof(verified)) {
        const size_t n = std::min(sizeof(verified), length - offset);
        if (!flash.write(destination, headerBytes + offset, payload + offset, n) ||
            !flash.read(destination, headerBytes + offset, verified, n) ||
            std::memcmp(verified, payload + offset, n))
            return InstallResult::io;
    }
    if (!flash.write(destination, 0, header, sizeof(header)) ||
        !flash.read(destination, 0, verified, sizeof(header)) || std::memcmp(header, verified, sizeof(header)))
        return InstallResult::io;
    return InstallResult::installed;
}
} // namespace stackchan::mod_loader
