#pragma once
#include "stackchan_lvgl.hpp"
#include <algorithm>
#include <cstdint>

namespace stackchan::widgets::round_rect {
// One quadrant of Piu RoundRect's radius-6 outline, measured as RGB565 coverage (0..31).
inline constexpr uint8_t coverage[6][6] = {
    {0, 0, 0, 12, 22, 28},    {0, 3, 23, 31, 31, 31},   {0, 23, 31, 31, 31, 31},
    {12, 31, 31, 31, 31, 31}, {22, 31, 31, 31, 31, 31}, {28, 31, 31, 31, 31, 31},
};

inline uint16_t blend(uint16_t background, uint16_t foreground, unsigned weight) {
    constexpr uint32_t mask = 0x07e0f81fu;
    const uint32_t dst = (uint32_t(background) << 16 | background) & mask;
    const uint32_t src = (uint32_t(foreground) << 16 | foreground) & mask;
    uint32_t mixed = weight * (src - dst) + 31 * dst + 0x02008010u;
    mixed += (mixed >> 5) & mask;
    mixed = (mixed >> 5) & mask;
    return uint16_t(mixed | (mixed >> 16));
}

inline void paint(lv_event_t* event) {
    auto* obj = static_cast<lv_obj_t*>(lv_event_get_target(event));
    auto* layer = lv_event_get_layer(event);
    lv_area_t bounds;
    lv_obj_get_coords(obj, &bounds);
    const auto& dirty = layer->_clip_area;
    const auto& band = layer->buf_area;
    const lv_area_t clip{std::max({bounds.x1, dirty.x1, band.x1}), std::max({bounds.y1, dirty.y1, band.y1}),
                         std::min({bounds.x2, dirty.x2, band.x2}), std::min({bounds.y2, dirty.y2, band.y2})};
    if (clip.x1 > clip.x2 || clip.y1 > clip.y2)
        return;
    // Blend against earlier siblings in the current LCD band before LVGL draws the button's children.
    while (layer->draw_task_head) {
        lv_draw_dispatch_wait_for_request();
        lv_draw_dispatch();
    }
    const auto fill = lv_color_to_u16(lv_obj_get_style_bg_color(obj, LV_PART_MAIN));
    for (int y = clip.y1; y <= clip.y2; ++y) {
        auto* row = static_cast<uint16_t*>(
            lv_draw_buf_goto_xy(layer->draw_buf, clip.x1 - layer->buf_area.x1, y - layer->buf_area.y1));
        const int dy = std::min(y - bounds.y1, bounds.y2 - y);
        if (dy >= 6) {
            std::fill_n(row, lv_area_get_width(&clip), fill);
            continue;
        }
        for (int x = clip.x1; x <= clip.x2; ++x, ++row) {
            const int dx = std::min(x - bounds.x1, bounds.x2 - x);
            const unsigned weight = dx < 6 ? coverage[dy][dx] : 31;
            if (weight == 31)
                *row = fill;
            else if (weight)
                *row = blend(*row, fill, weight);
        }
    }
}

inline void install(lv_obj_t* obj, int width, int height) {
    lv_obj_set_style_radius(obj, 6, LV_PART_MAIN);
    if (width >= 12 && height >= 12) {
        lv_obj_set_style_bg_opa(obj, LV_OPA_TRANSP, LV_PART_MAIN);
        lv_obj_add_event_cb(obj, paint, LV_EVENT_DRAW_MAIN, nullptr);
    }
}
} // namespace stackchan::widgets::round_rect
