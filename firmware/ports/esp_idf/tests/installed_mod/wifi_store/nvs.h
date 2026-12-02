#pragma once
#include <cstdint>
#include <cstring>
#include <map>
#include <string>
#include <vector>
using esp_err_t = int;
using nvs_handle_t = unsigned;
enum : uint8_t { ESP_OK, ESP_ERR_NVS_NOT_FOUND, ESP_ERR_INVALID_STATE, NVS_READONLY, NVS_READWRITE };
namespace fixture {
using Bytes = std::vector<unsigned char>;
using Keys = std::map<std::string, Bytes>;
inline std::map<std::string, Keys> committed;
struct View {
    std::string ns;
    Keys data;
};
inline std::map<unsigned, View> open;
inline unsigned serial{};
inline std::string failCommit;
} // namespace fixture
inline int nvs_open(const char* ns, int mode, unsigned* handle) {
    if (mode == NVS_READONLY && !fixture::committed.count(ns))
        return ESP_ERR_NVS_NOT_FOUND;
    *handle = ++fixture::serial;
    fixture::open[*handle] = {ns, fixture::committed[ns]};
    return ESP_OK;
}
inline int nvs_commit(unsigned h) {
    auto& v = fixture::open.at(h);
    if (v.ns == fixture::failCommit) {
        fixture::failCommit.clear();
        return ESP_ERR_INVALID_STATE;
    }
    fixture::committed[v.ns] = v.data;
    return ESP_OK;
}
inline void nvs_close(unsigned h) {
    fixture::open.erase(h);
}
inline int nvs_set_blob(unsigned h, const char* key, const void* data, size_t n) {
    auto bytes = static_cast<const unsigned char*>(data);
    fixture::open.at(h).data[key] = {bytes, bytes + n};
    return ESP_OK;
}
inline int nvs_get_blob(unsigned h, const char* key, void* data, size_t* n) {
    auto& kv = fixture::open.at(h).data;
    if (!kv.count(key))
        return ESP_ERR_NVS_NOT_FOUND;
    auto& b = kv.at(key);
    if (*n < b.size())
        return ESP_ERR_INVALID_STATE;
    std::memcpy(data, b.data(), b.size());
    *n = b.size();
    return ESP_OK;
}
inline int nvs_set_str(unsigned h, const char* key, const char* s) {
    return nvs_set_blob(h, key, s, std::strlen(s) + 1);
}
inline int nvs_get_str(unsigned h, const char* key, char* s, size_t* n) {
    return nvs_get_blob(h, key, s, n);
}
inline int nvs_set_u8(unsigned h, const char* key, uint8_t x) {
    return nvs_set_blob(h, key, &x, 1);
}
inline int nvs_get_u8(unsigned h, const char* key, uint8_t* x) {
    size_t n = 1;
    return nvs_get_blob(h, key, x, &n);
}
inline int nvs_erase_key(unsigned h, const char* key) {
    return fixture::open.at(h).data.erase(key) ? ESP_OK : ESP_ERR_NVS_NOT_FOUND;
}
