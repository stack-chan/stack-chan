#pragma once
#include "http_server.hpp"

namespace stackchan::web {
// Selections borrow their input. Parsing runs outside the metered guest event.
class WebJson {
    Text text_{};
    static WebJson select(Text input, uint32_t mode, uint32_t index, const char* key) {
        if (!input.data || !input.size || input.size > SC_SERVER_BODY_LIMIT)
            return {};
        static struct {
            sc_json_selector selector;
            char body[SC_SERVER_BODY_LIMIT];
        } packet;
        packet.selector = {mode, index, 0, 0, {}};
        if (key) {
            unsigned n = 0;
            while (key[n] && n + 1 < sizeof(packet.selector.key))
                ++n;
            if (key[n])
                return {};
            detail::copy(packet.selector.key, key, n);
        }
        detail::copy(packet.body, input.data, input.size);
        if (detail::call(SC_SERVER_JSON_SELECT, &packet, sizeof(sc_json_selector) + input.size).isErr())
            return {};
        const auto& found = packet.selector;
        if (!found.length || found.offset > input.size || found.length > input.size - found.offset)
            return {};
        WebJson result;
        result.text_ = {input.data + found.offset, found.length};
        return result;
    }

  public:
    static WebJson parse(const char* data, unsigned size) {
        return select({data, size}, SC_JSON_ROOT, 0, nullptr);
    }
    WebJson field(const char* key) const { return select(text_, SC_JSON_FIELD, 0, key); }
    WebJson at(unsigned index) const { return select(text_, SC_JSON_ELEMENT, index, nullptr); }
    const char* data() const { return text_.data; }
    Text raw() const { return text_; }
};
inline Text raw(WebJson view) {
    return view.raw();
}
struct ReserveBuffer {};
template <unsigned N> class Buffer {
    char data_[N];
    uint32_t n_{};
    bool ok_ = true;

  public:
    constexpr Buffer() : data_{} {}
    explicit Buffer(ReserveBuffer) {}
    bool good() const { return ok_; }
    void truncate(uint32_t at) {
        if (at <= n_) {
            n_ = at;
            ok_ = true;
        }
    }
#if defined(__wasm__)
    __attribute__((target("bulk-memory")))
#endif
    void
    discardPrefix(uint32_t count) {
        if (count <= n_) {
            n_ -= count;
            __builtin_memmove(data_, data_ + count, n_);
        }
    }
    void clear() {
        n_ = 0;
        ok_ = true;
    }
    Text text() const { return {data_, n_}; }
    void append(Text s) {
        if (!ok_ || s.size > N - n_) {
            ok_ = false;
            return;
        }
        detail::copy(data_ + n_, s.data, s.size);
        n_ += s.size;
    }
    void byte(char c) {
        if (n_ == N || !ok_) {
            ok_ = false;
            return;
        }
        data_[n_++] = c;
    }
    void quote(Text s) {
        constexpr char hex[] = "0123456789abcdef";
        byte('"');
        unsigned start = 0;
        for (unsigned i = 0; i < s.size && ok_; ++i) {
            auto c = static_cast<unsigned char>(s.data[i]);
            if (c >= 32 && c != '"' && c != '\\')
                continue;
            append({s.data + start, i - start});
            start = i + 1;
            if (c == '"' || c == '\\') {
                byte('\\');
                byte(c);
            } else if (c < 32) {
                append("\\u00");
                byte(hex[c >> 4]);
                byte(hex[c & 15]);
            }
        }
        if (start < s.size)
            append({s.data + start, s.size - start});
        byte('"');
    }
    bool decode(WebJson value) { return decode(raw(value)); }
    bool decode(Text s) {
        clear();
        if (!s.data || s.size < 2 || s.data[0] != '"' || s.data[s.size - 1] != '"')
            return false;
        unsigned i = 1;
        auto unit = [&](uint32_t& n) {
            if (i + 4 >= s.size)
                return false;
            n = 0;
            for (unsigned j = 0; j < 4; ++j) {
                char c = s.data[i++];
                unsigned digit = c <= '9' ? c - '0' : (c | 32) - 'a' + 10;
                if (digit > 15)
                    return false;
                n = (n << 4) | digit;
            }
            return true;
        };
        while (i + 1 < s.size && ok_) {
            char c = s.data[i++];
            if (c != '\\') {
                byte(c);
                continue;
            }
            switch (s.data[i++]) {
            case 'b':
                byte('\b');
                break;
            case 'f':
                byte('\f');
                break;
            case 'n':
                byte('\n');
                break;
            case 't':
                byte('\t');
                break;
            case 'r':
                byte('\r');
                break;
            case 'u': {
                uint32_t n;
                if (!unit(n))
                    return false;
                if (n >= 0xd800 && n <= 0xdbff) {
                    uint32_t lo;
                    if (i + 6 >= s.size || s.data[i++] != '\\' || s.data[i++] != 'u' || !unit(lo) ||
                        lo < 0xdc00 || lo > 0xdfff)
                        return false;
                    n = 0x10000 + ((n - 0xd800) << 10) + (lo - 0xdc00);
                } else if (n >= 0xdc00 && n <= 0xdfff)
                    return false;
                if (n < 0x80)
                    byte(n);
                else {
                    if (n >= 0x10000) {
                        byte(0xf0 | (n >> 18));
                        byte(0x80 | ((n >> 12) & 63));
                    } else if (n >= 0x800)
                        byte(0xe0 | (n >> 12));
                    else
                        byte(0xc0 | (n >> 6));
                    if (n >= 0x800)
                        byte(0x80 | ((n >> 6) & 63));
                    byte(0x80 | (n & 63));
                }
                break;
            }
            default:
                byte(s.data[i - 1]);
                break;
            }
        }
        return ok_;
    }
};
} // namespace stackchan::web
