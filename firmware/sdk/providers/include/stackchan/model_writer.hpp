#pragma once
#include "stackchan/mod.hpp"
#include "stackchan/responses_abi.h"

namespace stackchan::voice::responses {
template <unsigned N> class ModelWriter {
    struct {
        uint32_t size;
        uint8_t data[N];
    } packet_;
    bool good_{};
    void add(uint32_t kind, const void* data, uint32_t n) {
        const sc_model_chunk head{kind, n};
        if (!good_ || uint64_t(packet_.size) + sizeof(head) + n > N || (n && !data)) {
            good_ = false;
            return;
        }
        detail::copy(packet_.data + packet_.size, &head, sizeof(head));
        packet_.size += sizeof(head);
        detail::copy(packet_.data + packet_.size, data, n);
        packet_.size += n;
    }

  public:
    template <size_t Count> bool fields(uint32_t kind, const Text (&values)[Count]) {
        uint64_t size = 4 * Count;
        for (auto s : values)
            size += s.size;
        if (!good_ || uint64_t(packet_.size) + 8 + size > N) {
            good_ = false;
            return false;
        }
        sc_model_chunk head{kind, uint32_t(size)};
        uint8_t* p = packet_.data + packet_.size;
        detail::copy(p, &head, 8);
        p += 8;
        for (auto s : values) {
            detail::copy(p, &s.size, 4);
            p += 4;
            detail::copy(p, s.data, s.size);
            p += s.size;
        }
        packet_.size += 8 + uint32_t(size);
        return true;
    }
    void clear() {
        packet_.size = 0;
        good_ = true;
    }
    void append(Text s) { add(SC_MODEL_LITERAL, s.data, s.size); }
    void byte(char c) { append({&c, 1}); }
    void quote(Text s) { add(SC_MODEL_QUOTED, s.data, s.size); }
    void number(uint64_t value) { add(SC_MODEL_UINT64, &value, sizeof(value)); }
    void image(Bytes image) { add(SC_MODEL_BASE64, image.data, image.size); }
    bool sequence(Text s) {
        add(SC_MODEL_JSON_SEQUENCE, s.data, s.size);
        return good_;
    }
    bool json(Text s) {
        add(SC_MODEL_JSON, s.data, s.size);
        return good_;
    }
    bool good() const { return good_; }
    Text finish() {
        if (!good_)
            return {};
        int32_t n = stackchan_call(SC_MODEL_ENCODE, &packet_, sizeof(packet_));
        return n > 0 && uint32_t(n) <= N ? Text{reinterpret_cast<char*>(packet_.data), uint32_t(n)} : Text{};
    }
};
} // namespace stackchan::voice::responses
