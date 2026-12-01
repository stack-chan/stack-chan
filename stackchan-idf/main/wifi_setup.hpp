#pragma once
#include "../sdk/include/stackchan/mod_abi.h"
#include "../sdk/include/stackchan/wifi_setup_abi.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>

namespace stackchan::wifi {
inline void wipe(void* ptr, size_t n) {
    auto* p = static_cast<volatile unsigned char*>(ptr);
    while (n--)
        *p++ = 0;
}
struct Credentials {
    char name[33]{}, password[65]{};
    bool empty() const { return !name[0]; }
};
struct AccessPoint {
    char name[33]{};
    int8_t rssi{};
    bool secured{};
};
class Networks {
    std::array<AccessPoint, 24> entries_{};
    unsigned count_{};
    static bool before(const AccessPoint& a, const AccessPoint& b) {
        return a.rssi != b.rssi ? a.rssi > b.rssi : std::strcmp(a.name, b.name) < 0;
    }

  public:
    void clear() { count_ = 0; }
    unsigned count() const { return count_; }
    const AccessPoint* get(unsigned index) const { return index < count_ ? &entries_[index] : nullptr; }
    void add(AccessPoint ap) {
        ap.name[32] = 0;
        if (!ap.name[0])
            return;
        unsigned i = 0;
        while (i < count_ && std::strcmp(entries_[i].name, ap.name))
            ++i;
        if (i < count_ && entries_[i].rssi >= ap.rssi)
            return;
        if (i == count_) {
            if (count_ == entries_.size()) {
                if (!before(ap, entries_.back()))
                    return;
                --i;
            } else
                ++count_;
        }
        entries_[i] = ap;
        while (i && before(entries_[i], entries_[i - 1])) {
            std::swap(entries_[i], entries_[i - 1]);
            --i;
        }
    }
};
struct Port {
    virtual bool scan() = 0;
    virtual void stopScan() = 0;
    virtual bool route(const Credentials&) = 0;
    virtual bool save(const Credentials&) = 0;
    virtual ~Port() = default;
};
class Setup {
    Port& port_;
    Networks networks_;
    Credentials saved_{}, candidate_{};
    uint32_t next_{1}, owner_{}, revision_{}, state_{SC_WIFI_IDLE};
    bool candidateActive_{}, connected_{}, scanning_{};
    void finishCandidate() {
        candidateActive_ = false;
        wipe(&candidate_, sizeof(candidate_));
    }
    bool restore() {
        finishCandidate();
        connected_ = false;
        return port_.route(saved_);
    }
    void cancelWork() {
        if (scanning_) {
            scanning_ = false;
            port_.stopScan();
        }
        if (candidateActive_)
            restore();
    }

  public:
    explicit Setup(Port& port) : port_(port) {}
    void boot(const Credentials& saved) { saved_ = saved; }
    uint32_t open() {
        if (owner_ || !next_)
            return 0;
        owner_ = next_++;
        state_ = connected_ ? SC_WIFI_ONLINE : SC_WIFI_IDLE;
        networks_.clear();
        ++revision_;
        return owner_;
    }
    bool owns(uint32_t id) const { return id && owner_ == id; }
    bool active() const { return owner_ != 0; }
    bool close(uint32_t id) {
        if (!owns(id))
            return false;
        cancelWork();
        owner_ = 0;
        networks_.clear();
        ++revision_;
        return true;
    }
    void closeOwner() {
        if (owner_)
            close(owner_);
    }
    bool cancel(uint32_t id) {
        if (!owns(id))
            return false;
        cancelWork();
        state_ = connected_ ? SC_WIFI_ONLINE : SC_WIFI_IDLE;
        ++revision_;
        return true;
    }
    bool scan(uint32_t id) {
        if (!owns(id) || scanning_ || candidateActive_)
            return false;
        if (!port_.scan()) {
            state_ = SC_WIFI_FAILED;
            ++revision_;
            return false;
        }
        networks_.clear();
        scanning_ = true;
        state_ = SC_WIFI_SCANNING;
        ++revision_;
        return true;
    }
    void found(AccessPoint ap) {
        if (scanning_)
            networks_.add(ap);
    }
    void scanFinished(bool ok) {
        if (!scanning_)
            return;
        scanning_ = false;
        state_ = ok ? SC_WIFI_LIST : SC_WIFI_FAILED;
        ++revision_;
    }
    bool row(sc_wifi_row& out) const {
        const auto* ap = networks_.get(out.index);
        if (!owns(out.handle) || revision_ != out.revision || scanning_ || !ap)
            return false;
        std::memcpy(out.name, ap->name, sizeof(out.name));
        out.signal = ap->rssi;
        out.secured = ap->secured;
        return true;
    }
    bool read(sc_wifi_status& r) const {
        if (!owns(r.handle))
            return false;
        r.revision = revision_;
        r.state = state_;
        r.count = networks_.count();
        r.connected = connected_;
        return true;
    }
    bool connect(const sc_wifi_connect& r, const char* password, size_t length) {
        const auto* ap = networks_.get(r.index);
        if (!owns(r.handle) || r.revision != revision_ || !ap || scanning_ || candidateActive_ ||
            length > 64 || (ap->secured && !length) || (!ap->secured && length))
            return false;
        std::memcpy(candidate_.name, ap->name, sizeof(candidate_.name));
        if (length)
            std::memcpy(candidate_.password, password, length);
        candidate_.password[length] = 0;
        candidateActive_ = true;
        connected_ = false;
        state_ = SC_WIFI_CONNECTING;
        ++revision_;
        if (port_.route(candidate_))
            return true;
        restore();
        state_ = SC_WIFI_FAILED;
        return false;
    }
    bool probing() const { return candidateActive_; }
    void link(bool online) { connected_ = online; }
    void arrived() {
        connected_ = true;
        if (!candidateActive_)
            return;
        if (!port_.save(candidate_)) {
            restore();
            state_ = SC_WIFI_FAILED;
        } else {
            saved_ = candidate_;
            finishCandidate();
            state_ = SC_WIFI_ONLINE;
        }
        ++revision_;
    }
    bool lostCandidate() {
        connected_ = false;
        if (!candidateActive_)
            return false;
        restore();
        state_ = SC_WIFI_FAILED;
        ++revision_;
        return true;
    }
    bool offline(uint32_t id) {
        if (!owns(id) || !port_.save({}))
            return false;
        if (scanning_) {
            scanning_ = false;
            port_.stopScan();
        }
        finishCandidate();
        wipe(&saved_, sizeof(saved_));
        connected_ = false;
        state_ = SC_WIFI_IDLE;
        ++revision_;
        return port_.route(saved_);
    }
};
} // namespace stackchan::wifi
