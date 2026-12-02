#pragma once
#include "../components/expression/drawer_glyph.hpp"
#include <lvgl.h>

namespace stackchan::widgets {
template <bool K8, unsigned Scale = 1> inline lv_font_t bitmapFont(const lv_font_t* fallback) {
    using namespace expression::font;
    lv_font_t font{};
    static_assert(Scale == 1 || (K8 && Scale == 2));
    font.line_height = Scale == 2 ? 24 : 14;
    font.fallback = fallback;
    font.get_glyph_dsc = [](const lv_font_t*, lv_font_glyph_dsc_t* dsc, uint32_t code, uint32_t) {
        const auto* glyph = K8 ? k8x12(code) : noto(code);
        if (!glyph)
            return false;
        dsc->format = LV_FONT_GLYPH_FORMAT_A8;
        dsc->adv_w = dsc->box_w = glyph[2] * Scale;
        dsc->box_h = (K8 ? 12 : 14) * Scale;
        dsc->ofs_x = 0;
        dsc->ofs_y = K8 && Scale == 1 ? 1 : 0;
        dsc->gid.src = glyph;
        return true;
    };
    font.get_glyph_bitmap = [](lv_font_glyph_dsc_t* dsc, lv_draw_buf_t* draw) -> const void* {
        if (!draw || !draw->data)
            return nullptr;
        Glyph glyph{static_cast<const uint8_t*>(dsc->gid.src), K8 ? 12u : 14u};
        for (unsigned y = 0; y < dsc->box_h; ++y) {
            auto* out = draw->data + y * draw->header.stride;
            for (unsigned x = 0; x < dsc->box_w; ++x)
                out[x] = glyph.ink(x / Scale, y / Scale) ? 255 : 0;
        }
        return draw;
    };
    return font;
}

inline const lv_font_t* brandFont() {
    static const lv_font_t font = bitmapFont<true, 2>(nullptr);
    return &font;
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
extern "C" const uint8_t _binary_settings_font_bin_start[];
inline const lv_font_t* settingsFont() {
    static const auto cjk = [] {
        lv_font_t font{};
        font.line_height = 16;
        font.base_line = 3;
        font.fallback = widgetFont()->fallback;
        font.get_glyph_dsc = [](const lv_font_t*, lv_font_glyph_dsc_t* dsc, uint32_t code, uint32_t) {
            using expression::font::lookup;
            const auto* glyph = lookup(_binary_settings_font_bin_start, 39, code);
            if (!glyph)
                return false;
            dsc->adv_w = glyph[2];
            dsc->ofs_x = int8_t(glyph[3]);
            dsc->ofs_y = int8_t(glyph[4]);
            dsc->box_w = glyph[5];
            dsc->box_h = glyph[6];
            dsc->format = LV_FONT_GLYPH_FORMAT_A8;
            dsc->gid.src = glyph + 7;
            return true;
        };
        font.get_glyph_bitmap = [](lv_font_glyph_dsc_t* dsc, lv_draw_buf_t* buf) -> const void* {
            if (!buf || !buf->data)
                return nullptr;
            const auto* rows = static_cast<const uint8_t*>(dsc->gid.src);
            for (unsigned y = 0; y < dsc->box_h; ++y) {
                const auto row = expression::font::word(rows + y * 2);
                auto* out = buf->data + y * buf->header.stride;
                for (unsigned x = 0; x < dsc->box_w; ++x)
                    out[x] = row & (1u << x) ? 255 : 0;
            }
            return buf;
        };
        return font;
    }();
    static const lv_font_t standard = bitmapFont<true>(&cjk);
    return &standard;
}
} // namespace stackchan::widgets
