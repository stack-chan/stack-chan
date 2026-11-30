#pragma once
#include "stackchan/wifi_setup.hpp"
namespace default_behavior {
using namespace stackchan;
class WifiSettings {
  public:
    enum class Page : uint8_t { list, password, offline };
    enum class Action : uint8_t { stay, remount, exit, boot };

  private:
    WifiSetup service_{};
    Page page_{Page::list};
    unsigned step_{}, first_{}, selected_{}, refresh_{};
    sc_wifi_status state_{};
    sc_wifi_row selectedAp_{};
    WidgetHandle back_, primary_, secondary_, region_, keyboard_, status_, primaryLabel_, secondaryLabel_;
    WidgetHandle rows_[2]{}, labels_[2]{};
    MessageBuffer<160> message_{}, extra_{};
    Text prepared_{};
    char rowTitle_[52]{};
    static constexpr unsigned firstRowStep = 7, refreshDone = 11;
    bool busy() const { return state_.state == SC_WIFI_CONNECTING || state_.state == SC_WIFI_SCANNING; }
    bool online() const { return state_.connected && state_.state != SC_WIFI_FAILED; }
    Status button(MainScreenHandle v, WidgetHandle parent, WidgetRect rect, WidgetHandle& dest) {
        auto r = v.button(parent, rect);
        if (r.isErr())
            return Status::err(r.error());
        dest = r.value();
        return Status::ok({});
    }
    Status label(MainScreenHandle v, WidgetHandle parent, WidgetRect rect, Text text,
                 WidgetHandle* out = nullptr) {
        auto r = v.label(parent, rect, text);
        if (r.isErr())
            return Status::err(r.error());
        if (out)
            *out = r.value();
        return Status::ok({});
    }
    Result<Text> tr(I18n& i, Text key) { return i.localize(key, message_); }
    Status title(MainScreenHandle v, I18n& i) {
        auto t = tr(i, page_ == Page::list       ? Text{"settings.wifiTitle"}
                       : page_ == Page::password ? Text{"settings.passwordTitle"}
                                                 : Text{"settings.offlineTitle"});
        return t.isErr() ? Status::err(t.error()) : label(v, {}, {44, 0, 232, 36}, t.value());
    }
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
        return label(view, {}, {6, int16_t(second ? 72 : 40), 308, 32}, line);
    }
    Status list(MainScreenHandle v, I18n& i, unsigned n) {
        switch (n) {
        case 3:
            return label(v, {}, {8, 36, 304, 26}, {}, &status_);
        case 4:
            return button(v, {}, {4, 64, 152, 40}, primary_);
        case 5:
            return label(v, primary_, {0, 0, 152, 40}, {}, &primaryLabel_);
        case 6:
            return button(v, {}, {164, 64, 152, 40}, secondary_);
        case 7:
            return label(v, secondary_, {0, 0, 152, 40}, {}, &secondaryLabel_);
        case 8: {
            auto r = v.scrollRegion({}, {0, 110, 320, 2 * SC_WIDGET_SCROLL_PIXELS});
            if (r.isErr())
                return Status::err(r.error());
            region_ = r.value();
            return Status::ok({});
        }
        default: {
            unsigned index = (n - 9) / 2;
            if (n % 2)
                return button(v, region_,
                              {0, int16_t(index * SC_WIDGET_SCROLL_PIXELS), 320, SC_WIDGET_SCROLL_PIXELS},
                              rows_[index]);
            return label(v, rows_[index], {0, 0, 320, SC_WIDGET_SCROLL_PIXELS}, {}, &labels_[index]);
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
        const unsigned rowIndex = (n - firstRowStep) / 2;
        if ((n - firstRowStep) % 2)
            return v.setLabel(labels_[rowIndex], prepared_);
        const unsigned index = first_ + rowIndex;
        prepared_ = {};
        if (index >= state_.count) {
            if (!state_.count && !rowIndex && state_.state != SC_WIFI_SCANNING)
                return prepare(tr(i, "settings.noNetworks"));
            return Status::ok({});
        }
        auto r = service_.row(state_.revision, index);
        if (r.isErr())
            return Status::ok({});
        const auto& row = r.value();
        char* title = rowTitle_;
        unsigned len = 0;
        while (len < 32 && row.name[len]) {
            title[len] = row.name[len];
            ++len;
        }
        title[len++] = ' ';
        title[len++] = '(';
        int signal = row.signal;
        if (signal < 0) {
            title[len++] = '-';
            signal = -signal;
        }
        if (signal >= 100)
            title[len++] = char('0' + signal / 100);
        if (signal >= 10)
            title[len++] = char('0' + signal / 10 % 10);
        title[len++] = char('0' + signal % 10);
        detail::copy(title + len, " dBm)", 5);
        len += 5;
        prepared_ = {title, len};
        return Status::ok({});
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
        first_ = 0;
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
        rows_[0] = rows_[1] = {};
    }
    void scroll(int rows) {
        if (page_ != Page::list || step_ < 13)
            return;
        int end = state_.count > 2 ? int(state_.count) - 2 : 0;
        int next = int(first_) + rows;
        first_ = unsigned(next < 0 ? 0 : next > end ? end : next);
        refresh_ = firstRowStep;
    }
    Status tick(MainScreenHandle v, I18n& i) {
        unsigned limit = page_ == Page::list ? 13 : page_ == Page::password ? 7 : 9;
        if (step_ < limit) {
            auto n = step_++;
            Status r = Status::ok({});
            if (n == 0)
                r = button(v, {}, {0, 0, 44, 36}, back_);
            else if (n == 1)
                r = label(v, back_, {0, 0, 44, 36}, "<");
            else if (n == 2)
                r = title(v, i);
            else if (page_ == Page::list)
                r = list(v, i, n);
            else if (page_ == Page::password) {
                if (n == 3)
                    r = button(v, {}, {276, 0, 44, 36}, primary_);
                else if (n == 4)
                    r = label(v, primary_, {0, 0, 44, 36}, "OK");
                else if (n == 5) {
                    unsigned len = 0;
                    while (len < 32 && selectedAp_.name[len])
                        ++len;
                    r = label(v, {}, {4, 36, 312, 20}, {selectedAp_.name, len});
                } else {
                    auto field = v.passwordKeyboard({}, {0, 56, 320, 140});
                    if (field.isErr())
                        return Status::err(field.error());
                    keyboard_ = field.value();
                }
            } else {
                if (n == 3 || n == 4)
                    r = offlineLine(v, i, n == 4);
                if (n == 5)
                    r = button(v, {}, {6, 122, 148, 48}, primary_);
                if (n == 6)
                    r = childText(v, i, primary_, {0, 0, 148, 48}, "settings.cancel");
                if (n == 7)
                    r = button(v, {}, {166, 122, 148, 48}, secondary_);
                if (n == 8)
                    r = childText(v, i, secondary_, {0, 0, 148, 48}, "settings.clearAndBoot");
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
            if (first_ >= s.count)
                first_ = 0;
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
        for (unsigned row = 0; !busy() && refresh_ >= refreshDone && row < 2; ++row) {
            if (tap.id != rows_[row].id || first_ + row >= state_.count)
                continue;
            selected_ = first_ + row;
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
