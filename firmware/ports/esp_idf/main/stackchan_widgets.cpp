#include "stackchan_widgets.hpp"
#include "stackchan_lvgl.hpp"
#include "stackchan_password_keys.hpp"
#include "stackchan_widget_font.hpp"
#include "stackchan_widget_round_rect.hpp"
#include "stackchan_widget_slider.hpp"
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
void disableAction(lv_obj_t* obj, const sc_widget& node) {
    lv_obj_set_clickable(obj, false);
    lv_obj_remove_state(obj, LV_STATE_PRESSED);
    if (node.kind != SC_WIDGET_STYLED_BUTTON && node.text[0]) {
        auto* icon = lv_obj_get_child(obj, 0);
        lv_obj_set_style_image_recolor(icon, color(0xbe19), LV_PART_MAIN);
        lv_obj_set_style_image_recolor_opa(icon, LV_OPA_COVER, LV_PART_MAIN);
    }
}
bool styledBox(lv_obj_t* obj, const sc_widget& node) {
    sc_widget_box_caption box;
    std::memcpy(&box, node.text, sizeof(box));
    const auto& style = box.style;
    lv_obj_set_style_bg_color(obj, color(node.color), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(obj, style.opacity, LV_PART_MAIN);
    lv_obj_set_style_border_width(obj, style.border_width, LV_PART_MAIN);
    lv_obj_set_style_border_color(obj, color(style.border), LV_PART_MAIN);
    if (node.kind == SC_WIDGET_STYLED_BUTTON) {
        lv_obj_set_clickable(obj, true);
        lv_obj_set_style_bg_color(obj, color(style.pressed), LV_STATE_PRESSED);
    }
    if (!box.caption[0])
        return true;
    auto* label = lv_label_create(obj);
    if (!label)
        return false;
    lv_obj_set_clickable(label, false);
    lv_obj_set_style_text_font(label, widgetFont(), LV_PART_MAIN);
    lv_obj_set_style_text_color(label, color(style.foreground), LV_PART_MAIN);
    lv_label_set_text(label, box.caption);
    lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_CLIP);
    if (style.left_aligned) {
        lv_obj_set_width(label, node.bounds.width - style.inset - style.border_width);
        lv_obj_align(label, LV_ALIGN_LEFT_MID, style.inset - style.border_width, 0);
    } else {
        lv_obj_center(label);
    }
    return true;
}
void drawLevel(lv_event_t* event) {
    auto* obj = static_cast<lv_obj_t*>(lv_event_get_target(event));
    const auto* row = static_cast<const sc_widget*>(lv_obj_get_user_data(obj));
    if (!row->color)
        return;
    auto* layer = lv_event_get_layer(event);
    lv_area_t area;
    lv_obj_get_coords(obj, &area);
    lv_draw_rect_dsc_t fill;
    lv_draw_rect_dsc_init(&fill);
    fill.bg_color = color(0x31a7);
    lv_area_t line{area.x1, area.y2, area.x2, area.y2};
    lv_draw_rect(layer, &fill, &line);
    for (int i = 0; i < 4; ++i) {
        const int left = area.x1 + 10 + 6 * i;
        const int bottom = area.y1 + (row->bounds.height - 40) / 2 + 28;
        lv_area_t bar{left, bottom - 4 - 4 * i, left + 3, bottom};
        fill.bg_color = color(i < row->color ? 0xffff : 0x632d);
        lv_draw_rect(layer, &fill, &bar);
    }
}
void drawStencil(lv_event_t* event) {
    auto* obj = static_cast<lv_obj_t*>(lv_event_get_target(event));
    const auto* node = static_cast<const sc_widget*>(lv_obj_get_user_data(obj));
    lv_area_t area;
    lv_obj_get_coords(obj, &area);
    lv_draw_rect_dsc_t fill;
    lv_draw_rect_dsc_init(&fill);
    fill.bg_color = color(node->color);
    auto* layer = lv_event_get_layer(event);
    for (unsigned i = 0; i < sizeof(node->text); i += sizeof(sc_widget_span)) {
        sc_widget_span span;
        std::memcpy(&span, node->text + i, sizeof(span));
        if (!span.width)
            break;
        lv_area_t box{area.x1 + span.x, area.y1 + span.y, area.x1 + span.x + span.width - 1,
                      area.y1 + span.y + span.height - 1};
        lv_draw_rect(layer, &fill, &box);
    }
}
void updateLevel(lv_obj_t* obj, lv_obj_t* label, const sc_widget& row) {
    lv_obj_set_clickable(obj, row.color != 0);
    lv_obj_set_style_bg_color(obj, color(row.color ? 0x2125 : 0x1082), LV_PART_MAIN);
    const int inset = row.color ? 42 : 12;
    lv_obj_set_width(label, row.bounds.width - inset - 10);
    lv_obj_set_style_text_color(label, color(row.color ? 0xffff : 0xbe19), LV_PART_MAIN);
    lv_obj_align(label, LV_ALIGN_LEFT_MID, inset, row.color ? -10 : 0);
    lv_obj_invalidate(obj);
}
} // namespace
#include "stackchan_launcher.inc"
struct Display::Projection {
    std::unique_ptr<Launcher> launcher;
    lv_display_t* display{};
    lv_obj_t* root{};
    std::array<lv_obj_t*, SC_WIDGET_LIMIT> objects{}, labels{};
    std::array<std::unique_ptr<LauncherIcon>, SC_MINI_ICON_COUNT> icons{};
    expression::WidgetTree tree{};
    std::unique_ptr<thumbnail::Image> thumbnail;
    lv_image_dsc_t imageDescriptor{};
    uint32_t thumbnailRevision{};
    expression::DrawerModel* model{};
    lv_obj_t *field{}, *keyboard{};
    PasswordKeys passwordKeys;
    lv_indev_t* pointer{};
    lv_point_t keyPoint{};
    uint16_t keyNode{};
    uint32_t submitEvent{};
    bool keyDown{}, keyCaptured{}, keyReady{};
    unsigned used{};
    int scrollX{}, scrollY{};
    bool trackingScroll{}, scrolled{}, pixelScroll{};
    uint32_t session{}, revision{};
    uint16_t dragged{};
    uint16_t pressedButton{};
    int pressX{}, pressY{};
    int lastPercent{-1};
    graphics::LvglLease runtime;
    int drawerEdge = expression::drawerHiddenX;
    int originY{44};
    void* output{};
    Flush flush{};
    ~Projection() {
        if (pointer)
            lv_indev_delete(pointer);
        if (field)
            lv_textarea_set_text(field, "");
        if (display)
            lv_display_delete(display);
        if (thumbnail)
            lv_image_cache_drop(&imageDescriptor);
        for (auto& icon : icons)
            if (icon)
                lv_image_cache_drop(&icon->image);
        launcher.reset();
    }
    bool start(uint16_t* pixels, size_t bytes) {
        runtime.acquire();
        display = lv_display_create(320, 240 - originY);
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
                self.flush(self.output, {pixels, width, height, width, a->x1, a->y1 + self.originY});
            } else {
                for (int y = 0; y < height; ++y)
                    self.flush(self.output,
                               {pixels + y * stride, width, 1, width, a->x1, a->y1 + self.originY + y});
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
    bool addIcon(lv_obj_t* parent, const sc_widget& node) {
        for (unsigned i = SC_MINI_ICON_PLAY; i < SC_MINI_ICON_COUNT; ++i) {
            if (expression::miniAppIcon(i) != node.text)
                continue;
            auto& asset = icons[i];
            if (!asset)
                asset.reset(new (std::nothrow) LauncherIcon(uint8_t(i)));
            auto* image = asset ? lv_image_create(parent) : nullptr;
            if (!image)
                return false;
            lv_obj_set_clickable(image, false);
            lv_image_set_src(image, &asset->image);
            const bool centered = node.kind == SC_WIDGET_PLAIN_BUTTON || node.kind == SC_WIDGET_ICON;
            lv_obj_set_pos(image, centered ? (node.bounds.width - 32) / 2 : 8, (node.bounds.height - 32) / 2);
            return true;
        }
        return false;
    }
    bool sync() {
        for (unsigned i = 0; i < tree.count; i++) {
            const auto& n = tree.nodes[i];
            if (i < used) {
                lv_obj_set_pos(objects[i], n.bounds.x, n.bounds.y);
                if ((tree.disabledButtons & (1u << i)) && lv_obj_has_flag(objects[i], LV_OBJ_FLAG_CLICKABLE))
                    disableAction(objects[i], n);
                if ((sc_widget_is_slider(n.kind) || n.kind == SC_WIDGET_SEEK_DISABLED) && dragged != n.id)
                    slider::set(lv_obj_get_child(objects[i], 0), n.color);
                if (labels[i] && std::strcmp(lv_label_get_text(labels[i]), tree.text(i)))
                    lv_label_set_text(labels[i], tree.text(i));
                if (n.kind == SC_WIDGET_PARAGRAPH && tree.lineHeights[i])
                    lv_obj_set_style_text_line_space(labels[i], int(tree.lineHeights[i]) - settingsFont()->line_height, LV_PART_MAIN);
                if (n.kind == SC_WIDGET_LEVEL_ROW)
                    updateLevel(objects[i], labels[i], n);
                if (n.kind == SC_WIDGET_BUTTON || n.kind == SC_WIDGET_ACTION_BUTTON ||
                    n.kind == SC_WIDGET_ROW_BUTTON) {
                    lv_obj_set_style_bg_color(objects[i], color(n.color), LV_PART_MAIN);
                    if (n.kind == SC_WIDGET_ROW_BUTTON)
                        lv_obj_set_style_border_color(objects[i], color(n.color == 0x31a7 ? 0x4a8b : 0x31a7),
                                                      LV_PART_MAIN);
                }
                continue;
            }
            auto parent = n.parent ? objects[n.parent - 1] : root;
            auto obj = sc_widget_is_button(n.kind) ? lv_button_create(parent) : lv_obj_create(parent);
            if (!obj)
                return false;
            objects[i] = obj;
            plain(obj);
            lv_obj_set_pos(obj, n.bounds.x, n.bounds.y);
            lv_obj_set_size(obj, n.bounds.width, n.bounds.height);
            if (n.kind == SC_WIDGET_STYLED_BOX || n.kind == SC_WIDGET_STYLED_BUTTON) {
                if (!styledBox(obj, n))
                    return false;
                if (n.kind == SC_WIDGET_STYLED_BUTTON) {
                    lv_obj_set_user_data(obj, &tree.nodes[i]);
                    if (tree.disabledButtons & (1u << i))
                        disableAction(obj, n);
                }
            } else if (sc_widget_is_label(n.kind) || n.kind == SC_WIDGET_LEVEL_ROW) {
                auto label = lv_label_create(obj);
                if (!label)
                    return false;
                labels[i] = label;
                auto* font = n.kind == SC_WIDGET_BRAND_TEXT ? brandFont() : n.kind == SC_WIDGET_TEXT ? widgetFont() : settingsFont();
                lv_obj_set_style_text_font(label, font, LV_PART_MAIN);
                lv_label_set_text(label, tree.text(i));
                lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_CLIP);
                lv_obj_set_width(label, n.bounds.width);
                lv_obj_set_style_text_color(label, color(n.color), LV_PART_MAIN);
                lv_obj_set_style_text_align(
                    label, n.kind == SC_WIDGET_LEFT_TEXT ? LV_TEXT_ALIGN_LEFT : LV_TEXT_ALIGN_CENTER,
                    LV_PART_MAIN);
                lv_obj_center(label);
                if (n.kind == SC_WIDGET_PARAGRAPH) {
                    if (tree.lineHeights[i])
                        lv_obj_set_style_text_line_space(label, int(tree.lineHeights[i]) - font->line_height, LV_PART_MAIN);
                    lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_WRAP);
                    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_LEFT, LV_PART_MAIN);
                    lv_obj_align(label, LV_ALIGN_TOP_LEFT, 0, -1);
                }
                if (n.kind == SC_WIDGET_LEVEL_ROW) {
                    lv_obj_set_user_data(obj, &tree.nodes[i]);
                    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_LEFT, LV_PART_MAIN);
                    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, LV_PART_MAIN);
                    lv_obj_add_event_cb(obj, drawLevel, LV_EVENT_DRAW_MAIN, nullptr);
                    updateLevel(obj, label, n);
                }
            } else if (n.kind == SC_WIDGET_IMAGE64) {
                auto* image = lv_image_create(obj);
                if (!image)
                    return false;
                lv_obj_set_clickable(image, false);
            } else if (n.kind == SC_WIDGET_ICON) {
                if (!addIcon(obj, n))
                    return false;
            } else if (n.kind == SC_WIDGET_STENCIL) {
                lv_obj_set_user_data(obj, &tree.nodes[i]);
                lv_obj_add_event_cb(obj, drawStencil, LV_EVENT_DRAW_MAIN, nullptr);
            } else if (n.kind == SC_WIDGET_PASSWORD) {
                keyNode = n.id;
                field = lv_textarea_create(obj);
                keyboard = lv_keyboard_create(obj);
                pointer = lv_indev_create();
                if (!field || !keyboard || !pointer)
                    return false;
                lv_obj_remove_style_all(keyboard);
                lv_obj_remove_style_all(field);
                lv_obj_set_style_bg_color(field, lv_color_white(), 0);
                lv_obj_set_style_bg_opa(field, LV_OPA_COVER, 0);
                lv_obj_set_style_text_color(field, lv_color_black(), 0);
                lv_obj_set_pos(field, 12, 0);
                lv_obj_set_style_text_font(field, widgetFont(), LV_PART_MAIN);
                lv_textarea_set_one_line(field, true);
                lv_obj_set_size(field, n.bounds.width - 24, 20);
                lv_textarea_set_password_mode(field, true);
                lv_textarea_set_password_show_time(field, 500);
                lv_textarea_set_password_bullet(field, "*");
                static constexpr auto printable = [] {
                    std::array<char, 96> chars{};
                    for (unsigned j = 0; j < 95; ++j)
                        chars[j] = char(32 + j);
                    return chars;
                }();
                lv_textarea_set_accepted_chars(field, printable.data());
                lv_textarea_set_max_length(field, 64);
                lv_obj_align(keyboard, LV_ALIGN_TOP_LEFT, 0, 24);
                lv_obj_set_size(keyboard, n.bounds.width, n.bounds.height - 24);
                lv_keyboard_set_textarea(keyboard, field);
                passwordKeys.mount(keyboard, field);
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
            } else if (sc_widget_is_slider(n.kind) || n.kind == SC_WIDGET_SEEK_DISABLED) {
                if (!slider::create(obj, n.bounds.width, n.color, n.kind != SC_WIDGET_SLIDER,
                                    n.kind != SC_WIDGET_SEEK_DISABLED))
                    return false;
                lv_obj_set_clickable(obj, n.kind != SC_WIDGET_SEEK_DISABLED);
                lv_obj_set_user_data(obj, &tree.nodes[i]);
            } else {
                lv_obj_set_style_bg_color(
                    obj, color(n.kind == SC_WIDGET_SCROLL_REGION && n.color == 1 ? 0x1082 : n.color),
                    LV_PART_MAIN);
                lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, LV_PART_MAIN);
                if (sc_widget_is_button(n.kind)) {
                    if (n.text[0] && !addIcon(obj, n))
                        return false;
                    lv_obj_set_clickable(obj, true);
                    if (tree.disabledButtons & (1u << i))
                        disableAction(obj, n);
                    lv_obj_set_user_data(obj, &tree.nodes[i]);
                    if (n.kind == SC_WIDGET_FLAT_BUTTON)
                        lv_obj_set_style_bg_color(obj, color(n.color == 0x231d ? 0x1a7b : 0xcebc),
                                                  LV_STATE_PRESSED);
                    if (n.kind == SC_WIDGET_ACTION_BUTTON)
                        round_rect::install(obj, n.bounds.width, n.bounds.height);
                    if (n.kind == SC_WIDGET_PLAIN_BUTTON)
                        lv_obj_set_style_bg_opa(obj, LV_OPA_TRANSP, LV_PART_MAIN);
                    if (n.kind == SC_WIDGET_ACTION_BUTTON || n.kind == SC_WIDGET_ROW_BUTTON)
                        lv_obj_set_style_bg_color(obj, color(0x31a7), LV_STATE_PRESSED);
                    if (n.kind == SC_WIDGET_ROW_BUTTON) {
                        lv_obj_set_style_border_width(obj, 1, LV_PART_MAIN);
                        lv_obj_set_style_border_side(obj, LV_BORDER_SIDE_BOTTOM, LV_PART_MAIN);
                        lv_obj_set_style_border_color(obj, color(n.color == 0x31a7 ? 0x4a8b : 0x31a7),
                                                      LV_PART_MAIN);
                        lv_obj_set_style_border_color(obj, color(0x4a8b), LV_STATE_PRESSED);
                    }
                }
            }
            ++used;
        }
        if (tree.imageNode && tree.imageRevision != thumbnailRevision) {
            if (!thumbnail)
                thumbnail.reset(new (std::nothrow) thumbnail::Image);
            if (!thumbnail || !model->copyThumbnail(session, tree.imageRevision, *thumbnail))
                return false;
            imageDescriptor.header.magic = LV_IMAGE_HEADER_MAGIC;
            imageDescriptor.header.cf = LV_COLOR_FORMAT_RGB565;
            imageDescriptor.header.w = imageDescriptor.header.h = 64;
            imageDescriptor.header.stride = 128;
            imageDescriptor.data_size = sizeof(thumbnail->pixels);
            imageDescriptor.data = reinterpret_cast<const uint8_t*>(thumbnail->pixels);
            lv_image_cache_drop(&imageDescriptor);
            lv_image_set_src(lv_obj_get_child(objects[tree.imageNode - 1], 0), &imageDescriptor);
            thumbnailRevision = tree.imageRevision;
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
int Display::originY() const {
    return view_ ? view_->originY : 44;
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
    if (v.drawerEdge != expression::drawerHiddenX || x < 0 || x >= 320 || y < 0 || y >= 240 - v.originY)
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
        v.pixelScroll = v.tree.nodes[i].color == 1;
        v.trackingScroll = true;
        return;
    }
}
int Display::moveScroll(int x, int y) {
    if (!view_ || !view_->trackingScroll)
        return 0;
    auto& v = *view_;
    const int dy = v.scrollY - y;
    if (v.pixelScroll) {
        if (!v.scrolled && std::abs(dy) < 8)
            return 0;
        v.scrolled = true;
        v.scrollY = y;
        return std::clamp(dy, -239, 239);
    }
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
uint32_t Display::scrollEvent(int delta) const {
    return uint32_t((view_ && view_->pixelScroll ? SC_WIDGET_PIXEL_SCROLL_ZERO : SC_WIDGET_SCROLL_ZERO) +
                    delta);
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
    if (!owner || !view_ || view_->session != owner || x < 0 || x >= 320 || y < 0 || y >= 240 - originY())
        return 0;
    lv_point_t p{x, y};
    auto obj = lv_indev_search_obj(view_->root, &p);
    const auto* node = obj ? static_cast<const sc_widget*>(lv_obj_get_user_data(obj)) : nullptr;
    return node && sc_widget_is_button(node->kind) ? node->id : 0;
}
uint16_t Display::buttonPointer(Drag phase, int x, int y, bool enabled) {
    if (!view_)
        return 0;
    auto& v = *view_;
    if (phase == Drag::begin && enabled) {
        v.pressedButton = button(v.session, x, y);
        v.pressX = x;
        v.pressY = y;
        if (v.pressedButton)
            lv_obj_add_state(v.objects[v.pressedButton - 1], LV_STATE_PRESSED);
        return 0;
    }
    const auto id = v.pressedButton;
    if (!id)
        return 0;
    const auto kind = v.tree.nodes[id - 1].kind;
    const bool moved =
        kind == SC_WIDGET_FLAT_BUTTON ? std::abs(x - v.pressX) + std::abs(y - v.pressY) > 12
        : kind == SC_WIDGET_LEVEL_ROW
            ? std::abs(y - v.pressY) >= 8
            : kind != SC_WIDGET_BUTTON && (std::abs(x - v.pressX) > 8 || std::abs(y - v.pressY) > 8);
    if (phase == Drag::move && enabled && !moved)
        return 0;
    lv_obj_remove_state(v.objects[id - 1], LV_STATE_PRESSED);
    v.pressedButton = 0;
    return phase == Drag::end && enabled && !moved && button(v.session, x, y) == id ? id : 0;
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
        slider::set(lv_obj_get_child(v.objects[id - 1], 0), percent);
        return SC_WIDGET_SLIDE_BASE + (unsigned(id) << 8) + percent;
    }
    if (phase == Drag::begin) {
        v.dragged = 0;
        v.lastPercent = -1;
        lv_point_t p{x, y};
        auto obj = lv_indev_search_obj(v.root, &p);
        const auto* n = obj ? static_cast<const sc_widget*>(lv_obj_get_user_data(obj)) : nullptr;
        if (n && sc_widget_is_slider(n->kind))
            v.dragged = n->id;
    }
    if (!v.dragged)
        return 0;
    auto obj = v.objects[v.dragged - 1];
    lv_area_t area;
    lv_obj_get_coords(obj, &area);
    const int p = slider::percentAt(x - area.x1, lv_area_get_width(&area),
                                    v.tree.nodes[v.dragged - 1].kind == SC_WIDGET_SEEK ? 8 : slider::inset);
    const unsigned id = v.dragged;
    if (phase == Drag::end)
        v.dragged = 0;
    else if (p == v.lastPercent)
        return 0;
    slider::set(lv_obj_get_child(obj, 0), unsigned(p));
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
bool Display::deferPasswordSubmit(uint32_t owner, uint32_t event) {
    if (!view_ || !view_->keyNode || view_->session != owner)
        return false;
    const auto confirm = view_->tree.nodes[view_->keyNode - 1].color;
    if (event != SC_WIDGET_TAP_BASE + view_->keyNode && (!confirm || event != SC_WIDGET_TAP_BASE + confirm))
        return false;
    if (!view_->submitEvent && !view_->passwordKeys.dismissed()) {
        view_->submitEvent = event;
        view_->passwordKeys.dismiss();
    }
    return true;
}
uint32_t Display::completedPasswordSubmit() const {
    return view_ && view_->passwordKeys.dismissed() ? view_->submitEvent : 0;
}
void Display::acknowledgePasswordSubmit() {
    if (view_)
        view_->submitEvent = 0;
}
bool Display::draw(expression::DrawerModel& model, const expression::DrawerSnapshot& screen, uint16_t* pixels,
                   size_t bytes, bool invalidate, void* output, Flush flush) {
    const bool launcher = screen.screen == expression::ScreenKind::launcher;
    if ((!launcher && (!screen.mainSession || !screen.widgetRevision)) || !flush)
        return false;
    const int top = screen.fullScreen ? 0 : 44;
    if (!view_ || bool(view_->launcher) != launcher || view_->session != screen.mainSession ||
        view_->originY != top) {
        reset();
        view_.reset(new (std::nothrow) Projection);
        if (view_)
            view_->originY = top;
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
    v.passwordKeys.tick();
    if (invalidate || v.drawerEdge != screen.drawerEdge)
        lv_obj_invalidate(v.root);
    v.drawerEdge = screen.drawerEdge;
    v.output = output;
    v.flush = flush;
#ifdef STACKCHAN_SHAPOGFX_UI
    shapo::refreshing = true;
#endif
    lv_refr_now(v.display);
#ifdef STACKCHAN_SHAPOGFX_UI
    shapo::refreshing = false;
#endif
    v.output = nullptr;
    v.flush = nullptr;
    return true;
}
} // namespace stackchan::widgets
