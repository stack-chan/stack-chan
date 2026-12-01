#include "stackchan_preference_ble.hpp"
#include "../../../stackchan-idf/sdk/include/stackchan/preference_ble_abi.h"
#include "../../runtime/setup_preferences.hpp"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "sdkconfig.h"
#include "stackchan_nus.hpp"
#include <memory>
#include <mutex>
#include <new>

int32_t stackchan_preference_call(uint32_t, uint8_t*, uint32_t);
bool stackchan_wifi_save_preferences(const char*, const char*);
bool stackchan_wifi_read_preference(bool password, std::string& value);

namespace stackchan::ble {
namespace {
uint64_t now() {
    return esp_timer_get_time() / 1000;
}
constexpr unsigned count = sizeof(preferences::keys) / sizeof(preferences::keys[0]);
bool m5Base{};

class Settings final : public Listener {
    std::mutex mutex_;
    preferences::Receiver<4096> receiver_;
    preferences::Storage<4096> storage_;
    std::string pending_;
    uint32_t connection_{}, notifications_{};
    bool subscribed_{};

    bool receive(const uint8_t* bytes, uint16_t length) override {
        std::lock_guard guard(mutex_);
        if (!pending_.empty())
            return false;
        return receiver_.receive(connection_, now(), {reinterpret_cast<const char*>(bytes), length},
                                 [&](JsonView message) { pending_.assign(message.data(), message.size()); });
    }
    void state(bool connected, bool subscribed, uint32_t epoch) override {
        std::lock_guard guard(mutex_);
        connection_ = connected ? epoch : 0;
        receiver_.connect(connection_);
        pending_.clear();
        subscribed_ = subscribed;
        notifications_ = subscribed ? (uint32_t{1} << count) - 1 : 0;
    }
    static bool locked(std::string_view prop) {
        return preferences::readOnly(prop, CONFIG_STACKCHAN_SERVO_DRIVER);
    }
    void publish(unsigned index) {
        const auto& key = preferences::keys[index];
        std::string value;
        auto read = [&](const preferences::Key& selected, std::string& result) {
            return storage_.get(selected, stackchan_preference_call, result);
        };
        if (!preferences::effectiveValue(key, CONFIG_STACKCHAN_SERVO_DRIVER, m5Base, read,
                                         stackchan_wifi_read_preference, value))
            return;
        std::string message = "{\"prop\":";
        json::quote(message, key.property);
        message += ",\"value\":";
        message += value;
        message += locked(key.property) ? ",\"readOnly\":true}" : "}";
        const std::string_view prop = key.property;
        const bool secret = prop == "wifi.password" || prop == "ai.token" || prop == "mcp.token" || prop == "tts.token";
        notifyNus(connection_, reinterpret_cast<const uint8_t*>(message.data()), message.size(), secret);
    }

  public:
    static void* operator new(size_t size, const std::nothrow_t&) noexcept {
        return heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    }
    static void operator delete(void* ptr) noexcept { heap_caps_free(ptr); }
    Settings() { receiver_.open(now()); }
    sc_pref_ble_status poll() {
        std::lock_guard guard(mutex_);
        sc_pref_ble_status status{connection_ != 0, 0};
        if (!pending_.empty()) {
            std::string ssid, password;
            uint32_t wifiKeys{};
            preferences::changes(JsonView::parse(pending_.data(), pending_.size()), [&](const auto& key, JsonView value) {
                if (!receiver_.writable(connection_, now()))
                    return false;
                const std::string_view prop = key.property;
                if (prop == "wifi.ssid" || prop == "wifi.password") {
                    auto& field = prop == "wifi.ssid" ? ssid : password;
                    if (json::decode({value.data(), value.size()}, field) && field.find('\0') == std::string::npos)
                        wifiKeys |= uint32_t{1} << (&key - preferences::keys);
                    return true;
                }
                if (!locked(prop)) {
                    if (storage_.set(key, value, stackchan_preference_call) != SC_OK)
                        return true;
                    if (prop == "ui.language")
                        status.changes |= SC_PREF_LANGUAGE_CHANGED;
                    if (prop == "tts.volume")
                        status.changes |= SC_PREF_VOLUME_CHANGED;
                    if (prop == "time.timezone")
                        status.changes |= SC_PREF_TIMEZONE_CHANGED;
                }
                if (subscribed_)
                    notifications_ |= uint32_t{1} << (&key - preferences::keys);
                return true;
            });
            if (wifiKeys && receiver_.writable(connection_, now()) &&
                stackchan_wifi_save_preferences(wifiKeys & 1 ? ssid.c_str() : nullptr, wifiKeys & 2 ? password.c_str() : nullptr) &&
                subscribed_)
                notifications_ |= wifiKeys;
            pending_.clear();
        }
        if (notifications_) {
            unsigned index = __builtin_ctz(notifications_);
            notifications_ &= notifications_ - 1;
            publish(index);
        }
        return status;
    }
};
std::unique_ptr<Settings> service;
} // namespace

void setPreferenceBoard(bool base) {
    m5Base = base;
}
void closePreferences() {
    if (service) {
        closeNus(*service);
        service.reset();
    }
}
int32_t preferenceCall(uint32_t op, uint8_t* data, uint32_t size) {
    if (op == SC_PREF_BLE_OPEN && !size) {
        if (service)
            return SC_BUSY;
        auto next = std::unique_ptr<Settings>(new (std::nothrow) Settings);
        if (!next || !openNus(*next))
            return SC_UNAVAILABLE;
        service = std::move(next);
        return SC_OK;
    }
    if (op == SC_PREF_BLE_CLOSE && !size) {
        closePreferences();
        return SC_OK;
    }
    if (op != SC_PREF_BLE_POLL || size != sizeof(sc_pref_ble_status))
        return SC_INVALID;
    if (!service)
        return SC_UNAVAILABLE;
    auto status = service->poll();
    std::memcpy(data, &status, sizeof(status));
    return SC_OK;
}
} // namespace stackchan::ble
