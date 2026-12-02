#pragma once
#include "stackchan/mod_loader.hpp"
namespace stackchan::mod_loader {
struct SlotReader {
    const void* handle{};
    size_t size{};
    bool (*read)(const void*, size_t offset, uint8_t*, size_t length){};
};
using Checksum = uint32_t (*)(const uint8_t*, size_t);
Installed loadSlots(Module&, Dispatch, void*, StartCandidate, BootReport*, const SlotReader (&)[2], Checksum);
} // namespace stackchan::mod_loader
