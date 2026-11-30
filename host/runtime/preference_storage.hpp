#pragma once
#include "../../stackchan-idf/sdk/include/stackchan/mod_abi.h"
#include "../../stackchan-idf/sdk/include/stackchan/preference_abi.h"
#include "../../stackchan-idf/sdk/include/stackchan/volume.hpp"
#include "json_string.hpp"
#include "preference_receiver.hpp"

namespace stackchan::preferences {
template <size_t Capacity> class Storage {
    struct {
        sc_preference header{};
        char payload[Capacity]{};
    } record_;

    void select(const Key& key) {
        record_.header = {};
        std::string_view property(key.property);
        const auto split = property.find('.');
        property.substr(0, split).copy(record_.header.domain, sizeof(record_.header.domain) - 1);
        property.substr(split + 1).copy(record_.header.key, sizeof(record_.header.key) - 1);
    }

  public:
    template <class Call> int32_t get(const Key& key, Call call, std::string& jsonValue) {
        select(key);
        jsonValue.clear();
        auto& header = record_.header;
        const auto result = call(SC_PREF_GET, reinterpret_cast<uint8_t*>(&record_), sizeof(header) + Capacity);
        if (result != SC_OK)
            return result;
        if (header.kind == SC_PREF_MISSING)
            return SC_UNAVAILABLE;
        if (header.kind == SC_PREF_INT) {
            jsonValue = std::to_string(header.number);
            return SC_OK;
        }
        if (header.kind != SC_PREF_TEXT || header.length >= Capacity || record_.payload[header.length])
            return SC_INVALID;
        json::quote(jsonValue, {record_.payload, header.length});
        return SC_OK;
    }

    template <class Call> int32_t set(const Key& key, JsonView value, Call call) {
        select(key);
        if (!value.valid())
            return SC_INVALID;
        const std::string_view token(value.data(), value.size());
        std::string decoded;
        std::string_view text = token;
        if (token.front() == '"') {
            if (!json::decode(token, decoded) || decoded.find('\0') != std::string::npos)
                return SC_INVALID;
            text = decoded;
        } else if (!key.numeric) {
            return SC_INVALID;
        }
        auto& header = record_.header;
        char formatted[5]{};
        int integer{};
        if (std::string_view(key.property) == "tts.volume") {
            const int percent = volume::percent(text.data(), text.size(), -1);
            if (percent < 0)
                return SC_INVALID;
            text = {formatted, volume::format(percent, formatted)};
        } else if (token.front() != '"' && value.integer(integer)) {
            header.kind = SC_PREF_INT;
            header.number = integer;
            return call(SC_PREF_SET, reinterpret_cast<uint8_t*>(&record_), sizeof(header));
        }
        if (text.size() >= Capacity)
            return SC_LIMIT;
        header.kind = SC_PREF_TEXT;
        header.length = text.size();
        std::memcpy(record_.payload, text.data(), text.size());
        record_.payload[text.size()] = 0;
        return call(SC_PREF_SET, reinterpret_cast<uint8_t*>(&record_), sizeof(header) + text.size() + 1);
    }
};
} // namespace stackchan::preferences
