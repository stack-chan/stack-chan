#include "package.hpp"
#include <algorithm>
#include <cstring>

namespace stackchan::package {
static uint32_t littleEndian(const uint8_t* bytes) {
    return uint32_t(bytes[0]) | (uint32_t(bytes[1]) << 8) | (uint32_t(bytes[2]) << 16) |
           (uint32_t(bytes[3]) << 24);
}
static Slot inspectHeader(const uint8_t (&header)[headerBytes], size_t capacity, uint32_t headerChecksum,
                          bool archive) {
    if (capacity < headerBytes)
        return {Condition::unreadable};
    if (std::all_of(header, header + headerBytes, [](uint8_t b) { return b == 0xff; }))
        return {Condition::empty};
    const uint32_t length = littleEndian(header + 4);
    const uint32_t generation = littleEndian(header + 12);
    if (std::memcmp(header, "SCM1", 4) || (!archive && !generation) || !length || length > capacity - headerBytes ||
        (archive && length != capacity - headerBytes))
        return {Condition::malformed};
    if (littleEndian(header + 16) != headerChecksum)
        return {Condition::checksum};
    return {Condition::valid, length, littleEndian(header + 8), generation};
}
Slot inspect(const uint8_t (&header)[headerBytes], size_t capacity, uint32_t headerChecksum) {
    return inspectHeader(header, capacity, headerChecksum, false);
}
Slot inspectArchive(const uint8_t (&header)[headerBytes], size_t fileSize, uint32_t headerChecksum) {
    return inspectHeader(header, fileSize, headerChecksum, true);
}
unsigned first(const Slot& a, const Slot& b) {
    return a.condition != Condition::valid ||
           (b.condition == Condition::valid && b.generation > a.generation);
}
const char* reason(Condition condition) {
    switch (condition) {
    case Condition::empty:
        return "empty";
    case Condition::absent:
        return "missing partition";
    case Condition::unreadable:
        return "header read failed";
    case Condition::malformed:
        return "invalid package header";
    case Condition::checksum:
        return "header checksum";
    case Condition::valid:
        return nullptr;
    }
    return "invalid package header";
}
} // namespace stackchan::package
