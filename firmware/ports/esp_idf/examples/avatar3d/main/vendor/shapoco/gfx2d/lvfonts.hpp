#ifndef SHAPOGFX2D_LVFONTS_HPP
#define SHAPOGFX2D_LVFONTS_HPP

// Bundled LVGL fonts (lvfont.h), generated with lv_font_conv or taken from
// ShapoFont (https://github.com/shapoco/shapofont) by
// assets/2d/lvfont/make_fonts.py. Each lives in a translation unit of its
// own (src/gfx2d/font/<Name>.cpp), so only the fonts an application
// refers to are linked in. The font objects live in shapoco::gfx2d:
//   Unscii8                 unscii-8 (public domain): 8 px, 1 bit per
//                           pixel, ASCII; line height 9
//   DejaVuSans16            DejaVu Sans (Bitstream Vera license, see
//                           LICENSE): 16 px, 4 bits per pixel, ASCII and
//                           Latin-1 supplement, class kerning; line height 20
//   DejaVuSans16Compressed  the same glyphs compressed (RLE with the XOR
//                           prefilter): about half the bitmap bytes; needs
//                           SHAPOGFX2D_LVGL_FONT_COMPRESSED and an arena
//                           with glyphScratchBytes() of scratch memory
//   MameSansP_s15c12g02     MameSansP (ShapoFont, BSD 2-Clause): 15 px
//                           proportional, 2 bits per pixel, ASCII; line
//                           height 18 (the gray version of the GFXfont
//                           MameSansP_s15c12 of fonts.hpp)
//   MameSansP_s15c12w02g02  the bold weight of the same; line height 18
//   MameSeg7_s22c20w03g02   MameSeg7 (ShapoFont, BSD 2-Clause): 22 px
//                           seven-segment digits, 2 bits per pixel, 0-9 A-F
//                           and the period; line height 27
//   MameSeg7_s40c38w06g02   the same at 40 px; line height 48

#include "shapoco/gfx2d/lvfont.h"

namespace shapoco::gfx2d {

extern const lv_font_t Unscii8;
extern const lv_font_t DejaVuSans16;
extern const lv_font_t DejaVuSans16Compressed;
extern const lv_font_t MameSansP_s15c12g02;
extern const lv_font_t MameSansP_s15c12w02g02;
extern const lv_font_t MameSeg7_s22c20w03g02;
extern const lv_font_t MameSeg7_s40c38w06g02;

}  // namespace shapoco::gfx2d

#endif  // SHAPOGFX2D_LVFONTS_HPP
