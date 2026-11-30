#pragma once
#include "../components/expression/drawer_glyph.hpp"
#include <lvgl.h>

namespace stackchan::widgets {
template <bool K8> inline lv_font_t bitmapFont(const lv_font_t* fallback) {
    using namespace expression::font;
    lv_font_t font{};
    font.line_height = 14;
    font.fallback = fallback;
    font.get_glyph_dsc = [](const lv_font_t*, lv_font_glyph_dsc_t* dsc, uint32_t code, uint32_t) {
        const auto* glyph = K8 ? k8x12(code) : noto(code);
        if (!glyph)
            return false;
        dsc->format = LV_FONT_GLYPH_FORMAT_A8;
        dsc->adv_w = dsc->box_w = glyph[2];
        dsc->box_h = K8 ? 12 : 14;
        dsc->ofs_x = 0;
        dsc->ofs_y = K8 ? 1 : 0;
        dsc->gid.src = glyph;
        return true;
    };
    font.get_glyph_bitmap = [](lv_font_glyph_dsc_t* dsc, lv_draw_buf_t* draw) -> const void* {
        if (!draw || !draw->data)
            return nullptr;
        Glyph glyph{static_cast<const uint8_t*>(dsc->gid.src), dsc->box_h};
        for (unsigned y = 0; y < dsc->box_h; ++y) {
            auto* out = draw->data + y * draw->header.stride;
            for (unsigned x = 0; x < dsc->box_w; ++x)
                out[x] = glyph.ink(x, y) ? 255 : 0;
        }
        return draw;
    };
    return font;
}

inline const lv_font_t* widgetFont() {
    static const lv_font_t cjk = bitmapFont<false>(nullptr);
    static const lv_font_t combined = [] {
        auto font = *LV_FONT_DEFAULT;
        font.fallback = &cjk;
        return font;
    }();
    static const lv_font_t k8 = bitmapFont<true>(&combined);
    return &k8;
}
} // namespace stackchan::widgets
