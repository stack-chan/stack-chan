#pragma once
#include "settings_chrome.hpp"
#include "stackchan/wifi_setup.hpp"
namespace default_behavior {
using namespace stackchan;
class WifiSettings {
  public:
    enum class Page : uint8_t { list, password, offline };
    enum class Action : uint8_t { stay, remount, exit, boot };

  private:
    WifiSetup service_{};
    SettingsHeader header_{};
    Page page_{Page::list};
    unsigned step_{}, offset_{}, selected_{}, refresh_{};
    sc_wifi_status state_{};
    sc_wifi_row selectedAp_{};
    WidgetHandle back_, primary_, secondary_, region_, keyboard_, status_, primaryLabel_, secondaryLabel_;
    static constexpr unsigned rowHeight = 40, viewportHeight = 114, visibleRows = 4;
    WidgetHandle rows_[visibleRows]{};
    MessageBuffer<160> message_{}, extra_{};
    Text prepared_{};
    static constexpr unsigned firstRowStep = 7, refreshDone = firstRowStep + visibleRows;
    static constexpr unsigned listSteps = SettingsHeader::steps + 6 + visibleRows;
    bool busy() const { return state_.state == SC_WIFI_CONNECTING || state_.state == SC_WIFI_SCANNING; }
    bool online() const { return state_.connected && state_.state != SC_WIFI_FAILED; }
    Status button(MainScreenHandle v, WidgetHandle parent, WidgetRect rect, WidgetHandle& dest,
                  Text icon = {}, uint16_t color = 0x2125) {
        auto appearance =
            parent.id ? MainScreenHandle::ButtonAppearance::row : MainScreenHandle::ButtonAppearance::rounded;
        auto r = v.actionButton(parent, rect, appearance, color, icon);
        if (r.isErr())
            return Status::err(r.error());
        dest = r.value();
        return Status::ok({});
    }
    Status label(MainScreenHandle v, WidgetHandle parent, WidgetRect rect, Text text,
                 WidgetHandle* out = nullptr) {
        auto r = v.leftLabel(parent, rect, text, 0xffff);
        if (r.isErr())
            return Status::err(r.error());
        if (out)
            *out = r.value();
        return Status::ok({});
    }
    Result<Text> tr(I18n& i, Text key) { return i.localize(key, message_); }
    Status childText(MainScreenHandle v, I18n& i, WidgetHandle node, WidgetRect rect, Text key) {
        auto t = tr(i, key);
        return t.isErr() ? Status::err(t.error()) : label(v, node, rect, t.value());
    }
    Status offlineLine(MainScreenHandle view, I18n& i18n, bool second) {
        auto prompt = tr(i18n, "settings.offlineConfirm");
        if (prompt.isErr())
            return Status::err(prompt.error());
        auto text = prompt.value();
        unsigned split = 0;
        while (split < text.size && text.data[split] != '\n')
            ++split;
        if (second && split == text.size)
            return Status::ok({});
        const Text line =
            second ? Text{text.data + split + 1, text.size - split - 1} : Text{text.data, split};
        return label(view, {}, {20, int16_t(second ? 94 : 58), 280, 36}, line);
    }
    Status list(MainScreenHandle v, I18n& i, unsigned n) {
        switch (n) {
        case 3:
            return label(v, {}, {12, 44, 296, 28}, {}, &status_);
        case 4:
            return button(v, {}, {8, 76, 148, 44}, primary_, "scan");
        case 5:
            return label(v, primary_, {42, 0, 98, 44}, {}, &primaryLabel_);
        case 6:
            return button(v, {}, {164, 76, 148, 44}, secondary_, "play", 0x464f);
        case 7:
            return label(v, secondary_, {42, 0, 98, 44}, {}, &secondaryLabel_);
        case 8: {
            auto r = v.scrollRegion({}, {0, 126, 320, viewportHeight}, true);
            if (r.isErr())
                return Status::err(r.error());
            region_ = r.value();
            return Status::ok({});
        }
        default: {
            const unsigned index = n - 9;
            auto row = v.levelRow(region_, {0, int16_t(index * rowHeight), 320, rowHeight});
            if (row.isErr())
                return Status::err(row.error());
            rows_[index] = row.value();
            return Status::ok({});
        }
        }
    }
    Status prepare(Result<Text> text) {
        if (text.isErr())
            return Status::err(text.error());
        prepared_ = text.value();
        return Status::ok({});
    }
    Status refresh(MainScreenHandle v, I18n& i) {
        unsigned n = refresh_++;
        if (n == 0) {
            constexpr Text keys[]{"status.notConnected", "status.scanning",  "status.ready",
                                  "status.connecting",   "status.connected", "status.failed"};
            unsigned which = state_.state < 6 ? state_.state : 0;
            if ((which == SC_WIFI_LIST || which == SC_WIFI_IDLE) && state_.connected)
                which = SC_WIFI_ONLINE;
            return prepare(i.localize(keys[which], extra_));
        }
        if (n == 1) {
            LocalizationValue arg{"status", prepared_};
            return prepare(i.localize("settings.wifiStatus", message_, &arg, 1));
        }
        if (n == 2)
            return v.setLabel(status_, prepared_);
        if (n == 3 || n == 5) {
            Text key = n == 3 ? (busy() ? Text{"settings.cancel"} : Text{"settings.scan"})
                              : (online() ? Text{"settings.boot"} : Text{"splash.offline"});
            return prepare(tr(i, key));
        }
        if (n == 4 || n == 6)
            return v.setLabel(n == 4 ? primaryLabel_ : secondaryLabel_, prepared_);
        const unsigned rowIndex = n - firstRowStep;
        const unsigned index = offset_ / rowHeight + rowIndex;
        const int16_t y = int16_t(int(rowIndex * rowHeight) - int(offset_ % rowHeight));
        if (index >= state_.count) {
            if (!state_.count && !rowIndex) {
                auto caption = tr(i, "settings.noNetworks");
                if (caption.isErr())
                    return Status::err(caption.error());
                return v.setLevelRow(rows_[rowIndex], y, 0, caption.value());
            }
            return v.setLevelRow(rows_[rowIndex], y, 0, {});
        }
        auto r = service_.row(state_.revision, index);
        if (r.isErr())
            return v.setLevelRow(rows_[rowIndex], y, 0, {});
        auto row = r.value();
        unsigned len = 0, units = 0, prefix = 0;
        while (len < 32 && row.name[len]) {
            const unsigned char byte = row.name[len];
            if ((byte & 0xc0) != 0x80)
                units += byte >= 0xf0 ? 2 : 1;
            if (units <= 27)
                prefix = len + 1;
            ++len;
        }
        if (units > 30) {
            detail::copy(row.name + prefix, "...", 3);
            len = prefix + 3;
        }
        const unsigned bars = row.signal >= -60 ? 4 : row.signal >= -70 ? 3 : row.signal >= -82 ? 2 : 1;
        return v.setLevelRow(rows_[rowIndex], y, bars, {row.name, len});
    }

  public:
    bool open() {
        if (service_.id)
            close();
        auto s = WifiSetup::open();
        if (s.isErr())
            return false;
        service_ = s.value();
        page_ = Page::list;
        offset_ = 0;
        return true;
    }
    void close() {
        if (service_.id)
            service_.close();
        service_ = {};
        selectedAp_ = {};
    }
    void mount() {
        step_ = 0;
        refresh_ = refreshDone;
        prepared_ = {};
        state_ = {};
        back_ = primary_ = secondary_ = keyboard_ = {};
        for (auto& row : rows_)
            row = {};
    }
    void scroll(int pixels) {
        if (page_ != Page::list || step_ < listSteps)
            return;
        const int end = int(state_.count * rowHeight) - int(viewportHeight);
        const int next = int(offset_) + pixels;
        offset_ = unsigned(end <= 0 || next < 0 ? 0 : next > end ? end : next);
        if (refresh_ >= firstRowStep)
            refresh_ = firstRowStep;
    }
    Status tick(MainScreenHandle v, I18n& i) {
        unsigned limit = page_ == Page::list ? listSteps : page_ == Page::password ? 8 : 10;
        if (step_ < limit) {
            const unsigned stage = step_++;
            const unsigned n = stage < SettingsHeader::steps ? stage : stage - SettingsHeader::steps + 3;
            Status r = Status::ok({});
            if (stage < SettingsHeader::steps) {
                const Text key = page_ == Page::list       ? Text{"settings.wifiTitle"}
                                 : page_ == Page::password ? Text{"settings.passwordTitle"}
                                                           : Text{"settings.offlineTitle"};
                r = header_.build(v, i, key, n);
                back_ = header_.back;
            } else if (page_ == Page::list)
                r = list(v, i, n);
            else if (page_ == Page::password) {
                if (n == 3) {
                    auto check = v.actionButton({}, {280, 0, 40, 40},
                                                MainScreenHandle::ButtonAppearance::plain, 0x2125, "check");
                    if (check.isErr())
                        return Status::err(check.error());
                    primary_ = check.value();
                } else if (n == 4)
                    r = Status::ok({});
                else if (n == 5) {
                    char name[33]{};
                    unsigned len = 0, characters = 0, clipped = 0;
                    while (len < 32 && selectedAp_.name[len]) {
                        auto c = static_cast<unsigned char>(selectedAp_.name[len]);
                        if ((c & 0xc0) != 0x80) {
                            if (characters == 27)
                                clipped = len;
                            characters += c >= 0xf0 ? 2 : 1;
                        }
                        name[len] = selectedAp_.name[len];
                        ++len;
                    }
                    if (characters > 30) {
                        len = clipped;
                        for (unsigned j = 0; j < 3; ++j)
                            name[len++] = '.';
                    }
                    r = v.leftLabel({}, {12, 40, 296, 12}, {name, len}, 0xbe19).map([](WidgetHandle) {
                        return Unit{};
                    });
                } else {
                    auto field = v.passwordKeyboard({}, {0, 52, 320, 188}, primary_);
                    if (field.isErr())
                        return Status::err(field.error());
                    keyboard_ = field.value();
                }
            } else {
                if (n == 3 || n == 4)
                    r = offlineLine(v, i, n == 4);
                if (n == 5)
                    r = button(v, {}, {8, 180, 148, 44}, primary_, "back");
                if (n == 6)
                    r = childText(v, i, primary_, {42, 0, 98, 44}, "settings.cancel");
                if (n == 7)
                    r = button(v, {}, {164, 180, 148, 44}, secondary_, "play", 0xeb0c);
                if (n == 8)
                    r = childText(v, i, secondary_, {42, 0, 98, 44}, "settings.clearAndBoot");
            }
            if (r.isErr())
                return r;
            return step_ < limit || page_ == Page::list ? v.schedule(1) : Status::ok({});
        }
        if (page_ != Page::list)
            return Status::ok({});
        if (refresh_ >= refreshDone) {
            auto result = service_.status();
            if (result.isErr())
                return Status::err(result.error());
            auto s = result.value();
            if (state_.handle && state_.revision == s.revision && state_.connected == s.connected)
                return v.schedule(200);
            state_ = s;
            scroll(0);
            refresh_ = 0;
            return v.schedule(1);
        }
        auto r = refresh(v, i);
        return r.isErr() ? r : v.schedule(refresh_ == refreshDone ? 200 : 1);
    }
    Action back() {
        if (page_ != Page::list) {
            page_ = Page::list;
            selectedAp_ = {};
            return Action::remount;
        }
        close();
        return Action::exit;
    }
    Action tapped(MainScreenHandle v, WidgetHandle tap) {
        if (tap.id == back_.id)
            return back();
        if (page_ == Page::password) {
            if (!keyboard_.id || (tap.id != keyboard_.id && tap.id != primary_.id))
                return Action::stay;
            auto r = service_.connect(selectedAp_.revision, selected_, keyboard_);
            if (r.isErr()) {
                v.schedule(1);
                return Action::stay;
            }
            page_ = Page::list;
            selectedAp_ = {};
            return Action::remount;
        }
        if (page_ == Page::offline) {
            if (tap.id == primary_.id)
                return back();
            if (tap.id == secondary_.id && service_.clearAndBoot().isOk()) {
                close();
                return Action::boot;
            }
            return Action::stay;
        }
        if (!state_.handle)
            return Action::stay;
        if (tap.id == primary_.id) {
            if (busy())
                service_.cancel();
            else
                service_.scan();
            v.schedule(1);
            return Action::stay;
        }
        if (tap.id == secondary_.id && !busy()) {
            if (online()) {
                close();
                return Action::boot;
            }
            page_ = Page::offline;
            return Action::remount;
        }
        for (unsigned row = 0; !busy() && refresh_ >= refreshDone && row < visibleRows; ++row) {
            if (tap.id != rows_[row].id || offset_ / rowHeight + row >= state_.count)
                continue;
            selected_ = offset_ / rowHeight + row;
            auto ap = service_.row(state_.revision, selected_);
            if (ap.isErr())
                return Action::stay;
            selectedAp_ = ap.value();
            if (selectedAp_.secured) {
                page_ = Page::password;
                return Action::remount;
            }
            service_.connect(selectedAp_.revision, selected_);
            v.schedule(1);
            break;
        }
        return Action::stay;
    }
};
} // namespace default_behavior
