#pragma once
#include "stackchan_widget_font.hpp"
#include <shapoco/gfx2d/graphics2d.hpp>
#include <src/draw/lv_draw_private.h>
#include <src/draw/lv_draw_label_private.h>
#include <src/misc/lv_text_private.h>

namespace stackchan::widgets::shapo {
namespace gfx = shapoco::gfx2d;
// LVGL reserves 0 for unassigned tasks. The built-in software unit uses 1.
constexpr uint8_t unitId = 77;
// The render task owns LVGL. Restrict dispatch to synchronous widget refreshes
// so other displays (in particular the face button) keep their original path.
inline bool refreshing{};
#ifdef STACKCHAN_TEST_WIDGET_RENDER
inline unsigned fills{}, glyphs{};
#endif

inline gfx::Graphics2D target(lv_draw_task_t* task) {
    const auto& layer = *task->target_layer;
    const auto& band = layer.buf_area;
    const auto& clip = task->clip_area;
    gfx::Graphics2D g(gfx::makeSurface(gfx::PixelFormat::RGB565, lv_area_get_width(&band),
                                      lv_area_get_height(&band), layer.draw_buf->data,
                                      layer.draw_buf->header.stride));
    g.setClipRect(clip.x1 - band.x1, clip.y1 - band.y1, lv_area_get_width(&clip), lv_area_get_height(&clip));
    return g;
}

// Let LVGL lay out and wrap text. Only the embedded one-bit fonts can be
// emitted as opaque runs. Leave anti-aliased fallback and symbols to SW.
inline bool bitmapLabel(const lv_draw_label_dsc_t& label) {
    if (label.opa != LV_OPA_COVER || label.decor || label.sel_start != LV_DRAW_LABEL_NO_TXT_SEL ||
        (label.font != widgetFont() && label.font != settingsFont() && label.font != brandFont()))
        return false;
    uint32_t offset = 0;
    while (offset < label.text_length && label.text[offset]) {
        const auto previous = offset;
        auto ch = lv_text_encoded_next(label.text, &offset);
        if (offset <= previous)
            return false;
        if (ch == '\n')
            continue;
        lv_font_glyph_dsc_t info{};
        if (!lv_font_get_glyph_dsc(label.font, &info, ch, 0) || info.format != LV_FONT_GLYPH_FORMAT_A8)
            return false;
    }
    return true;
}

inline void glyph(lv_draw_task_t* task, lv_draw_glyph_dsc_t* d, lv_draw_fill_dsc_t*, const lv_area_t*) {
    if (!d || !d->g || !d->letter_coords)
        return;
    auto* mask = static_cast<const lv_draw_buf_t*>(lv_font_get_glyph_bitmap(d->g, d->_draw_buf));
    if (!mask)
        return;
#ifdef STACKCHAN_TEST_WIDGET_RENDER
    ++glyphs;
#endif
    const auto& band = task->target_layer->buf_area;
    const auto& box = *d->letter_coords;
    auto g = target(task);
    const auto ink = gfx::rgb565ToColor(lv_color_to_u16(d->color));
    for (int y = 0; y < lv_area_get_height(&box); ++y) {
        auto* row = mask->data + y * mask->header.stride;
        const int width = lv_area_get_width(&box);
        for (int x = 0; x < width;) {
            if (!row[x]) {
                ++x;
                continue;
            }
            const int start = x++;
            while (x < width && row[x])
                ++x;
            g.fillRect(box.x1 - band.x1 + start, box.y1 - band.y1 + y, x - start, 1, ink);
        }
    }
}

inline int32_t evaluate(lv_draw_unit_t*, lv_draw_task_t* task) {
    if (!refreshing || task->target_layer->color_format != LV_COLOR_FORMAT_RGB565 ||
        task->opa != LV_OPA_COVER)
        return 0;
    auto* fill = lv_draw_task_get_fill_dsc(task);
    auto* label = lv_draw_task_get_label_dsc(task);
    if (!(fill && !fill->radius && fill->opa == LV_OPA_COVER && fill->grad.dir == LV_GRAD_DIR_NONE) &&
        !(label && bitmapLabel(*label)))
        return 0;
    task->preference_score = 90;
    task->preferred_draw_unit_id = unitId;
    return 1;
}

inline int32_t dispatch(lv_draw_unit_t* unit, lv_layer_t* layer) {
    auto* task = lv_draw_get_next_available_task(layer, nullptr, unitId);
    if (!task || task->preferred_draw_unit_id != unitId)
        return LV_DRAW_UNIT_IDLE;
    if (!lv_draw_layer_alloc_buf(layer)) {
        task->state = LV_DRAW_TASK_STATE_FAILED;
        return LV_DRAW_UNIT_IDLE;
    }
    task->draw_unit = unit;
    task->state = LV_DRAW_TASK_STATE_IN_PROGRESS;
    if (auto* fill = lv_draw_task_get_fill_dsc(task)) {
#ifdef STACKCHAN_TEST_WIDGET_RENDER
        ++fills;
#endif
        const auto& box = task->area;
        target(task).fillRect(box.x1 - layer->buf_area.x1, box.y1 - layer->buf_area.y1,
                              lv_area_get_width(&box), lv_area_get_height(&box),
                              gfx::rgb565ToColor(lv_color_to_u16(fill->color)));
    } else {
        lv_draw_label_iterate_characters(task, lv_draw_task_get_label_dsc(task), &task->area, glyph);
    }
    task->state = LV_DRAW_TASK_STATE_FINISHED;
    lv_draw_dispatch_request();
    return 1;
}

inline void install() {
    auto* unit = static_cast<lv_draw_unit_t*>(lv_draw_create_unit(sizeof(lv_draw_unit_t)));
    if (unit) {
        unit->name = "ShapoGFX";
        unit->evaluate_cb = evaluate;
        unit->dispatch_cb = dispatch;
    }
}
} // namespace stackchan::widgets::shapo
