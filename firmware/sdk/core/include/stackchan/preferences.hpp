#pragma once
#include "mod.hpp"
#include "stackchan/preference_abi.h"

namespace stackchan {
template<size_t Capacity> struct PreferenceBuffer {
    static_assert(Capacity && Capacity <= UINT32_MAX - sizeof(sc_preference));
    sc_preference header{};
    uint8_t data[Capacity]{};

    Text text() const { return {reinterpret_cast<const char*>(data), header.length}; }
    Bytes bytes() const { return {data, header.length}; }

    template<class Visit> void forEachKey(Visit visit) const {
        uint32_t start = 0;
        for (uint32_t i = 0; i < header.length; ++i) {
            if (!data[i]) {
                visit(Text{reinterpret_cast<const char*>(data + start), i - start});
                start = i + 1;
            }
        }
    }
};

struct Preference {
    template<size_t N> static Status get(Text domain, Text key, PreferenceBuffer<N>& out) {
        return transfer(SC_PREF_GET, domain, key, out, N);
    }
    template<size_t N> static Status keys(Text domain, PreferenceBuffer<N>& out) {
        return transfer(SC_PREF_KEYS, domain, {}, out, N);
    }
    static Status remove(Text domain, Text key) {
        PreferenceBuffer<1> out;
        return transfer(SC_PREF_DELETE, domain, key, out, 0);
    }
    static Status set(Text domain, Text key, bool value) {
        return setNumber(domain, key, SC_PREF_BOOL, value);
    }
    static Status set(Text domain, Text key, int32_t value) {
        return setNumber(domain, key, SC_PREF_INT, value);
    }
    template<size_t N> static Status setText(Text domain, Text key, Text value, PreferenceBuffer<N>& buffer) {
        if (value.size >= N) return Status::err(SC_LIMIT);
        detail::copy(buffer.data, value.data, value.size);
        buffer.data[value.size] = 0;
        buffer.header.kind = SC_PREF_TEXT;
        buffer.header.length = value.size;
        return transfer(SC_PREF_SET, domain, key, buffer, value.size + 1);
    }
    template<size_t N> static Status setBytes(Text domain, Text key, Bytes value, PreferenceBuffer<N>& buffer) {
        if (value.size > N) return Status::err(SC_LIMIT);
        detail::copy(buffer.data, value.data, value.size);
        buffer.header.kind = SC_PREF_BYTES;
        buffer.header.length = value.size;
        return transfer(SC_PREF_SET, domain, key, buffer, value.size);
    }
private:
    static Status setNumber(Text domain, Text key, uint32_t kind, int32_t value) {
        PreferenceBuffer<1> buffer;
        buffer.header.kind = kind;
        buffer.header.number = value;
        return transfer(SC_PREF_SET, domain, key, buffer, 0);
    }
    template<size_t N> static Status transfer(uint32_t op, Text domain, Text key,
                                               PreferenceBuffer<N>& buffer, size_t bytes) {
        if (!domain.size || domain.size >= sizeof(buffer.header.domain) ||
            (!key.size && op != SC_PREF_KEYS) || key.size >= sizeof(buffer.header.key))
            return Status::err(SC_INVALID);
        for (uint32_t i = 0; i < domain.size; ++i)
            if (!domain.data[i]) return Status::err(SC_INVALID);
        for (uint32_t i = 0; i < key.size; ++i)
            if (!key.data[i]) return Status::err(SC_INVALID);
        detail::copy(buffer.header.domain, domain.data, domain.size);
        buffer.header.domain[domain.size] = 0;
        detail::copy(buffer.header.key, key.data, key.size);
        buffer.header.key[key.size] = 0;
        const auto result = stackchan_call(op, &buffer, sizeof(sc_preference) + bytes);
        return result == SC_OK ? Status::ok({}) : Status::err(static_cast<sc_status>(result));
    }
};
}
