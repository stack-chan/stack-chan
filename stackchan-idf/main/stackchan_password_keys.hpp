#pragma once
#include "stackchan_password_icons.hpp"
#include "stackchan_widget_font.hpp"
#include "stackchan_widget_round_rect.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <lvgl.h>
#include <src/misc/lv_area_private.h>
#include <src/widgets/buttonmatrix/lv_buttonmatrix_private.h>

namespace stackchan::widgets {
class PasswordKeys {
    using Clock = std::chrono::steady_clock;
    inline static constexpr const char* maps[3][38]{
        {"q",  "w", "e", "r", "t", "y", "u", "i",  "o",     "p",   "\n", "a",
         "s",  "d", "f", "g", "h", "j", "k", "l",  "\n",    "z",   "x",  "c",
         "v",  "b", "n", "m", "'", ",", ".", "\n", "Shift", "123", " ",  LV_SYMBOL_BACKSPACE,
         "OK", ""},
        {"Q",  "W", "E", "R", "T",  "Y", "U", "I",  "O",     "P",   "\n", "A",
         "S",  "D", "F", "G", "H",  "J", "K", "L",  "\n",    "Z",   "X",  "C",
         "V",  "B", "N", "M", "\"", "<", ">", "\n", "Shift", "123", " ",  LV_SYMBOL_BACKSPACE,
         "OK", ""},
        {"1",  "2", "3", "4", "5", "6", "7",  "8",  "9",     "0",   "\n", "#",
         "$",  "%", "&", "*", "(", ")", "_",  "@",  "\n",    "!",   "?",  "/",
         "\\", ";", ":", "=", "+", "-", "\"", "\n", "Shift", "123", " ",  LV_SYMBOL_BACKSPACE,
         "OK", ""}};
    int mode_{}, zoom_{}, shift_[2]{};
    const char* displayed_[38]{};
    bool expanding_{}, moving_{}, exposed_{}, skipRelease_{};
    Clock::time_point start_{}, hide_{};
    enum class Slide : uint8_t { entering, visible, leaving, hidden };
    Slide slide_ = Slide::entering;
    int time_ = 0;
    Clock::time_point slideStart_{};
    lv_obj_t *keys_{}, *field_{};
    static constexpr unsigned special = 29;

    void layout() {
        // LVGL's weighted button widths cannot express individually offset, clipped Piu rows.
        // Keep hit testing and drawing on the same rectangles in the pinned LVGL button matrix.
        auto* matrix = reinterpret_cast<lv_buttonmatrix_t*>(keys_);
        const auto w = lv_obj_get_width(keys_), h = lv_obj_get_height(keys_);
        if (!matrix->button_areas || !w || !h)
            return;
        auto put = [&](unsigned i, int x, int y, int width) {
            const unsigned row = i < 10 ? 0 : i < 19 ? 1 : i < 29 ? 2 : 3;
            const int offset = rowOffset(row, time_, h);
            lv_area_set(&matrix->button_areas[i], x * w / 320, offset + y * h / 164,
                        (x + width) * w / 320 - 1, offset + (y + 36) * h / 164 - 1);
        };
        unsigned i = 0;
        const int keyWidth = 28 + 2 * zoom_;
        for (int row = 0; row < 3; ++row) {
            int left = (row == 1 ? 22 : 6) + int(std::floor(shift_[row == 1] * zoom_ / 6.0));
            for (int col = 0; col < (row == 1 ? 9 : 10); ++col)
                put(i++, left + col * (keyWidth + 3), 4 + 40 * row, keyWidth);
        }
        constexpr int offsets[]{6, 49, 102, 230, 273}, widths[]{40, 50, 125, 40, 40};
        for (unsigned j = 0; j < 5; ++j)
            put(i++, offsets[j], 124, widths[j]);
        lv_obj_invalidate(keys_);
    }
    void map() {
        std::copy_n(maps[mode_], 38, displayed_);
        displayed_[32] = LV_SYMBOL_UP;
        displayed_[36] = zoom_ ? LV_SYMBOL_LEFT : "OK";
        lv_buttonmatrix_set_map(keys_, displayed_);
        lv_buttonmatrix_set_button_ctrl_all(keys_, LV_BUTTONMATRIX_CTRL_CLICK_TRIG);
        lv_buttonmatrix_set_button_ctrl_all(keys_, LV_BUTTONMATRIX_CTRL_NO_REPEAT);
        layout();
    }
    void zoom(bool expand) {
        moving_ = true;
        expanding_ = expand;
        start_ = Clock::now();
    }
    void anchor(unsigned id) {
        auto* device = lv_indev_active();
        lv_point_t point{};
        if (device)
            lv_indev_get_point(device, &point);
        const int width = lv_obj_get_width(keys_);
        const int x = width ? (point.x - lv_obj_get_x(keys_)) * 320 / width : point.x;
        const bool middle = id >= 10 && id < 19;
        const int left = middle ? 22 : 6;
        auto offset = [&](double p) { return -int(std::floor(12 * (p - left) / 31)); };
        double anchor = x, second = x;
        if (!middle && x - left < 59) {
            anchor = x - left < 45 ? 0 : 29 - std::pow(1 - (x - left - 59) / 14.0, 2) + 1;
        } else if (!middle && x - left > 262) {
            anchor = left + 307;
            second = anchor - 28;
        } else if (!middle && 262 - (x - left) < 14) {
            const double t = (28 - (262 - (x - left))) / 28.0;
            anchor = 307 * (1 - (1 - t) * (1 - t)) + 1;
        } else if (middle && x - left - 1 < 14) {
            anchor = left;
        } else if (middle && 276 - (x - left - 1) < 14) {
            anchor = x - left > 276 ? 335 : 319 + left;
            second = left + 276;
        }
        shift_[0] = offset(anchor);
        shift_[1] = offset(second == x ? anchor : second);
    }
    static void key(lv_event_t* e) {
        auto& self = *static_cast<PasswordKeys*>(lv_event_get_user_data(e));
        const unsigned id = lv_buttonmatrix_get_selected_button(self.keys_);
        if (id >= 34 || self.slide_ != Slide::visible || self.moving_ || self.skipRelease_)
            return;
        if (id == special || id == special + 1) {
            const int mode = id == special ? 1 : 2;
            self.mode_ = self.mode_ == mode ? 0 : mode;
            self.map();
            return;
        }
        if (id == special + 4) {
            if (self.zoom_)
                self.zoom(false);
            else
                lv_obj_send_event(self.keys_, LV_EVENT_READY, nullptr);
            return;
        }
        lv_keyboard_def_event_cb(e);
        if (id == special + 3) {
            lv_textarea_set_password_show_time(self.field_, 500);
            self.exposed_ = false;
        } else {
            self.exposed_ = true;
            self.hide_ = Clock::now() + std::chrono::milliseconds(500);
        }
        if (id < special)
            self.zoom(false);
    }

    uint16_t fill(unsigned id) const {
        const bool on = (id == special && mode_ == 1) || (id == special + 1 && mode_ == 2);
        if (on)
            return 0x75e5;
        if (lv_obj_has_state(keys_, LV_STATE_PRESSED) && lv_buttonmatrix_get_selected_button(keys_) == id &&
            (id < special || id == special + 2 || id == special + 3))
            return 0x9516;
        return id < special || id == special + 2 ? 0xdedb : 0x9cd3;
    }
    void details(lv_layer_t* layer) const {
        const auto& band = layer->buf_area;
        lv_area_t clip, box;
        lv_obj_get_coords(keys_, &box);
        if (!lv_area_intersect(&clip, &layer->_clip_area, &band) || !lv_area_intersect(&clip, &clip, &box))
            return;
        while (layer->draw_task_head) {
            lv_draw_dispatch_wait_for_request();
            lv_draw_dispatch();
        }
        auto put = [&](int x, int y, uint16_t c) {
            if (x >= clip.x1 && x <= clip.x2 && y >= clip.y1 && y <= clip.y2)
                *static_cast<uint16_t*>(lv_draw_buf_goto_xy(layer->draw_buf, x - band.x1, y - band.y1)) = c;
        };
        const auto* matrix = reinterpret_cast<const lv_buttonmatrix_t*>(keys_);
        for (unsigned i = 0; i < 34; ++i) {
            const auto& a = matrix->button_areas[i];
            const int l = box.x1 + a.x1, r = box.x1 + a.x2, t = box.y1 + a.y1, b = box.y1 + a.y2;
            if (t > clip.y2 || b < clip.y1 || l > clip.x2 || r < clip.x1)
                continue;
            const uint16_t color = fill(i);
            constexpr unsigned corner[3][3] = {{0, 17, 29}, {17, 31, 31}, {29, 31, 31}};
            for (int y = 0; y < 3; ++y)
                for (int x = 0; x < 3; ++x) {
                    auto v = graphics::blendCorner(0x5acb, color, corner[y][x]);
                    put(l + x, t + y, v);
                    put(r - x, t + y, v);
                    put(l + x, b - y, v);
                    put(r - x, b - y, v);
                }
            if (i < special || i == special + 2 || (i == special + 4 && !zoom_))
                continue;
            int u = 0, w = 14, dx = 14, dy = 8;
            if (i == special + 1) {
                u = 26;
                w = 32;
                dx = (r - l + 1) / 2 - 16;
            }
            if (i == special + 3) {
                u = 14;
                w = 13;
                dx = (r - l + 1) / 2 - 7;
            }
            if (i == special + 4) {
                u = 58;
                w = 32;
                dx = (r - l + 1) / 2 - 17;
                dy = 10;
            }
            for (int y = std::max<int>(0, clip.y1 - t - dy); y < std::min<int>(20, clip.y2 - t - dy + 1); ++y)
                for (int x = 0; x < w; ++x) {
                    const unsigned a4 = password_icons::alpha(u + x, y);
                    put(l + dx + x, t + dy + y, graphics::blendCorner(color, 0xffff, a4 * 2 + (a4 >> 3)));
                }
        }
    }

  public:
    static int rowOffset(unsigned row, int time, int height) {
        int result = 0;
        for (unsigned i = 0; i <= row; ++i) {
            const int remaining = std::clamp(220 - time + int(i) * 250, 0, 220);
            result += height * remaining * remaining / (220 * 220);
        }
        return result;
    }
    void mount(lv_obj_t* keys, lv_obj_t* field) {
        keys_ = keys;
        field_ = field;
        slideStart_ = Clock::now();
        lv_obj_set_hidden(field_, true);
        lv_obj_set_scrollable(keys, false);
        lv_obj_set_style_bg_opa(keys, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(keys, lv_color_hex(0x5b5b5b), 0);
        lv_obj_set_style_bg_color(keys, lv_color_hex(0xd8d8d8), LV_PART_ITEMS);
        lv_obj_set_style_bg_opa(keys, LV_OPA_COVER, LV_PART_ITEMS);
        lv_obj_set_style_radius(keys, 0, LV_PART_ITEMS);
        lv_obj_set_style_text_color(keys, lv_color_black(), LV_PART_ITEMS);
        lv_obj_set_style_text_font(keys, widgetFont(), LV_PART_ITEMS);
        lv_obj_set_send_draw_task_events(keys, true);
        lv_obj_add_event_cb(
            keys,
            [](lv_event_t* e) {
                static_cast<PasswordKeys*>(lv_event_get_user_data(e))->details(lv_event_get_layer(e));
            },
            LV_EVENT_DRAW_POST, this);
        lv_obj_add_event_cb(
            keys,
            [](lv_event_t* e) {
                auto& self = *static_cast<PasswordKeys*>(lv_event_get_user_data(e));
                auto* task = lv_event_get_draw_task(e);
                auto* base = static_cast<lv_draw_dsc_base_t*>(lv_draw_task_get_draw_dsc(task));
                if (base->part != LV_PART_ITEMS)
                    return;
                if (auto* fill = lv_draw_task_get_fill_dsc(task)) {
                    const auto c = self.fill(base->id1);
                    fill->color = lv_color_make((c >> 11) << 3, ((c >> 5) & 63) << 2, (c & 31) << 3);
                } else if (auto* label = lv_draw_task_get_label_dsc(task)) {
                    if (base->id1 >= special && base->id1 != special + 2) {
                        label->color = lv_color_white();
                        if (base->id1 != special + 4 || self.zoom_)
                            label->opa = LV_OPA_TRANSP;
                    }
                }
            },
            LV_EVENT_DRAW_TASK_ADDED, this);
        lv_obj_remove_event_cb(keys, lv_keyboard_def_event_cb);
        lv_obj_add_event_cb(
            keys,
            [](lv_event_t* e) {
                auto& self = *static_cast<PasswordKeys*>(lv_event_get_user_data(e));
                auto id = lv_buttonmatrix_get_selected_button(self.keys_);
                self.skipRelease_ = self.moving_ || (id < special && !self.zoom_);
                if (self.slide_ == Slide::visible && !self.moving_ && id < special && !self.zoom_) {
                    self.anchor(id);
                    self.zoom(true);
                }
            },
            LV_EVENT_PRESSED, this);
        lv_obj_add_event_cb(keys, key, LV_EVENT_VALUE_CHANGED, this);
        lv_obj_add_event_cb(
            keys, [](lv_event_t* e) { static_cast<PasswordKeys*>(lv_event_get_user_data(e))->layout(); },
            LV_EVENT_SIZE_CHANGED, this);
        map();
        lv_obj_update_layout(keys_);
        layout();
    }
    void dismiss() {
        if (slide_ == Slide::hidden || slide_ == Slide::leaving)
            return;
        slideStart_ = Clock::now() - std::chrono::milliseconds(970 - time_);
        slide_ = Slide::leaving;
        lv_obj_set_hidden(field_, true);
    }
    bool dismissed() const { return slide_ == Slide::hidden; }
    void tick() {
        if (!keys_)
            return;
        const auto now = Clock::now();
        if (slide_ == Slide::entering || slide_ == Slide::leaving) {
            const int elapsed = std::min<int>(
                970, std::chrono::duration_cast<std::chrono::milliseconds>(now - slideStart_).count());
            int time = slide_ == Slide::entering ? elapsed : 970 - elapsed;
            if (time_ != time) {
                time_ = time;
                layout();
            }
            if (elapsed == 970) {
                slide_ = slide_ == Slide::entering ? Slide::visible : Slide::hidden;
                lv_obj_set_hidden(field_, slide_ != Slide::visible);
            }
        }
        if (exposed_ && now >= hide_) {
            lv_textarea_set_password_show_time(field_, 500);
            exposed_ = false;
        }
        if (!moving_)
            return;
        const int step = std::min<int>(
            6, std::chrono::duration_cast<std::chrono::milliseconds>(now - start_).count() / 33);
        const int next = expanding_ ? step : 6 - step;
        if (zoom_ != next) {
            zoom_ = next;
            layout();
        }
        if (step == 6) {
            moving_ = false;
            map();
        }
    }
};
} // namespace stackchan::widgets
