#include "../sdk/include/stackchan/mod_abi.h"
#include "../sdk/include/stackchan/preference_abi.h"
#include "../sdk/include/stackchan/timezone.hpp"
#include "stackchan_clock_zone.hpp"
#include <atomic>
#include <cstring>
#include <nvs.h>

namespace {
std::atomic<int> clockOffset{stackchan::timezone::cities[stackchan::timezone::tokyo].minutes};
struct Namespace {
    nvs_handle_t handle{};
    ~Namespace() { if (handle) nvs_close(handle); }
};

sc_status status(esp_err_t err) {
    if (err == ESP_OK) return SC_OK;
    if (err == ESP_ERR_NVS_INVALID_LENGTH || err == ESP_ERR_NVS_NOT_ENOUGH_SPACE ||
        err == ESP_ERR_NVS_VALUE_TOO_LONG) return SC_LIMIT;
    return SC_IO;
}

bool nameValid(const char (&name)[16]) {
    return name[0] && std::memchr(name, 0, sizeof(name));
}

esp_err_t getValue(nvs_handle_t handle, sc_preference &p, uint8_t *data, size_t capacity) {
    nvs_type_t type{};
    auto err = nvs_find_key(handle, p.key, &type);
    p.kind = SC_PREF_MISSING;
    p.length = 0;
    p.number = 0;
    if (err == ESP_ERR_NVS_NOT_FOUND) return ESP_OK;
    if (err != ESP_OK) return err;
    size_t length = capacity;
    switch (type) {
    case NVS_TYPE_U8: {
        uint8_t value{};
        p.kind = SC_PREF_BOOL;
        err = nvs_get_u8(handle, p.key, &value);
        p.number = value != 0;
        return err;
    }
    case NVS_TYPE_I32:
        p.kind = SC_PREF_INT;
        return nvs_get_i32(handle, p.key, &p.number);
    case NVS_TYPE_STR:
        p.kind = SC_PREF_TEXT;
        err = nvs_get_str(handle, p.key, reinterpret_cast<char*>(data), &length);
        if (err == ESP_OK) p.length = length - 1;
        return err;
    case NVS_TYPE_BLOB:
        p.kind = SC_PREF_BYTES;
        err = nvs_get_blob(handle, p.key, data, &length);
        if (err == ESP_OK) p.length = length;
        return err;
    default:
        return ESP_ERR_NVS_TYPE_MISMATCH;
    }
}

esp_err_t listKeys(nvs_handle_t handle, sc_preference &p, uint8_t *data, size_t capacity) {
    nvs_iterator_t it{};
    auto err = nvs_entry_find_in_handle(handle, NVS_TYPE_ANY, &it);
    p.length = 0;
    while (err == ESP_OK) {
        nvs_entry_info_t info{};
        err = nvs_entry_info(it, &info);
        if (err != ESP_OK) break;
        auto bytes = std::strlen(info.key) + 1;
        if (bytes > capacity - p.length) {
            err = ESP_ERR_NVS_INVALID_LENGTH;
            break;
        }
        std::memcpy(data + p.length, info.key, bytes);
        p.length += bytes;
        err = nvs_entry_next(&it);
    }
    nvs_release_iterator(it);
    return err == ESP_ERR_NVS_NOT_FOUND ? ESP_OK : err;
}
}

void stackchan_load_clock_zone() {
    Namespace space;
    char id[24]{};
    size_t size = sizeof(id);
    unsigned city = stackchan::timezone::tokyo;
    if (nvs_open("time", NVS_READONLY, &space.handle) == ESP_OK &&
        nvs_get_str(space.handle, "timezone", id, &size) == ESP_OK && size > 0)
        city = stackchan::timezone::index(id, size - 1);
    clockOffset.store(stackchan::timezone::cities[city].minutes);
}
int stackchan_clock_offset() {
    return clockOffset.load();
}

int32_t stackchan_preference_call(uint32_t op, uint8_t *data, uint32_t size) {
    if (size < sizeof(sc_preference)) return SC_INVALID;
    sc_preference p{};
    std::memcpy(&p, data, sizeof(p));
    auto *payload = data + sizeof(p);
    const auto capacity = size - sizeof(p);
    if (!nameValid(p.domain) || (op != SC_PREF_KEYS && !nameValid(p.key))) return SC_INVALID;
    Namespace space;
    auto err = nvs_open(p.domain, op == SC_PREF_SET ? NVS_READWRITE : NVS_READONLY, &space.handle);
    if (err == ESP_ERR_NVS_NOT_FOUND && op != SC_PREF_SET) {
        p.length = 0;
        p.number = 0;
        p.kind = SC_PREF_MISSING;
        std::memcpy(data, &p, sizeof(p));
        return SC_OK;
    }
    if (err != ESP_OK) return status(err);
    if (op == SC_PREF_GET || op == SC_PREF_KEYS) {
        err = op == SC_PREF_GET ? getValue(space.handle, p, payload, capacity)
                                : listKeys(space.handle, p, payload, capacity);
        if (err == ESP_OK) std::memcpy(data, &p, sizeof(p));
        return status(err);
    }
    if (op == SC_PREF_DELETE) {
        nvs_close(space.handle);
        space.handle = 0;
        err = nvs_open(p.domain, NVS_READWRITE, &space.handle);
        if (err != ESP_OK) return status(err);
        err = nvs_erase_key(space.handle, p.key);
        if (err == ESP_ERR_NVS_NOT_FOUND) return SC_OK;
    } else if (op == SC_PREF_SET && p.length <= capacity) {
        switch (p.kind) {
        case SC_PREF_BOOL:
            if (p.number != 0 && p.number != 1) return SC_INVALID;
            err = nvs_set_u8(space.handle, p.key, p.number);
            break;
        case SC_PREF_INT:
            err = nvs_set_i32(space.handle, p.key, p.number);
            break;
        case SC_PREF_TEXT:
            if (p.length == capacity || payload[p.length] || std::memchr(payload, 0, p.length))
                return SC_INVALID;
            err = nvs_set_str(space.handle, p.key, reinterpret_cast<const char*>(payload));
            break;
        case SC_PREF_BYTES:
            err = nvs_set_blob(space.handle, p.key, payload, p.length);
            break;
        default: return SC_INVALID;
        }
    } else {
        return SC_INVALID;
    }
    if (err == ESP_OK)
        err = nvs_commit(space.handle);
    if (err == ESP_OK && !std::strcmp(p.domain, "time") && !std::strcmp(p.key, "timezone")) {
        const auto city = op == SC_PREF_SET && p.kind == SC_PREF_TEXT
                              ? stackchan::timezone::index(reinterpret_cast<const char*>(payload), p.length)
                              : stackchan::timezone::tokyo;
        clockOffset.store(stackchan::timezone::cities[city].minutes);
    }
    return status(err);
}
