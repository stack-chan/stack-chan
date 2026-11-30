#pragma once
#include "stackchan/mod.hpp"
#include "stackchan/preferences.hpp"
#include "stackchan/timezone.hpp"

namespace default_behavior {
using namespace stackchan;
struct ZoneSettings {
    static constexpr int visible = 3, height = SC_WIDGET_SCROLL_PIXELS;
    static constexpr unsigned captionStep = 12, ready = captionStep + visible;
    unsigned selected{}, next{};
    int first{};
    WidgetHandle back{}, save{}, region{}, buttons[visible]{}, labels[visible]{};

    static Text string(const char* s) {
        uint32_t n = 0;
        while (s[n])
            ++n;
        return {s, n};
    }
    int bound(int row) const {
        const int last = int(timezone::count) - visible;
        return row < 0 ? 0 : row > last ? last : row;
    }
    Status caption(MainScreenHandle view, I18n& language, unsigned slot) const {
        const unsigned index = unsigned(first) + slot;
        const auto& city = timezone::cities[index];
        MessageBuffer<96> message;
        auto translation = language.localize(string(city.label), message);
        if (translation.isErr())
            return Status::err(translation.error());
        auto name = translation.value();
        char text[64]{};
        if (name.size + 16 > sizeof(text))
            return Status::err(SC_LIMIT);
        detail::copy(text, index == selected ? "[*] " : "[ ] ", 4);
        detail::copy(text + 4, name.data, name.size);
        const auto end = 4 + name.size;
        text[end] = ' ';
        text[end + 1] = ' ';
        char offset[10];
        timezone::offsetText(city.minutes, offset);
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
        first = bound(int(selected) - 1);
        return view.schedule(1);
    }
    Status draw(MainScreenHandle view, I18n& lang) {
        if (next >= ready)
            return Status::ok({});
        const auto step = next++;
        if (step == 0 || step == 10) {
            auto button =
                step == 0 ? view.button({}, {0, 0, 44, 36}) : view.button({}, {8, 152, 304, 40}, 0xb6d6);
            if (button.isErr())
                return Status::err(button.error());
            (step == 0 ? back : save) = button.value();
        } else if (step == 1) {
            auto label = view.label(back, {0, 0, 44, 36}, "<");
            if (label.isErr())
                return Status::err(label.error());
        } else if (step == 2 || step == 11) {
            MessageBuffer<96> msg;
            auto translated =
                lang.localize(step == 2 ? Text{"settings.timezoneTitle"} : Text{"settings.confirm"}, msg);
            if (translated.isErr())
                return Status::err(translated.error());
            auto label = step == 2 ? view.label({}, {44, 0, 232, 36}, translated.value())
                                   : view.label(save, {0, 0, 304, 40}, translated.value());
            if (label.isErr())
                return Status::err(label.error());
        } else if (step == 3) {
            auto node = view.scrollRegion({}, {0, 36, 320, visible * height});
            if (node.isErr())
                return Status::err(node.error());
            region = node.value();
        } else if (step < 10) {
            const unsigned i = (step - 4) / 2;
            if (step % 2 == 0) {
                auto row = view.button(region, {0, int16_t(i * height), 320, height}, 0xef7d);
                if (row.isErr())
                    return Status::err(row.error());
                buttons[i] = row.value();
            } else {
                auto label = view.label(buttons[i], {0, 0, 320, height}, {});
                if (label.isErr())
                    return Status::err(label.error());
                labels[i] = label.value();
            }
        } else {
            auto set = caption(view, lang, step - captionStep);
            if (set.isErr())
                return set;
        }
        return next < ready ? view.schedule(1) : Status::ok({});
    }
    Status scroll(MainScreenHandle view, I18n&, int rows) {
        const int position = bound(first + rows);
        if (next < captionStep || first == position)
            return Status::ok({});
        first = position;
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
            if (target.id == buttons[i].id) {
                selected = unsigned(first + i);
                next = captionStep;
                return view.schedule(1);
            }
        return Status::ok({});
    }
};
} // namespace default_behavior
