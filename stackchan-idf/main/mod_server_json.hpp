#pragma once
#include "../sdk/include/stackchan/json_view.hpp"
#include "../sdk/include/stackchan/server_abi.h"
#include <cstring>

inline int32_t modServerJson(uint8_t* data, uint32_t size) {
    sc_json_selector selector{};
    if (size < sizeof(selector) || size - sizeof(selector) > SC_SERVER_BODY_LIMIT)
        return SC_INVALID;
    std::memcpy(&selector, data, sizeof(selector));
    const auto* input = reinterpret_cast<const char*>(data + sizeof(selector));
    auto value = stackchan::JsonView::parse(input, size - sizeof(selector));
    if (selector.mode == SC_JSON_FIELD) {
        if (!std::memchr(selector.key, 0, sizeof(selector.key)))
            return SC_INVALID;
        value = value.field(selector.key);
    } else if (selector.mode == SC_JSON_ELEMENT) {
        value = value.at(selector.index);
    } else if (selector.mode != SC_JSON_ROOT)
        return SC_INVALID;
    selector.offset = value.valid() ? uint32_t(value.data() - input) : 0;
    selector.length = uint32_t(value.size());
    std::memcpy(data, &selector, sizeof(selector));
    return SC_OK;
}
