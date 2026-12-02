#pragma once
#include "wifi_setup_session.hpp"
#include <nvs.h>
#include <string>
namespace stackchan::wifi {
class Store {
    struct Space {
        nvs_handle_t h{};
        ~Space() {
            if (h)
                nvs_close(h);
        }
    };
    static esp_err_t record(nvs_handle_t h, const char* key, const char* value) {
        auto err = value[0] ? nvs_set_str(h, key, value) : nvs_erase_key(h, key);
        return err == ESP_ERR_NVS_NOT_FOUND ? ESP_OK : err;
    }
    static esp_err_t mirror(const char* ns, const char* name, const char* pass, const Credentials& value,
                            bool primary) {
        Space s;
        auto err = nvs_open(ns, NVS_READWRITE, &s.h);
        if (err == ESP_OK)
            err = record(s.h, name, value.name);
        if (err == ESP_OK)
            err = record(s.h, pass, value.password);
        if (err == ESP_OK && primary)
            err = nvs_set_u8(s.h, "wifi_off", value.empty());
        if (err == ESP_OK)
            err = nvs_commit(s.h);
        return err;
    }
    static bool finish(const Credentials& value) {
        if (mirror("wifi", "ssid", "password", value, false) != ESP_OK ||
            mirror("stackchan_cfg", "wifi_ssid", "wifi_pass", value, true) != ESP_OK)
            return false;
        Space s;
        return nvs_open("stackchan_cfg", NVS_READWRITE, &s.h) == ESP_OK &&
               nvs_erase_key(s.h, "wifi_tx") == ESP_OK && nvs_commit(s.h) == ESP_OK;
    }
    static esp_err_t read(const char* ns, const char* key, const char* password, Credentials& value,
                          bool& offline) {
        Space s;
        auto err = nvs_open(ns, NVS_READONLY, &s.h);
        if (err == ESP_ERR_NVS_NOT_FOUND)
            return ESP_OK;
        if (err != ESP_OK)
            return err;
        size_t n = sizeof(value.name);
        err = nvs_get_str(s.h, key, value.name, &n);
        if (err == ESP_ERR_NVS_NOT_FOUND)
            err = ESP_OK;
        if (err == ESP_OK && !value.empty()) {
            n = sizeof(value.password);
            err = nvs_get_str(s.h, password, value.password, &n);
            if (err == ESP_ERR_NVS_NOT_FOUND)
                err = ESP_OK;
        } else if (err == ESP_OK && !std::strcmp(ns, "stackchan_cfg")) {
            uint8_t flag{};
            offline = nvs_get_u8(s.h, "wifi_off", &flag) == ESP_OK && flag;
        }
        return err;
    }

  public:
    static esp_err_t load(Credentials& value) {
        Space s;
        auto err = nvs_open("stackchan_cfg", NVS_READONLY, &s.h);
        if (err == ESP_OK) {
            size_t n = sizeof(value);
            err = nvs_get_blob(s.h, "wifi_tx", &value, &n);
            if (err == ESP_OK) {
                if (n != sizeof(value) || value.name[32] || value.password[64])
                    return ESP_ERR_INVALID_STATE;
                finish(value);
                return ESP_OK;
            }
        }
        if (err != ESP_ERR_NVS_NOT_FOUND)
            return err;
        bool offline = false;
        err = read("stackchan_cfg", "wifi_ssid", "wifi_pass", value, offline);
        if (err == ESP_OK && value.empty() && !offline)
            err = read("wifi", "ssid", "password", value, offline);
        if (err == ESP_OK && value.empty() && !offline) {
            static_assert(sizeof(CONFIG_STACKCHAN_WIFI_SSID) <= sizeof(value.name));
            std::strcpy(value.name, CONFIG_STACKCHAN_WIFI_SSID);
#ifdef CONFIG_STACKCHAN_WIFI_PASSWORD
            static_assert(sizeof(CONFIG_STACKCHAN_WIFI_PASSWORD) <= sizeof(value.password));
            std::strcpy(value.password, CONFIG_STACKCHAN_WIFI_PASSWORD);
#endif
        }
        return err;
    }
    static bool readPreference(bool password, std::string& out) {
        Credentials value{};
        if (load(value) == ESP_OK && !value.empty())
            out = password ? value.password : value.name;
        else
            out.clear();
        wipe(&value, sizeof(value));
        return !out.empty();
    }
    static bool save(const Credentials& value) {
        Space s;
        if (nvs_open("stackchan_cfg", NVS_READWRITE, &s.h) != ESP_OK ||
            nvs_set_blob(s.h, "wifi_tx", &value, sizeof(value)) != ESP_OK || nvs_commit(s.h) != ESP_OK)
            return false;
        finish(value);
        return true;
    }
};
} // namespace stackchan::wifi
