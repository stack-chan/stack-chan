#pragma once
#include "messages.hpp"

namespace media_suite {
enum class Command : uint8_t {
    none,
    shows,
    episodes,
    stations,
    play,
    stop,
    back,
    previous,
    next,
    item0,
    item1,
    item2,
    refresh,
    seek
};
enum class Page : uint8_t { player, shows, episodes, stations };
struct Caption {
    char bytes[64]{};
    unsigned size{};
    Text text() const { return {bytes, size}; }
    void add(Text value) {
        unsigned accepted = 0;
        while (accepted < value.size) {
            const auto first = static_cast<uint8_t>(value.data[accepted]);
            unsigned width = first < 128 ? 1 : first < 224 ? 2 : first < 240 ? 3 : 4;
            if (accepted + width > value.size || size + accepted + width >= sizeof(bytes))
                break;
            accepted += width;
        }
        if (accepted)
            detail::copy(bytes + size, value.data, accepted);
        size += accepted;
    }
    void number(unsigned value, unsigned padding = 1) {
        char digits[10];
        unsigned n = 0;
        do {
            digits[n++] = char('0' + value % 10);
            value /= 10;
        } while (value);
        while (n < padding)
            digits[n++] = '0';
        while (n)
            add({digits + --n, 1});
    }
    void time(unsigned seconds) {
        number(seconds / 60);
        add(":");
        number(seconds % 60, 2);
    }
};
inline Text stringText(const char* s) {
    unsigned length = 0;
    while (s[length])
        ++length;
    return {s, length};
}
inline Text translation(Text key, Locale language) {
    for (const auto& entry : messages)
        if (same(key, entry.key))
            return stringText(entry.text[unsigned(language)]);
    return key;
}
inline Caption field(Text pattern, Text title) {
    Caption text;
    for (unsigned i = 0; i < pattern.size;) {
        if (i + 7 <= pattern.size && !__builtin_memcmp(pattern.data + i, "{title}", 7)) {
            text.add(title);
            i += 7;
        } else {
            unsigned next = i + 1;
            while (next < pattern.size && pattern.data[next] != '{')
                ++next;
            text.add({pattern.data + i, next - i});
            i = next;
        }
    }
    return text;
}
constexpr uint16_t rgb(uint32_t n) {
    return uint16_t(((n >> 8) & 0xf800) | ((n >> 5) & 0x7e0) | ((n >> 3) & 0x1f));
}
constexpr uint16_t backColor = rgb(0xf8fafc), surfaceColor = rgb(0xe2e8f0), primaryColor = rgb(0x2563eb),
                   disabledColor = rgb(0xedf0f4), bodyColor = rgb(0x0f172a), mutedColor = rgb(0x94a3b8);
struct Panel {
    enum class Kind : uint8_t {
        box,
        button,
        label,
        paragraph,
        slider,
        disabledSlider,
        play,
        pause,
        stop,
        note,
        artwork
    };
    struct Node {
        Kind kind{};
        uint8_t parent{};
        WidgetRect bounds{};
        uint16_t color{};
        Command command{};
        Caption caption{};
        WidgetHandle handle{};
    };
    Node nodes[SC_WIDGET_LIMIT]{};
    unsigned count{}, built{}, clockNode{}, seekNode{};
    MainScreenHandle screen{};
    void begin() {
        count = built = clockNode = seekNode = 0;
        node(Kind::box, 0, {0, 0, 320, 196}, backColor, {});
    }
    unsigned node(Kind kind, unsigned parent, WidgetRect rect, uint16_t color, Text text,
                  Command action = Command::none) {
        if (count >= SC_WIDGET_LIMIT)
            return 0;
        auto& n = nodes[count++];
        n.kind = kind;
        n.parent = parent;
        n.bounds = rect;
        n.color = color;
        n.command = action;
        n.handle = {};
        n.caption.size = 0;
        n.caption.add(text);
        return count;
    }
    unsigned label(WidgetRect bounds, Text text, uint16_t color = bodyColor, unsigned parent = 1) {
        return node(Kind::label, parent, bounds, color, text);
    }
    void button(WidgetRect bounds, Text text, Command action, bool enabled = true, bool accent = false) {
        auto obj = node(enabled ? Kind::button : Kind::box, 1, bounds,
                        enabled ? (accent ? primaryColor : surfaceColor) : disabledColor, {},
                        enabled ? action : Command::none);
        if (accent) {
            Kind symbol = action == Command::stop ? Kind::stop : same(text, "Ⅱ") ? Kind::pause : Kind::play;
            node(symbol, obj, {int16_t(bounds.width / 2 - 8), int16_t(bounds.height / 2 - 9), 16, 19},
                 enabled ? 0xffff : mutedColor, {});
        } else {
            node(Kind::paragraph, obj, {8, 4, int16_t(bounds.width - 16), int16_t(bounds.height - 8)},
                 bodyColor, text);
        }
    }
    void seek(WidgetRect bounds, unsigned percent, bool enabled) {
        seekNode = node(enabled ? Kind::slider : Kind::disabledSlider, 1, bounds, percent, {}, Command::seek);
    }
    Status buildOne() {
        if (!screen.session || built >= count)
            return Status::ok({});
        auto& n = nodes[built];
        const WidgetHandle parent = n.parent ? nodes[n.parent - 1].handle : WidgetHandle{};
        auto make = [&]() {
            switch (n.kind) {
            case Kind::box:
                return screen.container(parent, n.bounds, n.color);
            case Kind::button:
                return screen.actionButton(parent, n.bounds, MainScreenHandle::ButtonAppearance::flat,
                                           n.color);
            case Kind::label:
                return screen.leftLabel(parent, n.bounds, n.caption.text(), n.color);
            case Kind::paragraph:
                return screen.paragraph(parent, n.bounds, n.caption.text(), n.color);
            case Kind::slider:
            case Kind::disabledSlider:
                return screen.seekSlider(parent, n.bounds, n.color, n.kind == Kind::slider);
            case Kind::play: {
                constexpr sc_widget_span spans[]{{2, 0, 5, 19},  {7, 1, 1, 17}, {8, 2, 1, 15}, {9, 3, 1, 13},
                                                 {10, 4, 1, 11}, {11, 5, 1, 9}, {12, 6, 1, 7}, {13, 7, 1, 5},
                                                 {14, 8, 1, 3},  {15, 9, 1, 1}};
                return screen.stencil(parent, n.bounds, n.color, spans);
            }
            case Kind::pause: {
                constexpr sc_widget_span spans[]{{0, 0, 5, 18}, {11, 0, 5, 18}};
                return screen.stencil(parent, n.bounds, n.color, spans);
            }
            case Kind::stop: {
                constexpr sc_widget_span spans[]{{0, 1, 16, 16}};
                return screen.stencil(parent, n.bounds, n.color, spans);
            }
            case Kind::note: {
                constexpr sc_widget_span spans[]{{29, 16, 5, 30}, {29, 16, 17, 5}, {19, 39, 15, 9}};
                return screen.stencil(parent, n.bounds, n.color, spans);
            }
            case Kind::artwork:
                return screen.image64(parent, n.bounds.x, n.bounds.y);
            }
            return Result<WidgetHandle>::err(SC_INVALID);
        };
        auto result = make();
        if (result.isErr())
            return Status::err(result.error());
        n.handle = result.value();
        ++built;
        return built < count ? screen.schedule(1) : Status::ok({});
    }
    Command action(WidgetHandle selection) const {
        if (selection.session == screen.session)
            for (unsigned i = 0; i < built; ++i)
                if (nodes[i].handle.id == selection.id)
                    return nodes[i].command;
        return Command::none;
    }
};
} // namespace media_suite
