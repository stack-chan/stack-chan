#pragma once
#include "stackchan_lvgl.hpp"
#include <algorithm>

namespace stackchan::widgets::slider {
constexpr int inset = 12;

inline int percentAt(int x, int width) {
    const int track = width - 2 * inset;
    return (std::clamp(x - inset, 0, track) * 100 + track / 2) / track;
}
inline void set(lv_obj_t* track, unsigned percent) {
    const auto pixels = unsigned(lv_slider_get_max_value(track));
    lv_slider_set_value(track, int((pixels * percent + 50) / 100), LV_ANIM_OFF);
}
inline bool create(lv_obj_t* parent, int width, unsigned percent) {
    auto* track = lv_slider_create(parent);
    if (!track)
        return false;
    lv_obj_remove_style_all(track);
    lv_obj_set_clickable(track, false);
    const int pixels = width - 2 * inset;
    lv_obj_set_size(track, pixels, 4);
    lv_obj_center(track);
    lv_slider_set_range(track, 0, pixels);
    lv_obj_set_style_bg_color(track, lv_color_hex(0x4b535b), LV_PART_MAIN);
    lv_obj_set_style_bg_color(track, lv_color_hex(0x42bde8), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(track, lv_color_white(), LV_PART_KNOB);
    for (auto part : {LV_PART_MAIN, LV_PART_INDICATOR, LV_PART_KNOB})
        lv_obj_set_style_bg_opa(track, LV_OPA_COVER, part);
    lv_obj_set_style_pad_left(track, 4, LV_PART_KNOB);
    lv_obj_set_style_pad_right(track, 6, LV_PART_KNOB);
    lv_obj_set_style_pad_ver(track, 9, LV_PART_KNOB);
    set(track, percent);
    return true;
}
} // namespace stackchan::widgets::slider
