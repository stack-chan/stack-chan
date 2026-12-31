#include "boot_wifi_session.hpp"
#include "stackchan/context.hpp"
#include "wifi_credentials.hpp"
#include <ctime>
#include <esp_event.h>
#include <esp_log.h>
#include <esp_netif_sntp.h>
#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
#include "wifi_fixture.hpp"
#include <esp_mac.h>
#include <esp_rom_crc.h>
#endif
#include <esp_netif.h>
#include <esp_timer.h>
#include <esp_wifi.h>
#include <condition_variable>
#include <chrono>
#include <mutex>
namespace {
using namespace stackchan;
using namespace stackchan::wifi;
class Station final : public Port {
    std::mutex lock_;
    std::atomic<NetworkState>* network_{};
    esp_timer_handle_t timer_{};
    esp_event_handler_instance_t wireless_{}, ip_{};
    esp_netif_t* netif_{};
    Credentials desired_{};
    Setup setup_{*this};
    BootSession bootChoice_;
    bool awaitStart_{}, ownClock_{};
    bool bootScanning_{};
    unsigned scansLeft_{};
    static bool clockReady() {
        return !CONFIG_STACKCHAN_BOOT_SNTP_SERVER[0] || std::time(nullptr) > 1672722071;
    }
    void stopClock() {
        if (ownClock_) {
            esp_netif_sntp_deinit();
            ownClock_ = false;
        }
    }
    void bootAction(BootSession::Action action) {
        using Action = BootSession::Action;
        if (action == Action::none)
            return;
        auto now = esp_timer_get_time();
        if (action == Action::connect) {
            if (*network_ == NetworkState::connected)
                action = bootChoice_.joined(now, clockReady());
            else {
                Credentials saved{};
                awaitStart_ = true;
                scansLeft_ = 3;
                const bool started = Store::load(saved) == ESP_OK && !saved.empty() && route(saved);
                wipe(&saved, sizeof(saved));
                if (started)
                    return;
                action = bootChoice_.failed(now, SC_BOOT_WIFI_CONNECTION_ERROR);
            }
        }
        if (action == Action::synchronize) {
            esp_sntp_config_t config = ESP_NETIF_SNTP_DEFAULT_CONFIG(CONFIG_STACKCHAN_BOOT_SNTP_SERVER);
            auto err = esp_netif_sntp_init(&config);
            ownClock_ = err == ESP_OK;
            if (ownClock_ || err == ESP_ERR_INVALID_STATE)
                return;
            action = bootChoice_.failed(now, SC_BOOT_WIFI_CLOCK_ERROR);
        }
        if (action == Action::stop) {
            stopClock();
            awaitStart_ = true;
            bootScanning_ = false;
            route({});
        }
    }
    void releaseBoot() {
        if (!bootChoice_.active())
            return;
        const bool resume = bootChoice_.controlsRetry();
        bootChoice_.close();
        stopClock();
        awaitStart_ = false;
        if (resume) {
            Credentials saved{};
            if (Store::load(saved) == ESP_OK)
                route(saved);
            wipe(&saved, sizeof(saved));
        }
    }
    bool initialized_{}, driver_{}, started_{}, stopping_{}, scanWaiting_{}, scanActive_{}, scanCancelled_{};
    unsigned retryMs_{500};
    bool peerRadio_{};
    std::condition_variable radioChanged_;
#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
    bool fixtureOnly_{};
    int fixtureSignal_{-129};
    uint8_t fixtureBssid_[6]{};
    uint32_t reportedOwner_{}, reportedRevision_{}, reportedLink_{};
#endif
    int64_t trialDeadline_{};
    void retry() {
        if (bootChoice_.controlsRetry())
            return;
        if (!desired_.empty() && !stopping_) {
            esp_timer_stop(timer_);
            if (esp_timer_start_once(timer_, uint64_t(retryMs_) * 1000) != ESP_OK)
                *network_ = NetworkState::failed;
            retryMs_ = std::min(30000u, 2 * retryMs_);
        }
    }
    bool init() {
        if (initialized_)
            return true;
        auto ok = [](esp_err_t e) { return e == ESP_OK || e == ESP_ERR_INVALID_STATE; };
        if (!ok(esp_netif_init()) || !ok(esp_event_loop_create_default()))
            return false;
        if (!netif_)
            netif_ = esp_netif_create_default_wifi_sta();
        if (!netif_)
            return false;
        if (!driver_) {
            if (esp_log_level_get("wifi") > ESP_LOG_WARN)
                esp_log_level_set("wifi", ESP_LOG_WARN);
            wifi_init_config_t config = WIFI_INIT_CONFIG_DEFAULT();
            if (esp_wifi_init(&config) != ESP_OK)
                return false;
            driver_ = true;
        }
        if (!timer_) {
            esp_timer_create_args_t timer{};
            timer.callback = [](void* p) {
                auto& s = *static_cast<Station*>(p);
                std::lock_guard guard(s.lock_);
                if (s.bootChoice_.controlsRetry())
                    return;
                if (s.setup_.probing()) {
                    if (!s.stopping_ && s.trialDeadline_ && esp_timer_get_time() >= s.trialDeadline_)
                        s.setup_.lostCandidate();
                    return;
                }
                if (s.scanWaiting_ || s.scanActive_)
                    return;
                if (s.started_ && !s.stopping_ && !s.desired_.empty() &&
                    *s.network_ != NetworkState::connected && esp_wifi_connect() != ESP_OK)
                    s.retry();
            };
            timer.arg = this;
            timer.name = "wifi-retry";
            if (esp_timer_create(&timer, &timer_) != ESP_OK)
                return false;
        }
        auto callback = [](void* p, esp_event_base_t base, int32_t id, void* data) {
            static_cast<Station*>(p)->event(base, id, data);
        };
        if (!wireless_ && esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, callback, this,
                                                              &wireless_) != ESP_OK)
            return false;
        if (!ip_ && esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, callback, this,
                                                        &ip_) != ESP_OK)
            return false;
        initialized_ =
            esp_wifi_set_storage(WIFI_STORAGE_RAM) == ESP_OK && esp_wifi_set_mode(WIFI_MODE_STA) == ESP_OK;
        return initialized_;
    }
    bool start() {
        wifi_config_t config{};
        std::memcpy(config.sta.ssid, desired_.name, std::strlen(desired_.name));
        std::memcpy(config.sta.password, desired_.password, std::strlen(desired_.password));
#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
        if (fixtureOnly_ && fixtureSignal_ >= -128 && !std::strcmp(desired_.name, fixtureName)) {
            config.sta.bssid_set = true;
            std::memcpy(config.sta.bssid, fixtureBssid_, sizeof(fixtureBssid_));
        }
#endif
        config.sta.failure_retry_cnt = bootChoice_.controlsRetry() ? 0 : 3;
        const auto error = esp_wifi_set_config(WIFI_IF_STA, &config);
        wipe(&config, sizeof(config));
        started_ = error == ESP_OK && esp_wifi_start() == ESP_OK;
        return started_;
    }
    bool beginScan() {
        wifi_scan_config_t options{};
        scanWaiting_ = false;
#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
        fixtureSignal_ = -129;
#endif
        scanActive_ = esp_wifi_scan_start(&options, false) == ESP_OK;
        return scanActive_;
    }
    bool scanStored() {
        wifi_scan_config_t scan{};
        scan.ssid = reinterpret_cast<uint8_t*>(desired_.name);
        --scansLeft_;
        bootScanning_ = esp_wifi_scan_start(&scan, false) == ESP_OK;
        return bootScanning_;
    }
    void event(esp_event_base_t base, int32_t id, void* data) {
        std::lock_guard guard(lock_);
        if (!network_)
            return;
        if (base == WIFI_EVENT && id == WIFI_EVENT_STA_STOP) {
            bootScanning_ = false;
            started_ = stopping_ = false;
            radioChanged_.notify_all();
            scanActive_ = scanCancelled_ = false;
            if ((peerRadio_ || scanWaiting_ || !desired_.empty()) && !start()) {
                *network_ = NetworkState::failed;
                setup_.lostCandidate();
            }
            return;
        }
        if (stopping_)
            return;
        if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
            awaitStart_ = false;
            if (bootChoice_.controlsRetry() && !desired_.empty() && scansLeft_) {
                if (!scanStored())
                    bootAction(bootChoice_.failed(esp_timer_get_time(), SC_BOOT_WIFI_CONNECTION_ERROR));
                return;
            }
            if (scanWaiting_) {
                if (beginScan())
                    return;
                setup_.scanFinished(false);
            }
            if (!desired_.empty()) {
                auto err = esp_wifi_connect();
                if (setup_.probing()) {
                    esp_timer_stop(timer_);
                    trialDeadline_ = esp_timer_get_time() + 20000000;
                    if (err != ESP_OK || esp_timer_start_once(timer_, 20000000) != ESP_OK)
                        setup_.lostCandidate();
                } else if (err != ESP_OK) {
                    if (bootChoice_.controlsRetry())
                        bootAction(bootChoice_.failed(esp_timer_get_time(), SC_BOOT_WIFI_CONNECTION_ERROR));
                    else
                        retry();
                }
            }
        } else if (base == WIFI_EVENT && id == WIFI_EVENT_SCAN_DONE) {
            if (bootScanning_) {
                bootScanning_ = false;
                uint16_t count = 0;
                auto ok = !static_cast<wifi_event_sta_scan_done_t*>(data)->status &&
                          esp_wifi_scan_get_ap_num(&count) == ESP_OK;
                esp_wifi_clear_ap_list();
                if (ok && count && esp_wifi_connect() == ESP_OK) {
                    bootChoice_.associating(esp_timer_get_time());
                    return;
                }
                if (ok && !count && scansLeft_ && scanStored())
                    return;
                bootAction(bootChoice_.failed(esp_timer_get_time(), ok && !count
                                                                        ? SC_BOOT_WIFI_NOT_FOUND
                                                                        : SC_BOOT_WIFI_CONNECTION_ERROR));
                return;
            }
            if (!scanActive_)
                return;
            scanActive_ = false;
            auto* done = static_cast<wifi_event_sta_scan_done_t*>(data);
            bool ok = !done->status;
            uint16_t count{};
            if (ok)
                ok = esp_wifi_scan_get_ap_num(&count) == ESP_OK;
            for (unsigned i = 0; !scanCancelled_ && ok && i < count; ++i) {
                wifi_ap_record_t r{};
                ok = esp_wifi_scan_get_ap_record(&r) == ESP_OK;
                if (ok) {
                    AccessPoint ap{};
                    std::memcpy(ap.name, r.ssid, 32);
                    ap.rssi = r.rssi;
                    ap.secured = r.authmode != WIFI_AUTH_OPEN;
#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
                    if (ap.secured && !std::strcmp(ap.name, fixtureName) && ap.rssi > fixtureSignal_) {
                        fixtureSignal_ = ap.rssi;
                        std::memcpy(fixtureBssid_, r.bssid, sizeof(fixtureBssid_));
                    }
#endif
                    setup_.found(ap);
                }
            }
            esp_wifi_clear_ap_list();
            if (!scanCancelled_)
                setup_.scanFinished(ok);
            scanCancelled_ = false;
            if (!desired_.empty() && *network_ != NetworkState::connected)
                retry();
        } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED && !desired_.empty()) {
            if (bootChoice_.controlsRetry() && (awaitStart_ || stopping_))
                return;
#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
            ESP_LOGW("netcheck", "reason=%u",
                     unsigned(static_cast<wifi_event_sta_disconnected_t*>(data)->reason));
#endif
            *network_ = NetworkState::connecting;
            if (bootChoice_.controlsRetry()) {
                const auto reason = static_cast<wifi_event_sta_disconnected_t*>(data)->reason;
                bootAction(bootChoice_.failed(esp_timer_get_time(), reason == WIFI_REASON_NO_AP_FOUND
                                                                        ? SC_BOOT_WIFI_NOT_FOUND
                                                                        : SC_BOOT_WIFI_CONNECTION_ERROR));
                return;
            }
            if (!setup_.lostCandidate())
                retry();
        } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP && !desired_.empty()) {
            if (bootChoice_.controlsRetry() && (awaitStart_ || stopping_))
                return;
            wifi_ap_record_t ap{};
            if (esp_wifi_sta_get_ap_info(&ap) != ESP_OK ||
                std::strncmp(reinterpret_cast<char*>(ap.ssid), desired_.name, 32))
                return;
            auto* info = static_cast<ip_event_got_ip_t*>(data);
            ESP_LOGI("stackchan", "Wi-Fi address " IPSTR, IP2STR(&info->ip_info.ip));
            *network_ = NetworkState::connected;
            retryMs_ = 500;
            esp_timer_stop(timer_);
            setup_.arrived();
            bootAction(bootChoice_.joined(esp_timer_get_time(), clockReady()));
        }
    }
    bool scan() override {
        if (!init() || stopping_ || scanActive_ || scanWaiting_)
            return false;
        scanCancelled_ = false;
        if (started_) {
            if (beginScan())
                return true;
            if (*network_ == NetworkState::connected || esp_wifi_stop() != ESP_OK)
                return false;
            esp_timer_stop(timer_);
            stopping_ = scanWaiting_ = true;
            return true;
        }
        scanWaiting_ = start();
        return scanWaiting_;
    }
    void stopScan() override {
        scanWaiting_ = false;
        if (scanActive_) {
            scanCancelled_ = true;
            esp_wifi_scan_stop();
        }
    }
    bool route(const Credentials& target) override {
        desired_ = target;
        retryMs_ = 500;
        trialDeadline_ = 0;
        scanWaiting_ = false;
        if (timer_)
            esp_timer_stop(timer_);
        *network_ = target.empty() ? NetworkState::skipped : NetworkState::connecting;
        if (stopping_)
            return true;
        if (started_) {
            stopping_ = esp_wifi_stop() == ESP_OK;
            return stopping_;
        }
        return target.empty() || (init() && start());
    }
    bool save(const Credentials& value) override { return Store::save(value); }

  public:
#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
    bool temporaryNetwork(const Credentials& creds) {
        std::lock_guard guard(lock_);
        return network_ && !setup_.active() && !bootChoice_.active() && route(creds);
    }
#endif
    bool peerRadio(bool acquire) {
        std::unique_lock guard(lock_);
        if (!acquire) {
            if (peerRadio_ && desired_.empty() && started_ && !stopping_ && !scanWaiting_ && !scanActive_)
                stopping_ = esp_wifi_stop() == ESP_OK;
            peerRadio_ = false;
            return true;
        }
        if (!network_ || peerRadio_ ||
            !radioChanged_.wait_for(guard, std::chrono::milliseconds(500), [&] { return !stopping_; }) ||
            !init() || (!started_ && !start())) return false;
        if (desired_.empty() && esp_wifi_set_channel(CONFIG_STACKCHAN_PEER_OFFLINE_CHANNEL, WIFI_SECOND_CHAN_NONE) != ESP_OK) {
            if (!scanActive_ && !scanWaiting_) stopping_ = esp_wifi_stop() == ESP_OK;
            return false;
        }
        peerRadio_ = true;
        return true;
    }
    bool readPreference(bool password, std::string& out) {
        std::lock_guard guard(lock_);
        return Store::readPreference(password, out);
    }
    bool savePreferences(const char* ssid, const char* password) {
        std::lock_guard guard(lock_);
        Credentials value{};
        bool saved = Store::load(value) == ESP_OK;
        if (saved && ssid)
            saved = std::strlen(ssid) < sizeof(value.name);
        if (saved && password)
            saved = std::strlen(password) < sizeof(value.password);
        if (saved) {
            if (ssid)
                std::strcpy(value.name, ssid);
            if (password)
                std::strcpy(value.password, password);
            saved = Store::save(value);
            if (saved)
                setup_.boot(value);
        }
        wipe(&value, sizeof(value));
        return saved;
    }
    esp_err_t boot(std::atomic<NetworkState>& network) {
        std::lock_guard guard(lock_);
        network_ = &network;
        Credentials saved{};
        auto err = Store::load(saved);
        if (err == ESP_OK) {
#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
            ESP_LOGI("netcheck", "configured=%u", unsigned(!saved.empty()));
#endif
            setup_.boot(saved);
            if (!route(saved))
                err = ESP_FAIL;
        }
        wipe(&saved, sizeof(saved));
        return err;
    }
    int32_t call(uint32_t op, uint8_t* data, unsigned size, const char* password, size_t length) {
        std::lock_guard guard(lock_);
        if (!network_)
            return SC_UNAVAILABLE;
        uint32_t id{};
        if (size < sizeof(id))
            return SC_INVALID;
        std::memcpy(&id, data, sizeof(id));
        if (op >= SC_BOOT_WIFI_OPEN && op <= SC_BOOT_WIFI_CLOSE) {
            if (op == SC_BOOT_WIFI_OPEN && size == sizeof(id)) {
                if (setup_.active() || bootChoice_.active())
                    return SC_BUSY;
                Credentials saved{};
                auto err = Store::load(saved);
                if (err == ESP_OK) {
                    if (saved.empty() && !desired_.empty())
                        route({});
                    else if (*network_ == NetworkState::connected &&
                             (std::strcmp(saved.name, desired_.name) ||
                              std::strcmp(saved.password, desired_.password)))
                        *network_ = NetworkState::connecting;
                    id = bootChoice_.open(!saved.empty());
                }
                wipe(&saved, sizeof(saved));
                if (err != ESP_OK)
                    return SC_IO;
                std::memcpy(data, &id, sizeof(id));
                return SC_OK;
            }
            if (!bootChoice_.owns(id))
                return SC_INVALID;
            if (op == SC_BOOT_WIFI_READ && size == sizeof(sc_boot_wifi_status)) {
                bootAction(bootChoice_.poll(esp_timer_get_time(), clockReady()));
                auto report = bootChoice_.snapshot();
                report.observed_ms = uint32_t(esp_timer_get_time() / 1000);
                if (report.state == SC_BOOT_WIFI_CHOICE && report.reason == SC_BOOT_WIFI_CLOCK_ERROR)
                    std::snprintf(report.server, sizeof(report.server), "%s",
                                  CONFIG_STACKCHAN_BOOT_SNTP_SERVER);
                std::memcpy(data, &report, sizeof(report));
                return SC_OK;
            }
            if (size != sizeof(id))
                return SC_INVALID;
            if (op == SC_BOOT_WIFI_CLOSE) {
                releaseBoot();
                return SC_OK;
            }
            return (op == SC_BOOT_WIFI_RETRY || op == SC_BOOT_WIFI_OFFLINE) &&
                           bootChoice_.choose(op == SC_BOOT_WIFI_RETRY)
                       ? SC_OK
                       : SC_INVALID;
        }
        if (op == SC_WIFI_OPEN && size == sizeof(id)) {
            if (bootChoice_.active())
                return SC_BUSY;
            id = setup_.open();
            std::memcpy(data, &id, sizeof(id));
            return id ? SC_OK : SC_BUSY;
        }
        if (!setup_.owns(id))
            return SC_INVALID;
        if (op == SC_WIFI_READ && size == sizeof(sc_wifi_status)) {
            sc_wifi_status r{};
            r.handle = id;
            setup_.read(r);
#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
            if (reportedOwner_ != id || reportedRevision_ != r.revision || reportedLink_ != r.connected) {
                ESP_LOGI("ui-wifi", "state=%u count=%u online=%u", (unsigned)r.state, (unsigned)r.count,
                         (unsigned)r.connected);
                reportedOwner_ = id;
                reportedRevision_ = r.revision;
                reportedLink_ = r.connected;
            }
#endif
            std::memcpy(data, &r, size);
            return SC_OK;
        }
        if (op == SC_WIFI_ROW && size == sizeof(sc_wifi_row)) {
            sc_wifi_row r;
            std::memcpy(&r, data, size);
            if (!setup_.row(r))
                return SC_INVALID;
            std::memcpy(data, &r, size);
            return SC_OK;
        }
        if (op == SC_WIFI_CONNECT && size == sizeof(sc_wifi_connect)) {
            sc_wifi_connect r;
            std::memcpy(&r, data, size);
#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
            if (fixtureOnly_) {
                sc_wifi_row row{};
                row.handle = id;
                row.revision = r.revision;
                row.index = r.index;
                if (fixtureSignal_ < -128 || !setup_.row(row) || std::strcmp(row.name, fixtureName) ||
                    !row.secured)
                    return SC_INVALID;
            }
#endif
            return setup_.connect(r, password, length) ? SC_OK : SC_INVALID;
        }
        if (size != sizeof(id))
            return SC_INVALID;
        switch (op) {
        case SC_WIFI_SCAN:
            return setup_.scan(id) ? SC_OK : SC_BUSY;
        case SC_WIFI_CANCEL:
            return setup_.cancel(id) ? SC_OK : SC_INVALID;
        case SC_WIFI_OFFLINE:
            return setup_.offline(id) ? SC_OK : SC_IO;
        case SC_WIFI_CLOSE:
            return setup_.close(id) ? SC_OK : SC_INVALID;
        default:
            return SC_INVALID;
        }
    }
#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
    void fixture(bool enabled) {
        std::lock_guard guard(lock_);
        fixtureOnly_ = enabled;
        sc_wifi_status s{};
        s.handle = reportedOwner_;
        int index = -1;
        if (setup_.read(s)) {
            for (unsigned i = 0; i < s.count; ++i) {
                sc_wifi_row row{};
                row.handle = s.handle;
                row.revision = s.revision;
                row.index = i;
                if (setup_.row(row) && row.secured && !std::strcmp(row.name, fixtureName)) {
                    index = int(i);
                    break;
                }
            }
        }
        uint8_t address[6]{};
        if (esp_read_mac(address, ESP_MAC_WIFI_STA) != ESP_OK)
            return;
        ESP_LOGI("ui-wifi-fixture", "guard=%d row=%d ap=%08lx client=%08lx", enabled, index,
                 (unsigned long)esp_rom_crc32_le(0x71a9c3, fixtureBssid_, sizeof(fixtureBssid_)),
                 (unsigned long)esp_rom_crc32_le(0x71a9c3, address, sizeof(address)));
    }
#endif
    void release() {
        std::lock_guard guard(lock_);
        setup_.closeOwner();
        releaseBoot();
    }
};
Station station;
} // namespace
bool stackchan_peer_radio(bool acquire) { return station.peerRadio(acquire); }
bool stackchan_wifi_read_preference(bool password, std::string& out) {
    return station.readPreference(password, out);
}
bool stackchan_wifi_save_preferences(const char* ssid, const char* password) {
    return station.savePreferences(ssid, password);
}
esp_err_t stackchan_start_network(std::atomic<stackchan::NetworkState>& network) {
    return station.boot(network);
}
int32_t stackchan_wifi_call(uint32_t op, uint8_t* data, uint32_t size, const char* password, size_t length) {
    return station.call(op, data, size, password, length);
}
void stackchan_wifi_close() {
    station.release();
}

#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
void stackchan_wifi_fixture(bool enabled) {
    station.fixture(enabled);
}
#endif

#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
bool testNetwork(const char* name, const char* password) {
    stackchan::wifi::Credentials creds{};
    if (!*name || strlen(name) > 32 || strlen(password) < 8 || strlen(password) > 63)
        return false;
    strcpy(creds.name, name);
    strcpy(creds.password, password);
    bool ok = station.temporaryNetwork(creds);
    stackchan::wifi::wipe(&creds, sizeof(creds));
    return ok;
}
#endif
