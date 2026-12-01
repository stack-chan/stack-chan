#pragma once
#include <stddef.h>

namespace stackchan::media {
struct Url {
    static constexpr size_t capacity = 2048;
    char bytes[capacity]{};
    size_t size{};

    bool resolve(const char* reference, const char* base = nullptr, bool redirect = false) {
        size = 0;
        bytes[0] = 0;
        if (!reference)
            return false;
        auto tail = reference;
        while (*tail && *tail != '#') {
            if (static_cast<unsigned char>(*tail) <= 32 || *tail == '\\')
                return false;
            ++tail;
        }
        const char* cursor = reference;
        const char* scheme = nullptr;
        const size_t explicitScheme = protocol(cursor);
        if (explicitScheme) {
            scheme = cursor;
            cursor += explicitScheme;
        } else {
            if (!base || !protocol(base) || base[protocol(base)] != '/' || base[protocol(base) + 1] != '/')
                return false;
            for (auto p = cursor; p < tail && *p != '/' && *p != '?'; ++p)
                if (*p == ':')
                    return false;
            scheme = base;
        }
        const size_t schemeSize = protocol(scheme);
        if (redirect && base && protocol(base) == 6 && schemeSize != 6)
            return false;
        if (!append(schemeSize == 6 ? "https://" : "http://", schemeSize + 2))
            return false;
        const bool newAuthority = tail - cursor >= 2 && cursor[0] == '/' && cursor[1] == '/';
        if (explicitScheme && !newAuthority)
            return false;
        const char* authority = newAuthority ? cursor + 2 : base + protocol(base) + 2;
        auto end = authority;
        while (*end && *end != '/' && *end != '?' && *end != '#') {
            if (*end == '@' || *end == '\\' || static_cast<unsigned char>(*end) <= 32)
                return false;
            ++end;
        }
        if (end == authority || !append(authority, end - authority))
            return false;
        const size_t origin = size;
        if (newAuthority)
            cursor = end;
        if (!newAuthority && (cursor == tail || *cursor != '/')) {
            auto path = end;
            auto query = path;
            while (*query && *query != '?' && *query != '#')
                ++query;
            if (cursor != tail && *cursor != '?') {
                while (query > path && query[-1] != '/')
                    --query;
            }
            if (!append(path, query - path))
                return false;
            if (cursor == tail && *query == '?') {
                auto hash = query;
                while (*hash && *hash != '#')
                    ++hash;
                if (size == origin && !append("/", 1))
                    return false;
                return append(query, hash - query);
            }
        }
        if (size == origin && (cursor == tail || *cursor != '/') && !append("/", 1))
            return false;
        while (cursor < tail && *cursor != '?') {
            if (*cursor == '/') {
                if (!append("/", 1))
                    return false;
                ++cursor;
            }
            auto next = cursor;
            while (next < tail && *next != '/' && *next != '?')
                ++next;
            const size_t length = next - cursor;
            const unsigned dots = dotSegment(cursor, length);
            if (dots) {
                if (dots == 2 && size > origin + 1) {
                    if (bytes[size - 1] == '/')
                        --size;
                    while (size > origin + 1 && bytes[size - 1] != '/')
                        --size;
                    bytes[size] = 0;
                }
                if (next < tail && *next == '/')
                    ++next;
            } else if (!append(cursor, length))
                return false;
            cursor = next;
        }
        return append(cursor, tail - cursor);
    }

  private:
    static size_t protocol(const char* p) {
        const char* keyword = "http";
        for (unsigned i = 0; i < 4; ++i)
            if (!p[i] || (p[i] | 32) != keyword[i])
                return 0;
        if (p[4] == ':')
            return 5;
        return (p[4] | 32) == 's' && p[5] == ':' ? 6 : 0;
    }
    static unsigned dotSegment(const char* p, size_t length) {
        unsigned dots = 0;
        while (length && dots < 2) {
            if (*p == '.') {
                ++p;
                --length;
            } else if (length >= 3 && p[0] == '%' && p[1] == '2' && (p[2] | 32) == 'e') {
                p += 3;
                length -= 3;
            } else
                return 0;
            ++dots;
        }
        return length ? 0 : dots;
    }
    bool append(const char* p, size_t length) {
        if (length >= capacity - size)
            return false;
        for (size_t i = 0; i < length; ++i)
            bytes[size++] = p[i];
        bytes[size] = 0;
        return true;
    }
};
inline bool isRedirect(unsigned code) {
    return code == 301 || code == 302 || code == 303 || code == 307 || code == 308;
}
} // namespace stackchan::media
