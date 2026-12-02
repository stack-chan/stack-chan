#pragma once
#include "stackchan/drawer_model.hpp"
#include "stackchan_lvgl.hpp"
#include "stackchan_widget_font.hpp"
#include <algorithm>
#include <memory>
#include <new>

namespace stackchan::widgets {
class FaceButtonDisplay {
    graphics::LvglLease lease_;
    lv_display_t* display_{};
    lv_obj_t* button_{};
    std::unique_ptr<uint32_t[]> pixels_;
    uint32_t token_{};
    int stride_{};
    bool pressed_{};
    static lv_color_t color(uint16_t value) {
        const unsigned r = value >> 11, g = (value >> 5) & 63, b = value & 31;
        return lv_color_make((r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2));
    }
    void reset() {
        if (display_)
            lv_display_delete(display_);
        display_ = nullptr;
        button_ = nullptr;
        pixels_.reset();
        token_ = 0;
        lease_.release();
    }

  public:
    ~FaceButtonDisplay() { reset(); }
    void update(const expression::DrawerSnapshot& menu) {
        const auto& spec = menu.faceButton;
        if (!spec.token || menu.screen != expression::ScreenKind::face) {
            reset();
            return;
        }
        if (token_ == spec.token && pressed_ == menu.faceButtonPressed)
            return;
        if (token_ != spec.token) {
            reset();
            lease_.acquire();
            auto* previous = lv_display_get_default();
            display_ = lv_display_create(spec.width, spec.height);
            if (previous)
                lv_display_set_default(previous);
            if (!display_) {
                reset();
                return;
            }
            lv_display_set_color_format(display_, LV_COLOR_FORMAT_RGB565);
            stride_ = int(lv_draw_buf_width_to_stride(spec.width, LV_COLOR_FORMAT_RGB565)) / 2;
            const size_t bytes = size_t(stride_) * spec.height * 2;
            pixels_.reset(new (std::nothrow) uint32_t[(bytes + 3) / 4]);
            if (!pixels_) {
                reset();
                return;
            }
            lv_display_set_buffers(display_, pixels_.get(), nullptr, bytes, LV_DISPLAY_RENDER_MODE_FULL);
            lv_display_set_flush_cb(display_, [](lv_display_t* display, const lv_area_t*, uint8_t*) {
                lv_display_flush_ready(display);
            });
            auto* root = lv_display_get_screen_active(display_);
            lv_obj_remove_style_all(root);
            button_ = lv_button_create(root);
            if (!button_) {
                reset();
                return;
            }
            lv_obj_remove_style_all(button_);
            lv_obj_set_size(button_, spec.width, spec.height);
            lv_obj_set_style_bg_opa(button_, LV_OPA_COVER, 0);
            lv_obj_set_style_bg_color(button_, color(spec.normal), 0);
            lv_obj_set_style_bg_color(button_, color(spec.pressed), LV_STATE_PRESSED);
            auto* text = lv_label_create(button_);
            if (!text) {
                reset();
                return;
            }
            lv_obj_remove_style_all(text);
            lv_obj_set_style_text_font(text, widgetFont(), 0);
            lv_obj_set_style_text_color(text, color(spec.foreground), 0);
            lv_label_set_text(text, spec.label);
            lv_obj_center(text);
            token_ = spec.token;
        }
        pressed_ = menu.faceButtonPressed;
        if (pressed_)
            lv_obj_add_state(button_, LV_STATE_PRESSED);
        else
            lv_obj_remove_state(button_, LV_STATE_PRESSED);
        lv_refr_now(display_);
    }
    void compose(expression::Surface surface, const sc_face_button& spec) const {
        if (!token_ || token_ != spec.token)
            return;
        const auto x0 = std::max<int>(spec.x, surface.originX);
        const auto x1 = std::min(spec.x + spec.width, surface.originX + surface.width);
        if (x1 <= x0)
            return;
        auto* src = reinterpret_cast<const uint16_t*>(pixels_.get());
        for (int y = std::max<int>(spec.y, surface.originY);
             y < std::min(spec.y + spec.height, surface.originY + surface.height); ++y)
            std::copy_n(src + (y - spec.y) * stride_ + x0 - spec.x, x1 - x0,
                        surface.pixels + (y - surface.originY) * surface.stride + x0 - surface.originX);
    }
};
} // namespace stackchan::widgets
