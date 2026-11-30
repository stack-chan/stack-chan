#pragma once
#include "../../stackchan-idf/sdk/include/stackchan/json_view.hpp"
#include <cstdint>
#include <cstring>
#include <string_view>

namespace stackchan::preferences {
struct Key {
    const char* property;
    bool numeric;
};
inline constexpr Key keys[]{
    {"wifi.ssid", false},       {"wifi.password", false}, {"ui.type", false},       {"ui.language", false},
    {"driver.type", false},     {"driver.baudrate", true}, {"driver.offsetPan", true}, {"driver.offsetTilt", true},
    {"tts.type", false},        {"tts.host", false},      {"tts.port", true},       {"tts.token", false},
    {"tts.volume", true},       {"tts.voice", false},     {"tts.speed", true},      {"ai.token", false},
    {"ai.context", false},      {"mcp.token", false},     {"time.timezone", false},
};

template <class Apply> void changes(JsonView document, Apply apply) {
    const auto batch = document.field("_batch");
    const bool grouped = batch.valid() && !batch.equals("null");
    uint32_t seen{};
    static_assert(sizeof(keys) / sizeof(keys[0]) <= 32);
    auto property = [&](JsonView name, JsonView value) {
        if (value.valid()) {
            for (const auto& key : keys) {
                if (!name.identifierEquals(key.property))
                    continue;
                if (grouped) {
                    const auto bit = uint32_t{1} << (&key - keys);
                    if (seen & bit)
                        break;
                    seen |= bit;
                    value = batch.field(key.property);
                }
                float number{};
                if (*value.data() == '"' || (key.numeric && value.number(number)))
                    return apply(key, value);
                break;
            }
        }
        return true;
    };
    if (grouped)
        batch.members(property);
    else
        property(document.field("prop"), document.field("value"));
}

template <size_t Capacity> class Receiver {
    static constexpr uint64_t windowMs = 300000, fragmentMs = 3000;
    uint64_t openedAt_{}, fragmentAt_{};
    uint32_t connection_{};
    size_t size_{};
    bool open_{}, overflow_{};
    char bytes_[Capacity]{};

    void clearFragment() {
        std::memset(bytes_, 0, size_);
        size_ = 0;
        overflow_ = false;
    }

  public:
    void open(uint64_t now) {
        close();
        openedAt_ = now;
        open_ = true;
    }
    void close() {
        open_ = false;
        connect(0);
    }
    void connect(uint32_t connection) {
        clearFragment();
        connection_ = connection;
    }
    bool writable(uint32_t connection, uint64_t now) const {
        return open_ && connection && connection == connection_ && now >= openedAt_ &&
               now - openedAt_ < windowMs;
    }
    template <class Deliver>
    bool receive(uint32_t connection, uint64_t now, std::string_view fragment, Deliver deliver) {
        if (!writable(connection, now))
            return false;
        if ((size_ || overflow_) && (now < fragmentAt_ || now - fragmentAt_ >= fragmentMs))
            clearFragment();
        if (overflow_)
            return false;
        if (!size_)
            fragmentAt_ = now;
        if (fragment.size() > Capacity - size_) {
            clearFragment();
            overflow_ = true;
            return false;
        }
        if (fragment.empty())
            return true;
        std::memcpy(bytes_ + size_, fragment.data(), fragment.size());
        size_ += fragment.size();
        auto document = JsonView::parse(bytes_, size_);
        if (document.valid()) {
            if (*document.data() == '{')
                deliver(document);
            clearFragment();
        }
        return true;
    }
};
} // namespace stackchan::preferences
