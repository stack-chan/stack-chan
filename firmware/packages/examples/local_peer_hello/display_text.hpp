#pragma once
#include "stackchan/mod.hpp"

namespace hello {
// LocalPeer supplies JSON serialized by the host. Skip nested members without recursive guest calls.
inline bool messageText(const char* json, unsigned length, const char*& begin, const char*& end) {
    if (!length || *json != '{')
        return false;
    const char* limit = json + length;
    unsigned depth = 1;
    bool wantText = false;
    for (auto p = json + 1; p < limit;) {
        char token = *p++;
        if (token == '"') {
            const char* start = p;
            while (p < limit && *p != '"') {
                if (*p++ == '\\' && p < limit)
                    ++p;
            }
            if (p == limit)
                return false;
            const char* stop = p++;
            if (depth == 1 && p < limit && *p == ':') {
                wantText = stop - start == 4 && start[0] == 't' && start[1] == 'e' && start[2] == 'x' &&
                           start[3] == 't';
                if (wantText)
                    begin = nullptr;
                ++p;
            } else if (wantText) {
                begin = start;
                end = stop;
                wantText = false;
            }
        } else {
            wantText = false;
            if (token == '{' || token == '[')
                ++depth;
            if (token == '}' || token == ']') {
                if (!--depth)
                    break;
            }
        }
    }
    return begin != nullptr;
}
inline unsigned hex4(const char*& p) {
    unsigned v = 0;
    for (int i = 0; i < 4; ++i) {
        unsigned c = uint8_t(*p++);
        v = v * 16 + (c <= '9' ? c - '0' : (c | 32) - 'a' + 10);
    }
    return v;
}
inline unsigned character(const char*& p, const char* end) {
    unsigned c = uint8_t(*p++);
    if (c == '\\') {
        c = uint8_t(*p++);
        if (c != 'u')
            return c == '/' || c == '"' || c == '\\' ? c : ' ';
        c = hex4(p);
        if (c >= 0xd800 && c <= 0xdbff && end - p >= 6 && p[0] == '\\' && p[1] == 'u') {
            const char* q = p + 2;
            unsigned low = hex4(q);
            if (low >= 0xdc00 && low <= 0xdfff) {
                p = q;
                return 0x10000 + (c - 0xd800) * 1024 + low - 0xdc00;
            }
        }
        return c;
    }
    if (c < 128)
        return c;
    unsigned count = c < 224 ? 1 : c < 240 ? 2 : 3;
    if (c < 194 || c > 244 || unsigned(end - p) < count)
        return 0xfffd;
    c &= 127u >> (count + 1);
    for (unsigned i = 0; i < count; ++i) {
        unsigned next = uint8_t(*p);
        if ((next & 192) != 128)
            return 0xfffd;
        c = (c << 6) | (next & 63);
        ++p;
    }
    return c > 0x10ffff || (count == 2 && c < 0x800) || (count == 3 && c < 0x10000) ? 0xfffd : c;
}
inline bool whitespace(unsigned c) {
    return c == ' ' || c == 0xa0 || c == 0x1680 || (c >= 0x2000 && c <= 0x200a) || c == 0x2028 ||
           c == 0x2029 || c == 0x202f || c == 0x205f || c == 0x3000;
}
inline unsigned append(char* out, unsigned c) {
    if (c < 128) {
        out[0] = char(c);
        return 1;
    }
    const unsigned n = c < 0x800 ? 2 : c < 0x10000 ? 3 : 4;
    for (unsigned i = n - 1; i > 0; --i) {
        out[i] = char(0x80 | (c & 63));
        c >>= 6;
    }
    out[0] = char((n == 2 ? 0xc0 : n == 3 ? 0xe0 : 0xf0) | c);
    return n;
}
inline stackchan::Text text(const char* json, unsigned length, char (&out)[257]) {
    const char *p = nullptr, *end = nullptr;
    if (!messageText(json, length, p, end))
        return {};
    unsigned used = 0, trimmed = 0, count = 0;
    while (p < end && count < 64) {
        unsigned c = character(p, end);
        if (++count == 64 && p < end) {
            if (trimmed)
                trimmed += append(out + trimmed, 0x2026);
            break;
        }
        if (c <= 31 || (c >= 127 && c <= 159) || (c >= 0xd800 && c <= 0xdfff) ||
            (c >= 0x200b && c <= 0x200f) || (c >= 0x202a && c <= 0x202e) || (c >= 0x2060 && c <= 0x206f) ||
            c == 0xfeff)
            c = ' ';
        if (!used && whitespace(c))
            continue;
        used += append(out + used, c);
        if (!whitespace(c))
            trimmed = used;
    }
    return {out, trimmed};
}
} // namespace hello
