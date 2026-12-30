#pragma once
#include "settings_chrome.hpp"
#include "stackchan/boot_wifi.hpp"
#include "stackchan/sd_mods.hpp"

namespace stackchan::startup_ui {
struct StartupMenu : SettingsHeader {
    enum class Page : uint8_t { splash, list, cardError, empty, confirm, installing, rejected, writeFailed };
    static constexpr unsigned slots = 6;
    static constexpr int height = 44, viewport = 184;
    Page page{Page::splash};
    uint32_t count{};
    int offset{};
    unsigned step{}, rowCount{};
    bool submitted{};
    WidgetHandle left{}, right{}, region{}, rows[slots]{}, labels[slots - 1]{};
    char name[SC_SD_MOD_NAME_MAX + 1]{};
    Text selected{}, remaining{};
    unsigned line{}, lineCount{};
    MessageBuffer<256> body{};
    MessageBuffer<96> caption{};
    static constexpr unsigned textSlots = 7;
    WidgetHandle textRows[textSlots]{};
    unsigned paintRow{textSlots};
    Text hostText{}, heading{};
    I18n strings{};
    static constexpr Translation fileTerms[]{
        {"mods.none", {"/mods にSCMODなし", "No SCMOD files in /mods", "/mods 中没有 SCMOD 文件"}},
        {"mods.rejected", {"SCMODの確認に失敗しました", "This SCMOD cannot be used", "此 SCMOD 无法使用"}},
    };
    void reset(Page next) {
        page = next;
        step = line = lineCount = 0;
        remaining = hostText = heading = {};
        paintRow = textSlots;
        submitted = false;
        back = left = right = region = {};
        for (auto& row : rows)
            row = {};
        for (auto& label : labels)
            label = {};
        strings.useCatalog(fileTerms);
    }
    void refresh() {
        offset = 0;
        auto result = SdMods::count();
        count = result.isOk() ? result.value() : 0;
        reset(result.isErr() ? Page::cardError : count ? Page::list : Page::empty);
        rowCount = count < slots ? count : slots;
    }
    static Status node(Result<WidgetHandle> n) { return n.isErr() ? Status::err(n.error()) : Status::ok({}); }
    static Status assign(WidgetHandle& target, Result<WidgetHandle> n) {
        if (n.isErr())
            return Status::err(n.error());
        target = n.value();
        return Status::ok({});
    }
    Status action(MainScreenHandle v, unsigned phase, WidgetHandle& handle, WidgetRect bounds, Text icon,
                  Text key) {
        if (!phase)
            return assign(handle, v.actionButton({}, bounds, MainScreenHandle::ButtonAppearance::rounded,
                                                 0x2125, icon));
        auto text = strings.localize(key, caption);
        return text.isErr()
                   ? Status::err(text.error())
                   : node(v.leftLabel(handle, {42, 0, int16_t(bounds.width - 44), 44}, text.value()));
    }
    Status splashStep(MainScreenHandle v) {
        if (step >= 7)
            return Status::ok({});
        unsigned n = step++;
        if (n == 0)
            return node(v.screenBackground(0x1082));
        if (n == 1) {
            constexpr Text brand{"Stack-chan[・＿・]"};
            constexpr WidgetRect area{0, 66, 320, 42};
            auto label = v.brandLabel({}, area, brand);
            if (label.isErr() && (label.error() == SC_INVALID || label.error() == SC_UNAVAILABLE))
                label = v.label({}, area, brand, 0xffff);
            return node(label);
        }
        if (n == 2) {
            auto text = strings.localize("splash.starting", caption);
            return text.isErr() ? Status::err(text.error())
                                : node(v.leftLabel({}, {12, 108, 296, 12}, text.value(), 0xbe19));
        }
        if (n < 5)
            return action(v, n - 3, left, {8, 184, 148, 44}, "apps", "mods.title");
        return action(v, n - 5, right, {164, 184, 148, 44}, "settings", "settings.title");
    }
    Status splash(MainScreenHandle v) {
        auto s = splashStep(v);
        return s.isErr() || step == 7 ? s : v.schedule(1);
    }
    Status firstSplash(MainScreenHandle v) {
        return splashStep(v).andThen([&](Unit) { return splash(v); });
    }
    Status failure(MainScreenHandle v, bool network) {
        const unsigned n = step++;
        Status result = Status::ok({});
        if (!n)
            result = node(v.screenBackground(0x1082));
        else if (n == 1 || n == 2) {
            Text key = n == 1    ? Text("splash.failed")
                       : network ? Text("splash.phase.network")
                                 : Text("splash.phase.behavior");
            auto text = strings.localize(key, caption);
            result = text.isErr()
                         ? Status::err(text.error())
                         : node(v.leftLabel({}, {12, int16_t(n == 1 ? 44 : 72), 296, 28}, text.value()));
        } else if (n == 3)
            result = node(v.leftLabel({}, {12, 100, 296, 28}, "Error", 0xbe19));
        else if (n < 6)
            result = action(v, n - 4, right, {104, 184, 112, 44}, "retry", "mods.restart");
        return result.isErr() || step >= 6 ? result : v.schedule(1);
    }
    Text visibleHostLine(unsigned slot) const {
        const unsigned index = unsigned(offset / 12) + slot;
        if (!index)
            return heading;
        if (index > lineCount)
            return {};
        auto text = hostText;
        for (unsigned i = 1; i < index; ++i)
            nextLine(text);
        return nextLine(text);
    }
    int16_t hostLineTop(unsigned slot) const { return int16_t(int(slot) * 12 - offset % 12); }
    Status scrollHost(MainScreenHandle v, int pixels) {
        if (lineCount < 6 || step < 14)
            return Status::ok({});
        const int maximum = int(lineCount + 1) * 12 - 72;
        const int64_t wanted = int64_t(offset) + pixels;
        const int next = wanted <= 0 ? 0 : wanted >= maximum ? maximum : int(wanted);
        if (offset == next)
            return Status::ok({});
        offset = next;
        paintRow = 0;
        return v.schedule(1);
    }
    Status longHost(MainScreenHandle v) {
        if (step >= 14) {
            if (paintRow == textSlots)
                return Status::ok({});
            const auto slot = paintRow++;
            auto r = v.setScrollChildTop(textRows[slot], hostLineTop(slot));
            if (r.isOk())
                r = v.setLabel(textRows[slot], visibleHostLine(slot));
            return r.isErr() || paintRow == textSlots ? r : v.schedule(1);
        }
        const auto n = step++;
        Status r = Status::ok({});
        if (!n)
            r = node(v.screenBackground(0x1082));
        else if (n == 1)
            r = node(v.brandLabel({}, {0, 12, 320, 42}, "Stack-chan[・＿・]"));
        else if (n == 2)
            r = assign(region, v.scrollRegion({}, {12, 54, 296, 72}, true));
        else if (n < 3 + textSlots) {
            const auto slot = n - 3;
            r = assign(textRows[slot],
                       v.leftLabel(region, {0, hostLineTop(slot), 296, 12}, visibleHostLine(slot), 0xbe19));
        } else if (n < 12)
            r = action(v, n - 10, left, {8, 184, 148, 44}, "retry", "splash.retry");
        else
            r = action(v, n - 12, right, {164, 184, 148, 44}, "offline", "splash.offline");
        return r.isErr() || step == 14 ? r : v.schedule(1);
    }
    Status network(MainScreenHandle v, const sc_boot_wifi_status& state) {
        const bool recovery = state.state == SC_BOOT_WIFI_CHOICE;
        const bool server = recovery && state.server[0];
        if (!step && server) {
            unsigned bytes = 0;
            while (bytes < sizeof(state.server) && state.server[bytes])
                ++bytes;
            remaining = {state.server, bytes};
            hostText = remaining;
            auto rest = remaining;
            while (rest.size) {
                nextLine(rest);
                ++lineCount;
            }
            if (lineCount > 5) {
                offset = 0;
                const auto title = strings.localize("boot.timeSyncFailed", body);
                if (title.isErr())
                    return Status::err(title.error());
                heading = title.value();
            }
        }
        if (server && lineCount > 5)
            return longHost(v);
        const unsigned offset = 3 + lineCount;
        const unsigned limit = recovery ? offset + 4 : 3;
        if (step >= limit)
            return Status::ok({});
        auto n = step++;
        Status s = Status::ok({});
        if (n == 0)
            s = node(v.screenBackground(0x1082));
        else if (n == 1)
            s = node(v.brandLabel({}, {0, int16_t(server ? 12 : 66), 320, 42}, "Stack-chan[・＿・]"));
        else if (n == 2) {
            Text key = !recovery                                  ? Text("splash.connecting")
                       : state.reason == SC_BOOT_WIFI_CLOCK_ERROR ? Text("boot.timeSyncFailed")
                       : state.reason == SC_BOOT_WIFI_NOT_FOUND   ? Text("boot.wifiNotFound")
                                                                  : Text("boot.wifiFailed");
            const LocalizationValue values[]{{"attempt", double(state.attempt)}, {"maxAttempts", 3.0}};
            auto message = strings.localize(key, caption, values, recovery ? 0 : 2);
            s = message.isErr() ? Status::err(message.error())
                                : node(v.leftLabel({}, {12, int16_t(server ? 54 : 108), 296, 12},
                                                   message.value(), 0xbe19));
        } else if (server && n < offset) {
            s = node(v.leftLabel({}, {12, int16_t(66 + 12 * line++), 296, 12}, nextLine(remaining), 0xbe19));
        } else if (n < offset + 2)
            s = action(v, n - offset, left, {8, 184, 148, 44}, "retry", "splash.retry");
        else
            s = action(v, n - offset - 2, right, {164, 184, 148, 44}, "offline", "splash.offline");
        return s.isErr() || step == limit ? s : v.schedule(1);
    }
    // A sixth row is visible only within the last seven pixels; its caption is outside the viewport.
    unsigned firstPaint() const { return steps + 1 + rowCount + (rowCount == slots ? slots - 1 : rowCount); }
    unsigned ready() const { return firstPaint() + rowCount; }
    Status list(MainScreenHandle v, unsigned n) {
        const unsigned first = firstPaint();
        if (n == steps)
            return assign(region, v.scrollRegion({}, {0, 48, 320, viewport}, true));
        if (n < steps + 1 + rowCount) {
            const unsigned slot = n - steps - 1;
            return assign(rows[slot],
                          v.actionButton(region, {8, int16_t(slot * height), 304, height},
                                         MainScreenHandle::ButtonAppearance::rounded, 0x2125, "apps"));
        }
        if (n < first) {
            const unsigned slot = n - steps - 1 - rowCount;
            return assign(labels[slot], v.leftLabel(rows[slot], {42, 0, 256, height}, {}));
        }
        const unsigned slot = n - first, index = unsigned(offset / height) + slot;
        auto position = v.setScrollChildTop(
            rows[slot], int16_t(index < count ? int(slot) * height - offset % height : viewport));
        if (position.isErr() || slot == slots - 1 || index >= count)
            return position;
        char bytes[SC_SD_MOD_NAME_MAX + 1];
        auto result = SdMods::name(index, bytes, sizeof(bytes));
        if (result.isErr())
            return Status::err(result.error());
        auto text = result.value();
        if (text.size > 63) {
            unsigned at = 60;
            while ((uint8_t(bytes[at]) & 0xc0) == 0x80)
                --at;
            bytes[at++] = '.';
            bytes[at++] = '.';
            bytes[at++] = '.';
            text = {bytes, at};
        }
        return v.setLabel(labels[slot], text);
    }
    Status scroll(MainScreenHandle v, int pixels) {
        if (page != Page::list || step < firstPaint())
            return Status::ok({});
        const int64_t max = int64_t(count) * height - viewport;
        int64_t wanted = int64_t(offset) + pixels;
        if (wanted > max)
            wanted = max;
        if (wanted < 0)
            wanted = 0;
        if (wanted > INT32_MAX)
            wanted = INT32_MAX;
        if (offset == wanted)
            return Status::ok({});
        offset = int(wanted);
        step = firstPaint();
        return v.schedule(1);
    }
    int selectedRow(WidgetHandle target) const {
        if (page != Page::list || step != ready())
            return -1;
        for (unsigned slot = 0; slot < rowCount; ++slot) {
            const unsigned index = unsigned(offset / height) + slot;
            if (index < count && target.id == rows[slot].id)
                return int(index);
        }
        return -1;
    }
    Status select(uint32_t index) {
        auto result = SdMods::name(index, name, sizeof(name));
        if (result.isErr())
            return Status::err(result.error());
        selected = result.value();
        reset(Page::confirm);
        return Status::ok({});
    }
    Status message() {
        Text key;
        switch (page) {
        case Page::confirm:
            key = "mods.confirm";
            break;
        case Page::installing:
            key = "mods.installing";
            break;
        case Page::cardError:
            key = "mods.cardError";
            break;
        case Page::empty:
            key = "mods.none";
            break;
        case Page::rejected:
            key = "mods.rejected";
            break;
        default:
            key = "mods.writeFailed";
            break;
        }
        LocalizationValue param{"name", selected};
        auto result = strings.localize(key, body, &param, page == Page::confirm ? 1 : 0);
        if (result.isErr())
            return Status::err(result.error());
        remaining = result.value();
        lineCount = 0;
        for (auto rest = remaining; rest.size; ++lineCount)
            nextLine(rest);
        return Status::ok({});
    }
    static Text nextLine(Text& rest) {
        unsigned bytes = 0, width = 0;
        while (bytes < rest.size && rest.data[bytes] != '\n') {
            const auto c = uint8_t(rest.data[bytes]);
            unsigned len = c < 128 ? 1 : c < 224 ? 2 : c < 240 ? 3 : 4;
            unsigned advance = c < 128 ? 6 : 12;
            if (bytes + len > 63 || width + advance > 296)
                break;
            bytes += len;
            width += advance;
        }
        Text text{rest.data, bytes};
        const unsigned used = bytes + (bytes < rest.size && rest.data[bytes] == '\n');
        rest = {rest.data + used, rest.size - used};
        return text;
    }
    Status drawLine(MainScreenHandle v) {
        const int y = 118 - int(lineCount) * 6 + int(line++) * 12;
        auto item = v.leftLabel({}, {12, int16_t(y), 296, 12}, nextLine(remaining), 0xbe19);
        return node(item);
    }
    Status manager(MainScreenHandle v) {
        if (page == Page::list && step >= ready())
            return Status::ok({});
        if (page != Page::list && page != Page::installing &&
            step >= steps + 1 + line + (page == Page::confirm ? 4 : 2) && !remaining.size)
            return Status::ok({});
        const unsigned n = step++;
        Status result = Status::ok({});
        if (n < steps) {
            if (page != Page::installing || n != 2)
                result = build(v, strings, "mods.title", n);
        } else if (page == Page::list) {
            result = list(v, n);
            if (step == ready())
                return result;
        } else if (n == steps)
            result = message();
        else if (remaining.size)
            result = drawLine(v);
        else if (page == Page::installing) {
            if (n == steps + 1 + line)
                return v.schedule(40);
            if (submitted)
                return Status::ok({});
            submitted = true;
            return SdMods::install(selected);
        } else {
            const unsigned phase = n - steps - 1 - line;
            if (page == Page::confirm) {
                result = phase < 2
                             ? action(v, phase, left, {8, 184, 148, 44}, "back", "settings.cancel")
                             : action(v, phase - 2, right, {164, 184, 148, 44}, "check", "mods.install");
                if (phase == 3)
                    return result;
            } else {
                result = action(v, phase, right, {86, 184, 148, 44}, "retry", "splash.retry");
                if (phase == 1)
                    return result;
            }
        }
        return result.isErr() ? result : v.schedule(1);
    }
};
} // namespace stackchan::startup_ui
