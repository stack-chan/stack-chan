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
    lv_obj_set_style_text_font(object, widgetFont(), 0);
    lv_obj_set_style_text_color(object, color(ink), 0);
    lv_label_set_long_mode(object, LV_LABEL_LONG_CLIP);
    return object;
}

bool text(lv_obj_t* label, const char* value) {
    const auto* current = lv_label_get_text(label);
    if (current && std::strcmp(current, value) == 0)
        return false;
    lv_label_set_text(label, value);
    return true;
}

bool hide(lv_obj_t* object, bool value) {
    if (lv_obj_is_hidden(object) == value)
        return false;
    lv_obj_set_hidden(object, value);
    return true;
}
} // namespace

bool DrawerView::Row::mount(lv_obj_t* parent) {
    box = lv_obj_create(parent);
    if (!box)
        return false;
    plain(box);
    lv_obj_set_width(box, drawerWidth);
    lv_obj_set_style_border_width(box, 1, 0);
    lv_obj_set_style_border_side(box, LV_BORDER_SIDE_BOTTOM, 0);
    title = label(box, 0xffff);
    value = label(box, muted);
    swatch = lv_obj_create(box);
    if (!title || !value || !swatch)
        return false;
    plain(swatch);
    lv_obj_set_size(swatch, 16, 16);
    lv_obj_set_pos(swatch, 12, 14);
    lv_obj_set_hidden(box, true);
    return true;
}

bool DrawerView::Row::update(int y, int size, const char* caption, const char* detail, bool selected,
                             bool choice, int inset, int swatchColor) {
    bool dirty = widgets::hide(box, false);
    if (lv_obj_get_y(box) != y) {
        lv_obj_set_y(box, y);
        dirty = true;
    }
    if (lv_obj_get_height(box) != size) {
        lv_obj_set_height(box, size);
        dirty = true;
    }
    const uint16_t surface = selected ? pressed : background;
    if (lv_color_to_u16(lv_obj_get_style_bg_color(box, LV_PART_MAIN)) != surface ||
        lv_obj_get_style_bg_opa(box, LV_PART_MAIN) != LV_OPA_COVER) {
        fill(box, surface);
        lv_obj_set_style_border_color(box, color(selected ? border : pressed), 0);
        dirty = true;
    }
    if (lv_obj_get_x(title) != inset || lv_obj_get_y(title) != (choice ? 7 : 14)) {
        lv_obj_set_pos(title, inset, choice ? 7 : 14);
        lv_obj_set_width(title, drawerWidth - inset - 8);
        dirty = true;
    }
    dirty |= text(title, caption);
    const bool hasDetail = detail[0] != 0;
    dirty |= widgets::hide(value, !hasDetail);
    if (hasDetail) {
        const int valueX = choice ? (swatchColor >= 0 ? 36 : 20) : drawerWidth - 24;
        const int valueY = choice ? 28 : 14;
        if (lv_obj_get_x(value) != valueX || lv_obj_get_y(value) != valueY) {
            lv_obj_set_pos(value, valueX, valueY);
            lv_obj_set_width(value, drawerWidth - valueX - 5);
            dirty = true;
        }
        dirty |= text(value, detail);
    }
    dirty |= widgets::hide(swatch, swatchColor < 0);
    if (swatchColor >= 0) {
        const int swatchY = choice ? 27 : 14;
        if (lv_obj_get_y(swatch) != swatchY) {
            lv_obj_set_y(swatch, swatchY);
            dirty = true;
        }
        if (lv_color_to_u16(lv_obj_get_style_bg_color(swatch, LV_PART_MAIN)) != swatchColor ||
            lv_obj_get_style_bg_opa(swatch, LV_PART_MAIN) != LV_OPA_COVER) {
            fill(swatch, uint16_t(swatchColor));
            dirty = true;
        }
    }
    return dirty;
}

bool DrawerView::Row::hide() {
    return widgets::hide(box, true);
}

DrawerView::~DrawerView() {
    reset();
}

void DrawerView::reset() {
    if (!display_)
        return;
    lv_display_delete(display_);
    display_ = nullptr;
    heap_caps_free(pixels_);
    pixels_ = nullptr;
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
                           LV_DISPLAY_RENDER_MODE_FULL);
    lv_display_set_flush_cb(
        display_, [](lv_display_t* display, const lv_area_t*, uint8_t*) { lv_display_flush_ready(display); });
    auto* root = lv_display_get_screen_active(display_);
    plain(root);
    fill(root, background);
    list_ = lv_obj_create(root);
    if (!list_)
        return false;
    plain(list_);
    lv_obj_set_width(list_, drawerWidth);
    for (auto& row : rows_)
        if (!row.mount(list_))
            return false;
    heading_ = lv_obj_create(root);
    if (!heading_)
        return false;
    plain(heading_);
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
    bool dirty = !display_;
    if (dirty && !mount()) {
        reset();
        return false;
    }

    const bool submenu = state.drawerPage >= 0;
    const int top = submenu ? expression::drawerRowHeight(state, 0) : 0;
    if (lv_obj_get_y(list_) != top || lv_obj_get_height(list_) != height - top) {
        lv_obj_set_y(list_, top);
        lv_obj_set_height(list_, height - top);
        dirty = true;
    }
    dirty |= hide(heading_, !submenu);
    if (submenu) {
        if (lv_obj_get_height(heading_) != top) {
            lv_obj_set_height(heading_, top);
            dirty = true;
        }
        dirty |= text(headingTitle_, state.buttons[state.drawerPage].label);
    }

    unsigned used = 0;
    int y = -state.scroll;
    for (unsigned i = submenu ? 1 : 0; i < expression::drawerRowCount(state); ++i) {
        const int size = expression::drawerRowHeight(state, i);
        const int rowY = y;
        y += size;
        if (y <= 0)
            continue;
        if (rowY >= height - top)
            break;
        auto& row = rows_[used++];
        if (submenu) {
            const auto& item = state.items[state.drawerPage];
            const auto& option = item.spec->options[i - 1];
            const bool selected = item.selected == int(i - 1);
            dirty |= row.update(rowY, size, option.label, selected ? LV_SYMBOL_OK : "", selected, false,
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
            dirty |= row.update(rowY, size, button.label, choice ? (selected ? selected->label : ">") : "",
                                int(i) == state.pressed, choice,
                                !choice && (toggle || button.icon[0]) ? 36 : 12, swatch);
        }
    }
    for (; used < rows_.size(); ++used)
        dirty |= rows_[used].hide();
    if (dirty)
        lv_refr_now(display_);
    return true;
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
    int y = -state.scroll;
    for (unsigned i = 0; i < state.count && y < band.originY + band.height; ++i) {
        const auto& button = state.buttons[i];
        const int bottom = y + expression::drawerRowHeight(state, i);
        if (bottom > band.originY && !state.items[i].spec && button.icon[0])
            expression::drawDrawerIcon(band, button.icon, {int16_t(left + 4), int16_t(y + 6)});
        y = bottom;
    }
}
} // namespace stackchan::widgets
