#pragma once
#include "ui_glyph.hpp"

namespace stackchan::expression::font {
extern "C" const uint8_t _binary_drawer_font_bin_start[];

inline const uint8_t* noto(uint32_t code) {
    return lookup(_binary_drawer_font_bin_start, 31, code);
}
inline Glyph drawerGlyph(uint32_t code) {
    if (auto glyph = k8x12(code))
        return {glyph, 12};
    if (auto glyph = noto(code))
        return {glyph, 14};
    return {k8x12('?'), 12};
}
}
