#define CONFIG_STACKCHAN_WIFI_SSID "build-default"
#include "wifi_credentials.hpp"
#include <cassert>
using namespace stackchan::wifi;
int main() {
    auto read = []() {
        Credentials out{};
        assert(Store::load(out) == ESP_OK);
        return out;
    };
    assert(!std::strcmp(read().name, "build-default"));
    std::string published;
    assert(Store::readPreference(false, published) && published == "build-default");
    unsigned h{};
    nvs_open("wifi", NVS_READWRITE, &h);
    nvs_set_str(h, "ssid", "legacy-open");
    nvs_commit(h);
    nvs_close(h);
    assert(!std::strcmp(read().name, "legacy-open") && !read().password[0]);
    assert(Store::readPreference(false, published) && published == "legacy-open");
    assert(!Store::readPreference(true, published) && published.empty());
    Credentials updated{"fixture", "fixture-pass"};
    fixture::failCommit = "wifi";
    assert(Store::save(updated));
    assert(fixture::committed["stackchan_cfg"].count("wifi_tx"));
    assert(Store::readPreference(true, published) && published == updated.password);
    assert(!std::strcmp(read().name, updated.name) && !std::strcmp(read().password, updated.password));
    assert(!fixture::committed["stackchan_cfg"].count("wifi_tx"));
    auto old = fixture::committed;
    fixture::failCommit = "stackchan_cfg";
    assert(!Store::save({}));
    assert(old == fixture::committed);
    assert(Store::save({}) && read().empty());
    assert(!Store::readPreference(false, published) && published.empty());
    for (auto key : {"ssid", "password"})
        assert(!fixture::committed["wifi"].count(key));
    for (auto key : {"wifi_ssid", "wifi_pass", "wifi_tx"})
        assert(!fixture::committed["stackchan_cfg"].count(key));
    nvs_open("stackchan_cfg", NVS_READWRITE, &h);
    nvs_set_str(h, "wifi_ssid", "replacement");
    nvs_commit(h);
    nvs_close(h);
    assert(!std::strcmp(read().name, "replacement"));
    assert(Store::readPreference(false, published) && published == "replacement");
}
