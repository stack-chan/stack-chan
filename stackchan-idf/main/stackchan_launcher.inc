namespace {
struct LauncherIcon {
    lv_image_dsc_t image{};
    alignas(4) std::array<uint8_t, 64 + 32 * 16> bytes{};
    uint8_t kind{};

    explicit LauncherIcon(uint8_t icon) : kind(icon) {
        image.header.magic = LV_IMAGE_HEADER_MAGIC;
        image.header.cf = LV_COLOR_FORMAT_I4;
        image.header.w = image.header.h = 32;
        image.header.stride = 16;
        image.data_size = bytes.size();
        image.data = bytes.data();
        std::array<uint16_t, 16> palette{};
        unsigned used = 1;
        for (int y = 0; y < 32; ++y) {
            std::array<uint16_t, 32> line{};
            line.fill(1);
            expression::drawDrawerIcon({line.data(), 32, 1, 32, 0, y}, expression::miniAppIcon(icon), {0, 0});
            for (int x = 0; x < 32; ++x) {
                const uint16_t value = line[x];
                if (value == 1) continue;
                unsigned index = 1;
                while (index < used && palette[index] != value) ++index;
                if (index == used) {
                    if (index == palette.size()) continue;
                    palette[used++] = value;
                    const auto rgb = color(value);
                    bytes[index * 4] = rgb.blue;
                    bytes[index * 4 + 1] = rgb.green;
                    bytes[index * 4 + 2] = rgb.red;
                    bytes[index * 4 + 3] = 255;
                }
                bytes[64 + y * 16 + x / 2] |= uint8_t(index << (x % 2 ? 0 : 4));
            }
        }
    }
};
struct Launcher {
    lv_obj_t *viewport{}, *column{}, *empty{};
    std::array<lv_obj_t*, 8> rows{}, titles{};
    std::array<uint8_t, 8> kinds{};
    std::array<uint32_t, 8> handles{};
    std::array<std::unique_ptr<LauncherIcon>, 8> icons{};
    unsigned count{};
    bool emptyTranslated{};
    int scroll{-1}, pressed{-1};
    expression::Locale locale{expression::Locale::ja};

    bool start(lv_obj_t* root) {
        lv_obj_set_style_bg_color(root, color(0x1082), 0);
        viewport = lv_obj_create(root);
        if (!viewport) return false;
        plain(viewport);
        lv_obj_set_pos(viewport, 0, 8);
        lv_obj_set_size(viewport, 320, 180);
        column = lv_obj_create(viewport);
        if (!column) return false;
        plain(column);
        empty = lv_label_create(root);
        if (!empty) return false;
        lv_obj_set_style_text_font(empty, widgetFont(), 0);
        lv_obj_set_style_text_color(empty, color(0xbdf9), 0);
        return true;
    }
    const lv_image_dsc_t* icon(uint8_t kind) {
        if (kind == SC_MINI_ICON_DEFAULT) kind = SC_MINI_ICON_PLAY;
        for (auto& slot : icons) {
            if (!slot) slot.reset(new (std::nothrow) LauncherIcon(kind));
            if (!slot) return nullptr;
            if (slot->kind == kind) return &slot->image;
        }
        return nullptr;
    }
    void paint(unsigned i, bool active) {
        lv_obj_set_style_bg_color(rows[i], color(active ? 0x31a7 : 0x2125), 0);
        lv_obj_set_style_border_color(rows[i], color(active ? 0x4a8b : 0x31a7), 0);
    }
    bool rebuild(const expression::DrawerSnapshot& state) {
        lv_obj_clean(column);
        for (auto& entry : icons) {
            if (entry) lv_image_cache_drop(&entry->image);
            entry.reset();
        }
        count = state.appCount;
        lv_obj_set_size(column, 320, int(count) * 44);
        for (unsigned i = 0; i < count; ++i) {
            const auto& app = state.apps[i];
            handles[i] = app.handle;
            kinds[i] = app.icon;
            auto* row = rows[i] = lv_obj_create(column);
            if (!row) return false;
            plain(row);
            lv_obj_set_pos(row, 0, int(i) * 44);
            lv_obj_set_size(row, 320, 44);
            lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
            lv_obj_set_style_border_width(row, 1, 0);
            lv_obj_set_style_border_side(row, LV_BORDER_SIDE_BOTTOM, 0);
            paint(i, int(i) == state.listPressed);
            const auto* asset = icon(app.icon);
            auto* glyph = lv_image_create(row);
            if (!asset || !glyph) return false;
            lv_image_set_src(glyph, asset);
            lv_obj_set_pos(glyph, 8, 6);
            auto* title = titles[i] = lv_label_create(row);
            if (!title) return false;
            lv_label_set_long_mode(title, LV_LABEL_LONG_MODE_CLIP);
            lv_obj_set_width(title, 270);
            lv_obj_set_style_text_font(title, widgetFont(), 0);
            lv_obj_set_style_text_color(title, lv_color_white(), 0);
            lv_label_set_text(title, app.title);
            lv_obj_align(title, LV_ALIGN_LEFT_MID, 42, 0);
        }
        pressed = state.listPressed;
        return true;
    }
    ~Launcher() {
        for (auto& entry : icons) if (entry) lv_image_cache_drop(&entry->image);
    }
    bool sync(const expression::DrawerSnapshot& state) {
        bool changed = count != state.appCount;
        for (unsigned i = 0; !changed && i < count; ++i) {
            const auto& app = state.apps[i];
            changed = handles[i] != app.handle || kinds[i] != app.icon ||
                      std::strcmp(lv_label_get_text(titles[i]), app.title) != 0;
        }
        if (changed && !rebuild(state)) return false;
        if (state.listPressed != pressed) {
            if (pressed >= 0) paint(pressed, false);
            pressed = state.listPressed;
            if (pressed >= 0) paint(pressed, true);
        }
        if (scroll != state.listScroll) {
            scroll = state.listScroll;
            lv_obj_set_y(column, -scroll);
        }
        if (!count && (locale != state.locale || !emptyTranslated)) {
            locale = state.locale;
            lv_label_set_text(empty, expression::hostMessage(locale, "miniApps.empty").data());
            lv_obj_center(empty);
            emptyTranslated = true;
        }
        lv_obj_set_hidden(empty, count != 0);
        return true;
    }
};
} // namespace
