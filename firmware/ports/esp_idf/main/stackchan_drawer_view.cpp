#include "stackchan_drawer_view.hpp"
#include "stackchan_widget_font.hpp"
#include <algorithm>
#include <cstring>
#include <esp_heap_caps.h>

namespace stackchan::widgets {
namespace {
constexpr int lcdWidth = 320;
constexpr int drawerWidth = lcdWidth - expression::drawerOpenX;
constexpr int height = 240;
constexpr uint16_t background = 0x2125, pressed = 0x31a7, border = 0x4a8b, muted = 0xbe19;

lv_color_t color(uint16_t pixel) {
    const unsigned r = pixel >> 11, g = (pixel >> 5) & 63, b = pixel & 31;
    return lv_color_make((r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2));
}

void plain(lv_obj_t* object) {
    lv_obj_remove_style_all(object);
    lv_obj_set_scrollable(object, false);
}

void fill(lv_obj_t* object, uint16_t pixel) {
    lv_obj_set_style_bg_color(object, color(pixel), 0);
    lv_obj_set_style_bg_opa(object, LV_OPA_COVER, 0);
}

lv_obj_t* label(lv_obj_t* parent, uint16_t ink) {
    auto* object = lv_label_create(parent);
    if (!object)
        return nullptr;
    plain(object);
    lv_obj_set_clickable(object, false);
    lv_obj_set_style_text_font(object, widgetFont(), 0);
    lv_obj_set_style_text_color(object, color(ink), 0);
    lv_label_set_long_mode(object, LV_LABEL_LONG_CLIP);
    return object;
}

void text(lv_obj_t* label, const char* value) {
    const auto* current = lv_label_get_text(label);
    if (!current || std::strcmp(current, value))
        lv_label_set_text(label, value);
}

void hide(lv_obj_t* object, bool value) {
    if (lv_obj_is_hidden(object) != value)
        lv_obj_set_hidden(object, value);
}
} // namespace

bool DrawerView::Row::mount(lv_obj_t* parent) {
    box = lv_obj_create(parent);
    if (!box)
        return false;
    plain(box);
    lv_obj_set_clickable(box, false);
    lv_obj_set_width(box, drawerWidth);
    lv_obj_set_style_border_width(box, 1, 0);
    lv_obj_set_style_border_side(box, LV_BORDER_SIDE_BOTTOM, 0);
    title = label(box, 0xffff);
    value = label(box, muted);
    swatch = lv_obj_create(box);
    if (!title || !value || !swatch)
        return false;
    plain(swatch);
    lv_obj_set_clickable(swatch, false);
    lv_obj_set_size(swatch, 16, 16);
    lv_obj_set_pos(swatch, 12, 14);
    return true;
}

void DrawerView::Row::update(int size, const char* caption, const char* detail, bool selected, bool choice,
                             int inset, int swatchColor) {
    if (lv_obj_get_height(box) != size)
        lv_obj_set_height(box, size);
    const uint16_t surface = selected ? pressed : background;
    if (lv_color_to_u16(lv_obj_get_style_bg_color(box, LV_PART_MAIN)) != surface ||
        lv_obj_get_style_bg_opa(box, LV_PART_MAIN) != LV_OPA_COVER) {
        fill(box, surface);
        lv_obj_set_style_border_color(box, color(selected ? border : pressed), 0);
    }
    if (lv_obj_get_x(title) != inset || lv_obj_get_y(title) != (choice ? 7 : 14)) {
        lv_obj_set_pos(title, inset, choice ? 7 : 14);
        lv_obj_set_width(title, drawerWidth - inset - 8);
    }
    text(title, caption);
    const bool hasDetail = detail[0] != 0;
    widgets::hide(value, !hasDetail);
    if (hasDetail) {
        const int valueX = choice ? (swatchColor >= 0 ? 36 : 20) : drawerWidth - 24;
        const int valueY = choice ? 28 : 14;
        if (lv_obj_get_x(value) != valueX || lv_obj_get_y(value) != valueY) {
            lv_obj_set_pos(value, valueX, valueY);
            lv_obj_set_width(value, drawerWidth - valueX - 5);
        }
        text(value, detail);
    }
    widgets::hide(swatch, swatchColor < 0);
    if (swatchColor >= 0) {
        const int swatchY = choice ? 27 : 14;
        if (lv_obj_get_y(swatch) != swatchY)
            lv_obj_set_y(swatch, swatchY);
        if (lv_color_to_u16(lv_obj_get_style_bg_color(swatch, LV_PART_MAIN)) != swatchColor ||
            lv_obj_get_style_bg_opa(swatch, LV_PART_MAIN) != LV_OPA_COVER)
            fill(swatch, uint16_t(swatchColor));
    }
}

DrawerView::~DrawerView() {
    reset();
}

void DrawerView::reset() {
    if (!display_)
        return;
    if (pointer_)
        lv_indev_delete(pointer_);
    pointer_ = nullptr;
    lv_display_delete(display_);
    display_ = nullptr;
    heap_caps_free(pixels_);
    pixels_ = nullptr;
    sample_ = {};
    rowCount_ = 0;
    runtime_.release();
}

bool DrawerView::mount() {
    pixels_ = static_cast<uint16_t*>(
        heap_caps_malloc(drawerWidth * height * sizeof(uint16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!pixels_)
        return false;
    runtime_.acquire();
    auto* previous = lv_display_get_default();
    display_ = lv_display_create(drawerWidth, height);
    if (previous)
        lv_display_set_default(previous);
    if (!display_) {
        heap_caps_free(pixels_);
        pixels_ = nullptr;
        runtime_.release();
        return false;
    }
    lv_display_set_color_format(display_, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(display_, pixels_, nullptr, drawerWidth * height * sizeof(uint16_t),
                           LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_display_set_user_data(display_, this);
    lv_display_set_flush_cb(display_, [](lv_display_t* display, const lv_area_t* area, uint8_t*) {
        auto& dirty = static_cast<DrawerView*>(lv_display_get_user_data(display))->dirty_;
        dirty.first = std::min(dirty.first, int(area->y1));
        dirty.end = std::max(dirty.end, int(area->y2) + 1);
        lv_display_flush_ready(display);
    });
    pointer_ = lv_indev_create();
    if (!pointer_)
        return false;
    lv_indev_set_display(pointer_, display_);
    lv_indev_set_type(pointer_, LV_INDEV_TYPE_POINTER);
    lv_indev_set_mode(pointer_, LV_INDEV_MODE_EVENT);
    lv_indev_set_user_data(pointer_, this);
    lv_indev_set_read_cb(pointer_, readPointer);
    lv_indev_set_scroll_limit(pointer_, 6);
    lv_indev_set_gesture_min_distance(pointer_, 6);
    lv_indev_set_gesture_min_velocity(pointer_, 0);
    // スクロールできない方向のジェスチャーもクリックを取り消す
    lv_indev_add_event_cb(
        pointer_,
        [](lv_event_t* event) {
            lv_indev_wait_release(static_cast<lv_indev_t*>(lv_event_get_current_target(event)));
        },
        LV_EVENT_GESTURE, nullptr);
    auto* root = lv_display_get_screen_active(display_);
    plain(root);
    fill(root, background);
    for (auto& row : rows_) {
        if (!row.mount(root))
            return false;
        lv_obj_set_hidden(row.box, true);
    }
    list_ = lv_obj_create(root);
    if (!list_)
        return false;
    plain(list_);
    lv_obj_set_scrollable(list_, true);
    lv_obj_set_scroll_dir(list_, LV_DIR_VER);
    lv_obj_set_scroll_elastic(list_, false);
    lv_obj_set_scroll_momentum(list_, false);
    lv_obj_set_scrollbar_mode(list_, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_width(list_, drawerWidth);
    lv_obj_add_event_cb(list_, clicked, LV_EVENT_CLICKED, this);
    heading_ = lv_obj_create(root);
    if (!heading_)
        return false;
    plain(heading_);
    lv_obj_set_press_lock(heading_, true);
    lv_obj_add_event_cb(heading_, clicked, LV_EVENT_CLICKED, this);
    fill(heading_, background);
    lv_obj_set_width(heading_, drawerWidth);
    lv_obj_set_style_border_width(heading_, 1, 0);
    lv_obj_set_style_border_side(heading_, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_color(heading_, color(pressed), 0);
    headingTitle_ = label(heading_, 0xffff);
    if (!headingTitle_)
        return false;
    lv_obj_set_pos(headingTitle_, 44, 14);
    lv_obj_set_width(headingTitle_, drawerWidth - 52);
    return true;
}

bool DrawerView::update(const expression::DrawerSnapshot& state) {
    if (state.drawerEdge >= lcdWidth) {
        reset();
        return false;
    }
    const bool mounted = !display_;
    if (mounted && !mount()) {
        reset();
        return false;
    }

    const bool newRows = mounted || revision_ != state.drawerRevision;
    if (newRows) {
        if (sample_.state == LV_INDEV_STATE_PRESSED)
            lv_indev_wait_release(pointer_);
        revision_ = state.drawerRevision;
    }
    submenu_ = state.drawerPage >= 0;
    const int top = submenu_ ? expression::drawerRowHeight(state, 0) : 0;
    if (lv_obj_get_y(list_) != top || lv_obj_get_height(list_) != height - top) {
        lv_obj_set_y(list_, top);
        lv_obj_set_height(list_, height - top);
    }
    hide(heading_, !submenu_);
    if (submenu_) {
        if (lv_obj_get_height(heading_) != top)
            lv_obj_set_height(heading_, top);
        text(headingTitle_, state.buttons[state.drawerPage].label);
    }

    if (newRows) {
        const unsigned first = submenu_ ? 1 : 0;
        const unsigned count = expression::drawerRowCount(state);
        if (rowCount_ > count - first) {
            auto* root = lv_display_get_screen_active(display_);
            for (auto& row : rows_) {
                lv_obj_set_hidden(row.box, true);
                lv_obj_set_parent(row.box, root);
            }
            while (rowCount_ > count - first)
                lv_obj_delete(targets_[--rowCount_]);
        }
        while (rowCount_ < count - first) {
            auto* target = lv_obj_create(list_);
            if (!target) {
                reset();
                return false;
            }
            plain(target);
            lv_obj_set_clickable(target, true);
            lv_obj_set_press_lock(target, true);
            lv_obj_set_event_bubble(target, true);
            targets_[rowCount_++] = target;
        }
        int y = 0;
        for (unsigned i = first; i < count; ++i) {
            const int size = expression::drawerRowHeight(state, i);
            auto* target = targets_[i - first];
            lv_obj_set_pos(target, 0, y);
            lv_obj_set_size(target, drawerWidth, size);
            y += size;
        }
        lv_obj_update_layout(list_);
        lv_obj_scroll_to_y(list_, state.scroll, LV_ANIM_OFF);
    }
    refresh(state);
    return true;
}

void DrawerView::projectRows(const expression::DrawerSnapshot& state) {
    const unsigned first = submenu_ ? 1 : 0;
    const int listHeight = height - (submenu_ ? expression::drawerRowHeight(state, 0) : 0);
    int y = -scroll();
    unsigned used = 0;
    for (unsigned i = first; i < expression::drawerRowCount(state); ++i) {
        const int size = expression::drawerRowHeight(state, i);
        const int rowY = y;
        y += size;
        if (y <= 0)
            continue;
        if (rowY >= listHeight)
            break;
        auto& row = rows_[used++];
        auto* target = targets_[i - first];
        // LVGLが追跡するタッチ対象を固定し、表示部品だけを使い回す
        if (lv_obj_get_parent(row.box) != target) {
            lv_obj_set_parent(row.box, target);
            lv_obj_set_pos(row.box, 0, 0);
        }
        hide(row.box, false);
        const bool held = lv_obj_has_state(target, LV_STATE_PRESSED);
        if (submenu_) {
            const auto& item = state.items[state.drawerPage];
            const auto& option = item.spec->options[i - 1];
            const bool selected = item.selected == int(i - 1);
            row.update(size, option.label, selected ? LV_SYMBOL_OK : "", selected || held, false,
                       option.has_color ? 36 : 12, option.has_color ? option.color : -1);
        } else {
            const auto& item = state.items[i];
            const auto& button = state.buttons[i];
            const bool toggle = item.spec && item.spec->kind == SC_DRAWER_TOGGLE;
            const bool choice = item.spec && !toggle;
            const auto* selected =
                choice && item.selected >= 0 ? &item.spec->options[item.selected] : nullptr;
            const int swatch = toggle                            ? (item.active ? 0x464f : 0x632d)
                               : selected && selected->has_color ? selected->color
                                                                 : -1;
            row.update(size, button.label, choice ? (selected ? selected->label : ">") : "", held, choice,
                       !choice && (toggle || button.icon[0]) ? 36 : 12, swatch);
        }
    }
    for (; used < rows_.size(); ++used)
        hide(rows_[used].box, true);
}

bool DrawerView::accepts(const expression::DrawerSnapshot& state, int x, int y) const {
    return pointer_ && state.opened && state.drawerEdge == expression::drawerOpenX && x >= state.drawerEdge &&
           x < lcdWidth && y >= 0 && y < height;
}

bool DrawerView::current(const expression::DrawerModel& model) const {
    return pointer_ && model.drawerInputCurrent(revision_);
}

int DrawerView::scroll() const {
    return display_ ? lv_obj_get_scroll_y(list_) : 0;
}

void DrawerView::readPointer(lv_indev_t* pointer, lv_indev_data_t* data) {
    *data = static_cast<DrawerView*>(lv_indev_get_user_data(pointer))->sample_;
}

void DrawerView::clicked(lv_event_t* event) {
    auto& view = *static_cast<DrawerView*>(lv_event_get_user_data(event));
    auto* target = lv_event_get_target_obj(event);
    if (target == view.heading_)
        view.clickedRow_ = 0;
    else if (target != view.list_)
        view.clickedRow_ = lv_obj_get_index(target) + int(view.submenu_);
}

expression::DrawerHit DrawerView::pointer(expression::DrawerModel& model, bool down, int x, int y) {
    if (!pointer_)
        return {true, 0};
    const int localX = x - expression::drawerOpenX;
    const bool active = current(model);
    if (!active || localX < 0 || localX >= drawerWidth || y < 0 || y >= height)
        lv_indev_wait_release(pointer_);
    sample_.point = {std::clamp(localX, 0, drawerWidth - 1), std::clamp(y, 0, height - 1)};
    sample_.state = down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
    clickedRow_ = -1;
    const int before = lv_obj_get_scroll_y(list_);
    lv_indev_read(pointer_);
    const int after = lv_obj_get_scroll_y(list_);
    if (active && (clickedRow_ >= 0 || after != before))
        return model.drawerPointerResult(revision_, after, clickedRow_);
    return {true, 0};
}

DrawerView::DirtyRows DrawerView::refresh(const expression::DrawerSnapshot& state) {
    dirty_ = {height, 0};
    if (display_) {
        projectRows(state);
        lv_refr_now(display_);
    }
    return dirty_;
}

void DrawerView::compose(expression::Surface band, const expression::DrawerSnapshot& state) const {
    const int left = state.drawerEdge;
    const int x = std::max(band.originX, left);
    const int right = std::min(band.originX + band.width, lcdWidth);
    if (right <= x)
        return;
    for (int y = std::max(band.originY, 0); y < std::min(band.originY + band.height, height); ++y) {
        std::copy_n(pixels_ + y * drawerWidth + x - left, right - x,
                    band.pixels + (y - band.originY) * band.stride + x - band.originX);
    }
    if (state.drawerPage >= 0) {
        expression::drawDrawerIcon(band, "back", {int16_t(left + 6), 6});
        return;
    }
    int y = -scroll();
    for (unsigned i = 0; i < state.count && y < band.originY + band.height; ++i) {
        const auto& button = state.buttons[i];
        const int bottom = y + expression::drawerRowHeight(state, i);
        if (bottom > band.originY && !state.items[i].spec && button.icon[0])
            expression::drawDrawerIcon(band, button.icon, {int16_t(left + 4), int16_t(y + 6)});
        y = bottom;
    }
}
} // namespace stackchan::widgets
