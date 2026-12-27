#pragma once
#include "stackchan/expression.hpp"
#include <algorithm>
#ifdef STACKCHAN_SHAPOGFX_UI
#include <shapoco/gfx2d/graphics2d.hpp>
#endif

namespace stackchan::expression {
// Callers clip runs against the LCD band and any text box before submitting.
class UiSpans {
    Surface surface_;
#ifdef STACKCHAN_SHAPOGFX_UI
    shapoco::gfx2d::Graphics2D target_;
#endif
  public:
    explicit UiSpans(Surface s)
        : surface_(s)
#ifdef STACKCHAN_SHAPOGFX_UI
          ,
          target_(shapoco::gfx2d::makeSurface(shapoco::gfx2d::PixelFormat::RGB565, s.width, s.height,
                                              s.pixels, s.stride * sizeof(uint16_t)))
#endif
    {
    }
    void span(int x, int y, int width, uint16_t color) {
        x -= surface_.originX;
        y -= surface_.originY;
#ifdef STACKCHAN_SHAPOGFX_UI
        target_.fillRect(x, y, width, 1, shapoco::gfx2d::rgb565ToColor(color));
#else
        std::fill_n(surface_.pixels + y * surface_.stride + x, width, color);
#endif
    }
    template <class Ink> void glyph(int first, int end, int y, uint16_t color, Ink ink) {
        while (first < end) {
            if (!ink(first)) {
                ++first;
                continue;
            }
            int begin = first++;
            while (first < end && ink(first))
                ++first;
            span(begin, y, first - begin, color);
        }
    }
};
} // namespace stackchan::expression
