#pragma once
#include "settings_chrome.hpp"

namespace default_behavior {
using namespace stackchan;
struct SettingsRows : SettingsHeader {
    WidgetHandle wifiRow, volumeRow, zoneRow, languageRow, choices[3];
    unsigned next{};
    MessageBuffer<96> buffer{};

    struct Row {
        Text title;
        Text icon;

        Status draw(MainScreenHandle view, I18n& i18n, MessageBuffer<96>& buffer, WidgetHandle& button,
                    unsigned index, bool mount, bool selected) const {
            if (mount) {
                const WidgetRect rect{0, int16_t(40 + index * 44), 320, 44};
                auto item = view.actionButton({}, rect, MainScreenHandle::ButtonAppearance::row,
                                              selected ? 0x31a7 : 0x2125, icon);
                if (item.isErr())
                    return Status::err(item.error());
                button = item.value();
                return Status::ok({});
            }
            auto value = i18n.localize(title, buffer);
            if (value.isErr())
                return Status::err(value.error());
            return view.leftLabel(button, {42, 0, 270, 44}, value.value()).map([](WidgetHandle) {
                return Unit{};
            });
        }
    };

    Status draw(MainScreenHandle view, I18n& i18n, bool languages, unsigned selected, bool volume = false) {
        static constexpr Row menu[]{
            {"settings.wifiTitle", "wifi"},
            {"settings.volumeTitle", "volume"},
            {"settings.timezoneTitle", "clock"},
            {"settings.languageTitle", "language"},
        };
        static constexpr Row languagesMenu[]{
            {"language.japanese", "language"},
            {"language.english", "language"},
            {"language.chineseSimplified", "language"},
        };
        static constexpr WidgetHandle SettingsRows::* buttons[]{
            &SettingsRows::wifiRow,
            &SettingsRows::volumeRow,
            &SettingsRows::zoneRow,
            &SettingsRows::languageRow,
        };
        const unsigned step = next++;
        if (step < steps) {
            const Text title = volume      ? Text{"settings.volumeTitle"}
                               : languages ? Text{"settings.languageTitle"}
                                           : Text{"settings.title"};
            auto header = build(view, i18n, title, step);
            if (header.isErr())
                return header;
        } else {
            const unsigned index = (step - steps) / 2;
            const auto& row = languages ? languagesMenu[index] : menu[index];
            auto& button = languages ? choices[index] : this->*buttons[index];
            auto result = row.draw(view, i18n, buffer, button, index, (step - steps) % 2 == 0,
                                   languages && index == selected);
            if (result.isErr())
                return result;
        }
        return next < steps + (languages ? 6u : 8u) ? view.schedule(1) : Status::ok({});
    }
};
} // namespace default_behavior
