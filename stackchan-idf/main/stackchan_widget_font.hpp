#pragma once
#include "../components/expression/drawer_glyph.hpp"
#include <lvgl.h>

namespace stackchan::widgets {
inline const lv_font_t* widgetFont() {
    using namespace expression::font;
    static const lv_font_t cjk = [] {
        lv_font_t font{};
        font.line_height = 14;
        font.get_glyph_dsc = [](const lv_font_t*, lv_font_glyph_dsc_t* dsc, uint32_t code, uint32_t) {
            const auto* glyph = findGlyph(code);
            if (!glyph)
                return false;
            dsc->format = LV_FONT_GLYPH_FORMAT_A8;
            dsc->adv_w = dsc->box_w = glyph[2];
            dsc->box_h = 14;
            dsc->ofs_x = dsc->ofs_y = 0;
            dsc->gid.src = glyph;
            return true;
        };
        font.get_glyph_bitmap = [](lv_font_glyph_dsc_t* dsc, lv_draw_buf_t* draw) -> const void* {
            if (!draw || !draw->data)
                return nullptr;
            const auto* glyph = static_cast<const uint8_t*>(dsc->gid.src);
            for (unsigned y = 0; y < dsc->box_h; ++y) {
                const auto row = word(glyph + 3 + 2 * y);
                auto* out = draw->data + y * draw->header.stride;
                for (unsigned x = 0; x < dsc->box_w; ++x)
                    out[x] = (row & (1u << x)) ? 255 : 0;
            }
            return draw;
        };
        return font;
    }();
    static const lv_font_t combined = [] {
        auto font = *LV_FONT_DEFAULT;
        font.fallback = &cjk;
        return font;
    }();
    return &combined;
}
} // namespace stackchan::widgets
