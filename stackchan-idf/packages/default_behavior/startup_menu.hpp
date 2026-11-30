#pragma once
#include "settings_chrome.hpp"
#include "stackchan/sd_mods.hpp"

namespace default_behavior {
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
    I18n strings{};
    static constexpr Translation fileTerms[]{
        {"mods.none", {"/mods にSCMODなし", "No SCMOD files in /mods", "/mods 中没有 SCMOD 文件"}},
        {"mods.rejected", {"SCMODの確認に失敗しました", "This SCMOD cannot be used", "此 SCMOD 无法使用"}},
    };
    void reset(Page next) {
        page = next;
        step = line = 0;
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
    Status splash(MainScreenHandle v) {
        if (step >= 7)
            return Status::ok({});
        unsigned n = step++;
        Status s = Status::ok({});
        if (n == 0)
            s = node(v.screenBackground(0x1082));
        else if (n == 1) {
            constexpr Text brand{"Stack-chan[・＿・]"};
            constexpr WidgetRect area{0, 66, 320, 42};
            auto label = v.brandLabel({}, area, brand);
            if (label.isErr() && (label.error() == SC_INVALID || label.error() == SC_UNAVAILABLE))
                label = v.label({}, area, brand, 0xffff);
            s = node(label);
        } else if (n == 2) {
            auto text = strings.localize("splash.starting", caption);
            s = text.isErr() ? Status::err(text.error())
                             : node(v.leftLabel({}, {12, 108, 296, 12}, text.value(), 0xbe19));
        } else if (n < 5)
            s = action(v, n - 3, left, {8, 184, 148, 44}, "apps", "mods.title");
        else
            s = action(v, n - 5, right, {164, 184, 148, 44}, "settings", "settings.title");
        return s.isErr() || step == 7 ? s : v.schedule(1);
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
} // namespace default_behavior
