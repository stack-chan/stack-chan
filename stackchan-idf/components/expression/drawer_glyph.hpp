#pragma once
#include <cstdint>
namespace stackchan::expression::font {
extern "C" const uint8_t _binary_drawer_font_bin_start[];

constexpr int glyphRecord = 31;
inline unsigned word(const uint8_t *p) { return p[0] | unsigned(p[1]) << 8; }
inline const uint8_t *findGlyph(uint32_t cp) {
    const uint8_t *drawerFont = _binary_drawer_font_bin_start + 2;
    int lo = 0, hi = word(_binary_drawer_font_bin_start);
    while (lo < hi) {
        int mid = lo + (hi - lo) / 2;
        const auto *glyph = drawerFont + mid * glyphRecord;
        if (word(glyph) == cp)
            return glyph;
        if (word(glyph) < cp)
            lo = mid + 1;
        else
            hi = mid;
    }
    return nullptr;
}
}
