#pragma once
#include "settings_chrome.hpp"
#include "stackchan/preferences.hpp"
#include "stackchan/timezone.hpp"

namespace default_behavior {
using namespace stackchan;
struct ZoneSettings : SettingsHeader {
    static constexpr int visible = 5, height = 44, viewportHeight = 140;
    static constexpr unsigned regionStep = steps, rowStep = regionStep + 1,
                              saveStep = rowStep + visible * 2 - 1, captionStep = saveStep + 2,
                              ready = captionStep + visible * 3;
    unsigned selected{}, next{};
    int offset{};
    WidgetHandle save{}, region{}, buttons[visible]{}, labels[visible - 1]{};
    MessageBuffer<96> message{};
    Text cityName{};

    static Text string(const char* s) {
        uint32_t n = 0;
        while (s[n])
            ++n;
        return {s, n};
    }
    Status caption(MainScreenHandle view, unsigned slot, int minutes) const {
        char text[64]{};
        if (cityName.size + 12 > sizeof(text))
            return Status::err(SC_LIMIT);
        detail::copy(text, cityName.data, cityName.size);
        const auto end = cityName.size;
        text[end] = ' ';
        text[end + 1] = ' ';
        char offset[10];
        timezone::offsetText(minutes, offset);
        detail::copy(text + end + 2, offset, sizeof(offset));
        return view.setLabel(labels[slot], string(text));
    }
    Status open(MainScreenHandle view) {
        *this = {};
        PreferenceBuffer<24> buffer;
        auto read = Preference::get("time", "timezone", buffer);
        if (read.isErr() && read.error() != SC_LIMIT)
            return read;
        selected = read.isOk() && buffer.header.kind == SC_PREF_TEXT
                       ? timezone::index(buffer.text().data, buffer.text().size)
                       : timezone::tokyo;
        return view.schedule(1);
    }
    Status draw(MainScreenHandle view, I18n& lang) {
        if (next >= ready)
            return Status::ok({});
        const auto step = next++;
        if (step < steps) {
            auto header = build(view, lang, "settings.timezoneTitle", step);
            if (header.isErr())
                return header;
        } else if (step == saveStep) {
            auto button = view.actionButton({}, {8, 188, 304, 44},
                                            MainScreenHandle::ButtonAppearance::rounded, 0x464f, "check");
            if (button.isErr())
                return Status::err(button.error());
            save = button.value();
        } else if (step == saveStep + 1) {
            auto translated = lang.localize("settings.confirm", message);
            if (translated.isErr())
                return Status::err(translated.error());
            auto label = view.leftLabel(save, {42, 0, 254, 44}, translated.value());
            if (label.isErr())
                return Status::err(label.error());
        } else if (step == regionStep) {
            auto node = view.scrollRegion({}, {0, 40, 320, viewportHeight}, true);
            if (node.isErr())
                return Status::err(node.error());
            region = node.value();
        } else if (step < saveStep) {
            const unsigned i = (step - rowStep) / 2;
            if ((step - rowStep) % 2 == 0) {
                auto row = view.actionButton(region, {0, int16_t(i * height), 320, height},
                                             MainScreenHandle::ButtonAppearance::row, 0x2125, "clock");
                if (row.isErr())
                    return Status::err(row.error());
                buttons[i] = row.value();
            } else {
                auto label = view.leftLabel(buttons[i], {42, 0, 270, height}, {});
                if (label.isErr())
                    return Status::err(label.error());
                labels[i] = label.value();
            }
        } else {
            const unsigned slot = (step - captionStep) / 3;
            const unsigned phase = (step - captionStep) % 3;
            const unsigned index = unsigned(offset / height) + slot;
            if (phase == 0) {
                auto moved =
                    view.setScrollChildTop(buttons[slot], int16_t(int(slot) * height - offset % height));
                if (moved.isErr())
                    return moved;
                auto color = view.setButtonColor(buttons[slot], index == selected ? 0x31a7 : 0x2125);
                if (color.isErr())
                    return color;
            } else if (index < timezone::count && slot < visible - 1) {
                if (phase == 1) {
                    auto translated = lang.localize(string(timezone::cities[index].label), message);
                    if (translated.isErr())
                        return Status::err(translated.error());
                    cityName = translated.value();
                } else {
                    auto label = caption(view, slot, timezone::cities[index].minutes);
                    if (label.isErr())
                        return label;
                }
            }
        }
        return next < ready ? view.schedule(1) : Status::ok({});
    }
    Status scroll(MainScreenHandle view, int pixels) {
        const int maxOffset = int(timezone::count) * height - viewportHeight;
        const int wanted = offset + pixels;
        const int position = wanted < 0 ? 0 : wanted > maxOffset ? maxOffset : wanted;
        if (next < captionStep || offset == position)
            return Status::ok({});
        offset = position;
        next = captionStep;
        return view.schedule(1);
    }
    Status tap(MainScreenHandle view, I18n&, WidgetHandle target) {
        if (target.id == back.id)
            return view.close();
        if (next < ready)
            return Status::ok({});
        if (target.id == save.id) {
            PreferenceBuffer<24> pref;
            auto saved = Preference::setText("time", "timezone", string(timezone::cities[selected].id), pref);
            return saved.isOk() ? view.close() : saved;
        }
        for (int i = 0; i < visible; ++i)
            if (target.id == buttons[i].id && unsigned(offset / height + i) < timezone::count) {
                selected = unsigned(offset / height + i);
                next = captionStep;
                return view.schedule(1);
            }
        return Status::ok({});
    }
};
} // namespace default_behavior
