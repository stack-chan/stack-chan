#pragma once
#include <cstddef>
#include <cstdint>

namespace stackchan::package {
inline constexpr size_t headerBytes = 20;
enum class Condition : uint8_t { valid, empty, absent, unreadable, malformed, checksum };
enum class InstallResult : uint8_t { installed, rejected, io };
struct Slot {
    Condition condition{};
    uint32_t length{}, checksum{}, generation{};
};
Slot inspect(const uint8_t (&header)[headerBytes], size_t capacity, uint32_t headerChecksum);
Slot inspectArchive(const uint8_t (&header)[headerBytes], size_t fileSize, uint32_t headerChecksum);
unsigned first(const Slot& a, const Slot& b);
const char* reason(Condition condition);
} // namespace stackchan::package
