#pragma once
#include <cstdint>

namespace stackchan::expression::font {
extern "C" const uint8_t _binary_balloon_bin_start[];

inline unsigned word(const uint8_t* p) {
    return p[0] | unsigned(p[1]) << 8;
}
inline const uint8_t* lookup(const uint8_t* index, unsigned recordBytes, uint32_t code) {
    unsigned lo = 0, hi = word(index);
    while (lo < hi) {
        const auto mid = lo + (hi - lo) / 2;
        const auto* entry = index + 2 + mid * recordBytes;
        if (word(entry) == code)
            return entry;
        if (word(entry) < code)
            lo = mid + 1;
        else
            hi = mid;
    }
    return nullptr;
}
inline const uint8_t* k8x12(uint32_t code) {
    constexpr unsigned skinBytes = 408 * 53 / 2;
    return lookup(_binary_balloon_bin_start + skinBytes, 15, code);
}
struct Glyph {
    const uint8_t* data;
    unsigned height;
    unsigned width() const { return data ? data[2] : 0; }
    bool ink(unsigned x, unsigned y) const {
        if (height == 12)
            return (data[3 + y] & (0x80u >> x)) != 0;
        return (word(data + 3 + 2 * y) & (1u << x)) != 0;
    }
};
} // namespace stackchan::expression::font
