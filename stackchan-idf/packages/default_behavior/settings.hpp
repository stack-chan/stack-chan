#pragma once
#include "stackchan/mod.hpp"

namespace default_behavior {
using namespace stackchan;
struct SettingsRows {
    WidgetHandle volumeRow, zoneRow, languageRow, choices[3], back;
    unsigned next{};
    static constexpr Text menu[]{"settings.wifiTitle", "settings.volumeTitle", "settings.timezoneTitle",
                                 "settings.languageTitle"};
    static constexpr Text names[]{"language.japanese", "language.english", "language.chineseSimplified"};
    MessageBuffer<96> buffer{};

    Status text(MainScreenHandle view, I18n& i18n, WidgetHandle parent, WidgetRect rect, Text key,
                uint16_t ink) {
        const auto value = i18n.localize(key, buffer);
        if (value.isErr())
            return Status::err(value.error());
        const auto node = view.label(parent, rect, value.value(), ink);
        return node.isOk() ? Status::ok({}) : Status::err(node.error());
    }

    Status draw(MainScreenHandle view, I18n& i18n, bool languages, unsigned selected, bool volume = false) {
        const unsigned step = next++;
        if (step == 0) {
            auto node = view.button({}, {0, 0, 44, 36}, 0xdefb);
            if (node.isErr())
                return Status::err(node.error());
            back = node.value();
        } else if (step == 1) {
            auto node = view.label(back, {0, 0, 44, 36}, "<");
            if (node.isErr())
                return Status::err(node.error());
        } else if (step == 2) {
            auto title = text(view, i18n, {}, {44, 0, 232, 36},
                              volume      ? Text{"settings.volumeTitle"}
                              : languages ? Text{"settings.languageTitle"}
                                          : Text{"settings.title"},
                              0x1082);
            if (title.isErr())
                return title;
        } else {
            const unsigned row = (step - 3) / 2;
            const int16_t height = languages ? 48 : 40;
            WidgetRect bounds{0, int16_t(36 + row * height), 320, height};
            const bool enabled = languages || row > 0;
            auto& button = languages ? choices[row] : row == 1 ? volumeRow : row == 2 ? zoneRow : languageRow;
            if ((step - 3) % 2 == 0) {
                if (enabled) {
                    auto node = view.button({}, bounds, languages && row == selected ? 0xbdf7 : 0xef7d);
                    if (node.isErr())
                        return Status::err(node.error());
                    button = node.value();
                }
            } else {
                if (enabled)
                    bounds.x = bounds.y = 0;
                auto label = text(view, i18n, enabled ? button : WidgetHandle{}, bounds,
                                  languages ? names[row] : menu[row], enabled ? 0x1082 : 0x630c);
                if (label.isErr())
                    return label;
            }
        }
        return next < (languages ? 9u : 11u) ? view.schedule(1) : Status::ok({});
    }
};
} // namespace default_behavior
