#pragma once
#include "stackchan/live_abi.h"
#include <cJSON.h>
#include <cstring>

namespace stackchan::live {
class Subscription {
    static constexpr unsigned capacity = 8;
    sc_live_subscription options_{};
    sc_live_event ring_[capacity]{};
    unsigned begin_{}, count_{};
    int tailIndex_ = -1;
    bool gap_{};
    template <size_t N> static bool bounded(const char (&s)[N]) { return memchr(s, 0, N) != nullptr; }
    void discontinuity() {
        gap_ = true;
        begin_ = count_ = 0;
    }
    static const cJSON* fieldAt(const cJSON* from, const sc_live_field& field) {
        const auto* p = field.path;
        while (from && *p) {
            const char* end = strchr(p, '.');
            size_t length = end ? size_t(end - p) : strlen(p);
            auto* child = from->child;
            while (child &&
                   (!child->string || strlen(child->string) != length || memcmp(child->string, p, length)))
                child = child->next;
            from = child;
            p += length + (end ? 1 : 0);
        }
        if (!field.match_key[0] || !from)
            return from;
        auto matches = [](const cJSON* item, const char* key, const char* expected) {
            if (!*key)
                return true;
            const auto* actual = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(item, key));
            return actual && !strcmp(actual, expected);
        };
        if (cJSON_IsArray(from))
            for (auto* item = from->child; item; item = item->next)
                if (matches(item, field.match_key, field.match_value) &&
                    matches(item, field.second_key, field.second_value))
                    return cJSON_GetObjectItemCaseSensitive(item, field.result_key);
        return nullptr;
    }
    static bool store(sc_live_event& out, unsigned i, const cJSON* field, bool tail = false) {
        auto& v = out.values[i];
        v = {};
        if (cJSON_IsNull(field))
            v.kind = SC_LIVE_NULL;
        else if (cJSON_IsBool(field)) {
            v.kind = SC_LIVE_BOOLEAN;
            v.number = cJSON_IsTrue(field) ? 1 : 0;
        } else if (cJSON_IsNumber(field)) {
            v.kind = SC_LIVE_NUMBER;
            v.number = field->valuedouble;
        } else if (const auto* s = cJSON_GetStringValue(field)) {
            auto len = strlen(s);
            const auto available = sizeof(out.text) - out.bytes;
            if (len > available) {
                if (!tail)
                    return false;
                s += len - available;
                len = available;
                while (len && (uint8_t(*s) & 0xc0) == 0x80) {
                    ++s;
                    --len;
                }
            }
            v.kind = SC_LIVE_STRING;
            v.offset = out.bytes;
            v.length = uint16_t(len);
            v.fingerprint = 2166136261u;
            for (size_t n = 0; n < len; ++n) {
                unsigned char c = s[n];
                v.fingerprint = (v.fingerprint ^ c) * 16777619u;
                if ((c & 0xc0u) != 0x80u)
                    v.utf16_units += c >= 0xf0u ? 2 : 1;
            }
            memcpy(out.text + out.bytes, s, len);
            out.bytes += v.length;
        }
        return true;
    }

  public:
    bool configure(const void* raw) {
        memcpy(&options_, raw, sizeof(options_));
        if (!bounded(options_.triggers) || !options_.types[0][0] || !options_.fields[0].path[0])
            return false;
        for (const auto& type : options_.types)
            if (!bounded(type))
                return false;
        tailIndex_ = -1;
        for (const auto& field : options_.fields) {
            if (!bounded(field.path) || !bounded(field.match_key) || !bounded(field.match_value) ||
                !bounded(field.second_key) || !bounded(field.second_value) || !bounded(field.result_key) ||
                (field.match_key[0] && !field.result_key[0]))
                return false;
            // Older hosts resolve this nested path on the scalar delta as absent.
            if (!strcmp(field.path, "delta.$tail")) {
                if (tailIndex_ >= 0 || field.match_key[0])
                    return false;
                tailIndex_ = int(&field - options_.fields);
            }
        }
        auto* list = cJSON_ParseWithOpts(options_.triggers, nullptr, true);
        bool valid = cJSON_IsArray(list);
        cJSON_Delete(list);
        return valid;
    }
    bool addTriggers(cJSON* session) const {
        auto* triggers = cJSON_ParseWithOpts(options_.triggers, nullptr, true);
        if (triggers && cJSON_AddItemToObject(session, "triggers", triggers))
            return true;
        cJSON_Delete(triggers);
        return false;
    }
    void offer(const cJSON* event, const char* type) {
        bool subscribed{};
        for (const auto& value : options_.types)
            subscribed |= value[0] && !strcmp(type, value);
        if (!subscribed)
            return;
        if (count_ == capacity)
            discontinuity();
        auto& slot = ring_[(begin_ + count_) % capacity];
        slot.present = 1;
        slot.bytes = 0;
        for (unsigned i = 0; i < 12; ++i) {
            if (int(i) == tailIndex_)
                continue;
            const auto& field = options_.fields[i];
            if (!store(slot, i, field.path[0] ? fieldAt(event, field) : nullptr)) {
                discontinuity();
                return;
            }
        }
        if (tailIndex_ >= 0) {
            const auto* delta = cJSON_GetObjectItemCaseSensitive(event, "delta");
            store(slot, tailIndex_, cJSON_IsString(delta) ? delta : nullptr, true);
        }
        ++count_;
    }
    bool pending() const { return gap_ || count_; }
    bool next(void* raw) {
        uint32_t zero{};
        memcpy(raw, &zero, sizeof(zero));
        if (gap_) {
            gap_ = false;
            return false;
        }
        if (count_) {
            const auto& slot = ring_[begin_];
            memcpy(raw, &slot, offsetof(sc_live_event, text) + slot.bytes);
            begin_ = (begin_ + 1) % capacity;
            --count_;
        }
        return true;
    }
};
} // namespace stackchan::live
