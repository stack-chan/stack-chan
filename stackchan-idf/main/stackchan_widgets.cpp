#include "stackchan_widgets.hpp"
#include "stackchan_lvgl.hpp"
#include "stackchan_widget_font.hpp"
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <new>
#include <src/misc/cache/instance/lv_image_cache.h>
namespace stackchan::widgets {
namespace {
lv_color_t color(uint16_t value) {
    unsigned r = value >> 11, g = (value >> 5) & 63, b = value & 31;
    return lv_color_make((r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2));
}
void plain(lv_obj_t* obj) {
    lv_obj_remove_style_all(obj);
    lv_obj_set_scrollable(obj, false);
    lv_obj_set_clickable(obj, false);
}
} // namespace
#include "stackchan_launcher.inc"
struct Display::Projection {
    std::unique_ptr<Launcher> launcher;
    lv_display_t* display{};
    lv_obj_t* root{};
    std::array<lv_obj_t*, SC_WIDGET_LIMIT> objects{}, labels{};
    expression::WidgetTree tree{};
    expression::DrawerModel* model{};
    lv_obj_t *field{}, *keyboard{};
    lv_indev_t* pointer{};
    lv_point_t keyPoint{};
    uint16_t keyNode{};
    bool keyDown{}, keyCaptured{}, keyReady{};
    unsigned used{};
    int scrollX{}, scrollY{};
    bool trackingScroll{}, scrolled{};
    uint32_t session{}, revision{};
    uint16_t dragged{};
    int lastPercent{-1};
    graphics::LvglLease runtime;
    int drawerEdge = expression::drawerHiddenX;
    void* output{};
    Flush flush{};
    ~Projection() {
        if (pointer)
            lv_indev_delete(pointer);
        if (field)
            lv_textarea_set_text(field, "");
        if (display)
            lv_display_delete(display);
        launcher.reset();
    }
    bool start(uint16_t* pixels, size_t bytes) {
        runtime.acquire();
        display = lv_display_create(320, 196);
        if (!display)
            return false;
        lv_display_set_color_format(display, LV_COLOR_FORMAT_RGB565);
        lv_display_set_buffers(display, pixels, nullptr, bytes, LV_DISPLAY_RENDER_MODE_PARTIAL);
        lv_display_set_user_data(display, this);
        lv_display_set_flush_cb(display, [](lv_display_t* d, const lv_area_t* a, uint8_t* data) {
            auto& self = *static_cast<Projection*>(lv_display_get_user_data(d));
            const int width = lv_area_get_width(a);
            const int stride = int(lv_draw_buf_width_to_stride(width, LV_COLOR_FORMAT_RGB565) / 2);
            const int height = lv_area_get_height(a);
            auto* pixels = reinterpret_cast<uint16_t*>(data);
            if (stride == width) {
                self.flush(self.output, {pixels, width, height, width, a->x1, a->y1 + 44});
            } else {
                for (int y = 0; y < height; ++y)
                    self.flush(self.output, {pixels + y * stride, width, 1, width, a->x1, a->y1 + 44 + y});
            }
            lv_display_flush_ready(d);
        });
        root = lv_display_get_screen_active(display);
        plain(root);
        lv_obj_set_style_text_font(root, widgetFont(), LV_PART_MAIN);
        lv_obj_set_style_bg_color(root, lv_color_white(), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(root, LV_OPA_COVER, LV_PART_MAIN);
        return true;
    }
    bool sync() {
        for (unsigned i = 0; i < tree.count; i++) {
            const auto& n = tree.nodes[i];
            if (i < used) {
                lv_obj_set_pos(objects[i], n.bounds.x, n.bounds.y);
                if (n.kind == SC_WIDGET_SLIDER && dragged != n.id)
                    lv_slider_set_value(lv_obj_get_child(objects[i], 0), n.color, LV_ANIM_OFF);
                if (labels[i] && std::strcmp(lv_label_get_text(labels[i]), n.text))
                    lv_label_set_text(labels[i], n.text);
                continue;
            }
            auto parent = n.parent ? objects[n.parent - 1] : root;
            auto obj = n.kind == SC_WIDGET_BUTTON ? lv_button_create(parent) : lv_obj_create(parent);
            if (!obj)
                return false;
            objects[i] = obj;
            plain(obj);
            lv_obj_set_pos(obj, n.bounds.x, n.bounds.y);
            lv_obj_set_size(obj, n.bounds.width, n.bounds.height);
            if (n.kind == SC_WIDGET_TEXT) {
                auto label = lv_label_create(obj);
                if (!label)
                    return false;
                labels[i] = label;
                lv_obj_set_style_text_font(label, widgetFont(), LV_PART_MAIN);
                lv_label_set_text(label, n.text);
                lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_CLIP);
                lv_obj_set_width(label, n.bounds.width);
                lv_obj_set_style_text_color(label, color(n.color), LV_PART_MAIN);
                lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
                lv_obj_center(label);
            } else if (n.kind == SC_WIDGET_PASSWORD) {
                keyNode = n.id;
                field = lv_textarea_create(obj);
                keyboard = lv_keyboard_create(obj);
                pointer = lv_indev_create();
                if (!field || !keyboard || !pointer)
                    return false;
                lv_obj_set_size(field, n.bounds.width, 26);
                lv_obj_set_style_text_font(field, widgetFont(), LV_PART_MAIN);
                lv_obj_set_style_text_font(keyboard, widgetFont(), LV_PART_ITEMS);
                lv_textarea_set_one_line(field, true);
                lv_textarea_set_password_mode(field, true);
                lv_textarea_set_password_show_time(field, 0);
                lv_textarea_set_password_bullet(field, "*");
                static constexpr auto printable = [] {
                    std::array<char, 96> chars{};
                    for (unsigned j = 0; j < 95; ++j)
                        chars[j] = char(32 + j);
                    return chars;
                }();
                lv_textarea_set_accepted_chars(field, printable.data());
                lv_textarea_set_max_length(field, 64);
                lv_obj_align(keyboard, LV_ALIGN_TOP_LEFT, 0, 26);
                lv_obj_set_size(keyboard, n.bounds.width, n.bounds.height - 26);
                lv_keyboard_set_textarea(keyboard, field);
                lv_indev_set_type(pointer, LV_INDEV_TYPE_POINTER);
                lv_indev_set_display(pointer, display);
                lv_indev_set_mode(pointer, LV_INDEV_MODE_EVENT);
                lv_indev_set_user_data(pointer, this);
                lv_indev_set_read_cb(pointer, [](lv_indev_t* indev, lv_indev_data_t* data) {
                    auto& self = *static_cast<Projection*>(lv_indev_get_user_data(indev));
                    data->point = self.keyPoint;
                    data->state = self.keyDown ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
                });
                lv_obj_add_event_cb(
                    field,
                    [](lv_event_t* e) {
                        auto& self = *static_cast<Projection*>(lv_event_get_user_data(e));
                        self.model->updatePassword(self.session, self.keyNode,
                                                   lv_textarea_get_text(self.field));
                    },
                    LV_EVENT_VALUE_CHANGED, this);
                lv_obj_add_event_cb(
                    keyboard,
                    [](lv_event_t* e) {
                        auto& self = *static_cast<Projection*>(lv_event_get_user_data(e));
                        self.keyReady = true;
                    },
                    LV_EVENT_READY, this);
            } else if (n.kind == SC_WIDGET_SLIDER) {
                auto track = lv_slider_create(obj);
                if (!track)
                    return false;
                lv_obj_set_clickable(track, false);
                lv_obj_set_size(track, n.bounds.width - 24, 6);
                lv_obj_center(track);
                lv_slider_set_range(track, 0, 100);
                lv_slider_set_value(track, n.color, LV_ANIM_OFF);
                lv_obj_set_style_bg_color(track, color(0x4a8b), LV_PART_MAIN);
                lv_obj_set_style_bg_color(track, color(0x247f), LV_PART_INDICATOR);
                lv_obj_set_style_bg_color(track, color(0x247f), LV_PART_KNOB);
                lv_obj_set_clickable(obj, true);
                lv_obj_set_user_data(obj, &tree.nodes[i]);
            } else {
                lv_obj_set_style_bg_color(obj, color(n.color), LV_PART_MAIN);
                lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, LV_PART_MAIN);
                if (n.kind == SC_WIDGET_BUTTON) {
                    lv_obj_set_clickable(obj, true);
                    lv_obj_set_user_data(obj, &tree.nodes[i]);
                }
            }
            ++used;
        }
        lv_obj_update_layout(root);
        return true;
    }
};
Display::Display() = default;
Display::~Display() = default;
void Display::reset() {
    view_.reset();
}
uint32_t Display::session() const {
    return view_ ? view_->session : 0;
}
#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
const sc_widget* Display::presentedNode(unsigned i) const {
    return view_ && i < view_->used ? &view_->tree.nodes[i] : nullptr;
}
#endif
void Display::beginScroll(int x, int y) {
    if (!view_)
        return;
    auto& v = *view_;
    v.scrolled = v.trackingScroll = false;
    if (v.drawerEdge != expression::drawerHiddenX || x < 0 || x >= 320 || y < 0 || y >= 196)
        return;
    for (unsigned i = 0; i < v.used; ++i) {
        if (v.tree.nodes[i].kind != SC_WIDGET_SCROLL_REGION)
            continue;
        lv_area_t bounds{};
        lv_obj_get_coords(v.objects[i], &bounds);
        if (x < bounds.x1 || x > bounds.x2 || y < bounds.y1 || y > bounds.y2)
            continue;
        v.scrollX = x;
        v.scrollY = y;
        v.trackingScroll = true;
        return;
    }
}
int Display::moveScroll(int x, int y) {
    if (!view_ || !view_->trackingScroll)
        return 0;
    auto& v = *view_;
    const int dy = v.scrollY - y;
    if (!v.scrolled && std::abs(x - v.scrollX) > 12 && std::abs(x - v.scrollX) > std::abs(dy)) {
        v.trackingScroll = false;
        return 0;
    }
    int rows = std::clamp(dy / SC_WIDGET_SCROLL_PIXELS, -15, 15);
    if (rows) {
        v.scrollY -= rows * SC_WIDGET_SCROLL_PIXELS;
        v.scrolled = true;
    }
    return rows;
}
bool Display::endScroll() {
    if (!view_)
        return false;
    view_->trackingScroll = false;
    const bool consumed = view_->scrolled;
    view_->scrolled = false;
    return consumed;
}
uint16_t Display::button(uint32_t owner, int x, int y) const {
    if (!owner || !view_ || view_->session != owner || x < 0 || x >= 320 || y < 0 || y >= 196)
        return 0;
    lv_point_t p{x, y};
    auto obj = lv_indev_search_obj(view_->root, &p);
    const auto* node = obj ? static_cast<const sc_widget*>(lv_obj_get_user_data(obj)) : nullptr;
    return node && node->kind == SC_WIDGET_BUTTON ? node->id : 0;
}
uint32_t Display::slide(Drag phase, int x, int y, bool enabled) {
    if (!view_)
        return 0;
    auto& v = *view_;
    if (!enabled) {
        if (!v.dragged)
            return 0;
        auto id = v.dragged;
        v.dragged = 0;
        auto percent = v.tree.nodes[id - 1].color;
        lv_slider_set_value(lv_obj_get_child(v.objects[id - 1], 0), percent, LV_ANIM_OFF);
        return SC_WIDGET_SLIDE_BASE + (unsigned(id) << 8) + percent;
    }
    if (phase == Drag::begin) {
        v.dragged = 0;
        v.lastPercent = -1;
        lv_point_t p{x, y};
        auto obj = lv_indev_search_obj(v.root, &p);
        const auto* n = obj ? static_cast<const sc_widget*>(lv_obj_get_user_data(obj)) : nullptr;
        if (n && n->kind == SC_WIDGET_SLIDER)
            v.dragged = n->id;
    }
    if (!v.dragged)
        return 0;
    auto obj = v.objects[v.dragged - 1];
    lv_area_t area;
    lv_obj_get_coords(obj, &area);
    const int width = lv_area_get_width(&area) - 24;
    const int p = std::clamp<int>(((x - area.x1 - 12) * 100 + width / 2) / width, 0, 100);
    const unsigned id = v.dragged;
    if (phase == Drag::end)
        v.dragged = 0;
    else if (p == v.lastPercent)
        return 0;
    lv_slider_set_value(lv_obj_get_child(obj, 0), p, LV_ANIM_OFF);
    v.lastPercent = p;
    return SC_WIDGET_SLIDE_BASE + (id << 8) + (phase == Drag::end ? 128 : 0) + unsigned(p);
}
bool Display::keyboardPointer(bool down, int x, int y, bool enabled, uint16_t& confirm) {
    if (!view_ || !view_->pointer)
        return false;
    auto& v = *view_;
    if (!v.keyCaptured) {
        if (!down || !enabled)
            return false;
        lv_area_t area;
        lv_obj_get_coords(v.objects[v.keyNode - 1], &area);
        if (x < area.x1 || x > area.x2 || y < area.y1 || y > area.y2)
            return false;
        v.keyCaptured = true;
    }
    v.keyPoint = {x, y};
    v.keyDown = down && enabled;
    lv_indev_read(v.pointer);
    if (!v.keyDown) {
        if (enabled && v.keyReady)
            confirm = v.keyNode;
        v.keyReady = v.keyCaptured = false;
    }
    return true;
}
bool Display::draw(expression::DrawerModel& model, const expression::DrawerSnapshot& screen, uint16_t* pixels,
                   size_t bytes, bool invalidate, void* output, Flush flush) {
    const bool launcher = screen.screen == expression::ScreenKind::launcher;
    if ((!launcher && (!screen.mainSession || !screen.widgetRevision)) || !flush)
        return false;
    if (!view_ || bool(view_->launcher) != launcher || view_->session != screen.mainSession) {
        reset();
        view_.reset(new (std::nothrow) Projection);
        if (!view_ || !view_->start(pixels, bytes)) {
            reset();
            return false;
        }
        if (launcher) {
            view_->launcher.reset(new (std::nothrow) Launcher);
            if (!view_->launcher || !view_->launcher->start(view_->root)) {
                reset();
                return false;
            }
        }
        view_->session = screen.mainSession;
        invalidate = true;
    }
    auto& v = *view_;
    if (launcher) {
        if (!v.launcher->sync(screen)) {
            reset();
            return false;
        }
    } else if (v.revision != screen.widgetRevision) {
        if (!model.copyWidgets(screen.mainSession, screen.widgetRevision, v.tree))
            return false;
        v.model = &model;
        if (!v.sync()) {
            reset();
            return false;
        }
        v.revision = screen.widgetRevision;
    }
    if (invalidate || v.drawerEdge != screen.drawerEdge)
        lv_obj_invalidate(v.root);
    v.drawerEdge = screen.drawerEdge;
    v.output = output;
    v.flush = flush;
    lv_refr_now(v.display);
    v.output = nullptr;
    v.flush = nullptr;
    return true;
}
} // namespace stackchan::widgets
