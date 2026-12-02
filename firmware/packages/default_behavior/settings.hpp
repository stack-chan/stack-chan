#pragma once
#include "settings_chrome.hpp"

namespace default_behavior {
using namespace stackchan;
struct SettingsRows : SettingsHeader {
    WidgetHandle wifiRow, volumeRow, zoneRow, languageRow, choices[3];
    unsigned next{};
    static constexpr Text menu[]{"settings.wifiTitle", "settings.volumeTitle", "settings.timezoneTitle",
                                 "settings.languageTitle"};
    static constexpr Text icons[]{"wifi", "volume", "clock", "language"};
    static constexpr Text names[]{"language.japanese", "language.english", "language.chineseSimplified"};
    MessageBuffer<96> buffer{};

    Status draw(MainScreenHandle view, I18n& i18n, bool languages, unsigned selected, bool volume = false) {
        const unsigned step = next++;
        if (step < steps) {
            const Text title = volume      ? Text{"settings.volumeTitle"}
                               : languages ? Text{"settings.languageTitle"}
                                           : Text{"settings.title"};
            auto header = build(view, i18n, title, step);
            if (header.isErr())
                return header;
        } else {
            const unsigned row = (step - steps) / 2;
            auto& button = languages  ? choices[row]
                           : row == 0 ? wifiRow
                           : row == 1 ? volumeRow
                           : row == 2 ? zoneRow
                                      : languageRow;
            if ((step - steps) % 2 == 0) {
                const WidgetRect rect{0, int16_t(40 + row * 44), 320, 44};
                auto node = view.actionButton({}, rect, MainScreenHandle::ButtonAppearance::row,
                                              languages && row == selected ? 0x31a7 : 0x2125,
                                              languages ? Text{"language"} : icons[row]);
                if (node.isErr())
                    return Status::err(node.error());
                button = node.value();
            } else {
                auto value = i18n.localize(languages ? names[row] : menu[row], buffer);
                if (value.isErr())
                    return Status::err(value.error());
                auto label = view.leftLabel(button, {42, 0, 270, 44}, value.value());
                if (label.isErr())
                    return Status::err(label.error());
            }
        }
        return next < steps + (languages ? 6u : 8u) ? view.schedule(1) : Status::ok({});
    }
};
} // namespace default_behavior
