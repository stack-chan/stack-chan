#pragma once
#include <stddef.h>

namespace stackchan {
class JsonView {
    const char *begin_{}, *end_{};
    static void space(const char *&p, const char *end) {
        while (p != end && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n'))
            ++p;
    }
    static bool take(const char *&p, const char *end, char c) {
        if (p == end || *p != c)
            return false;
        ++p;
        return true;
    }
    static bool digit(char c) { return c >= '0' && c <= '9'; }
    static bool numberToken(const char *&p, const char *end) {
        take(p, end, '-');
        if (p == end || !digit(*p))
            return false;
        if (*p++ != '0')
            while (p != end && digit(*p))
                ++p;
        if (take(p, end, '.')) {
            if (p == end || !digit(*p))
                return false;
            while (p != end && digit(*p))
                ++p;
        }
        if (take(p, end, 'e') || take(p, end, 'E')) {
            if (!take(p, end, '-'))
                take(p, end, '+');
            if (p == end || !digit(*p))
                return false;
            while (p != end && digit(*p))
                ++p;
        }
        return true;
    }
    static bool string(const char *&p, const char *end) {
        if (!take(p, end, '"'))
            return false;
        while (p != end) {
            unsigned char c = *p++;
            if (c == '"')
                return true;
            if (c < 32)
                return false;
            if (c != '\\')
                continue;
            if (p == end)
                return false;
            c = *p++;
            if (c == 'u') {
                for (unsigned i = 0; i < 4; i++) {
                    if (p == end || !(digit(*p) || (*p >= 'a' && *p <= 'f') || (*p >= 'A' && *p <= 'F')))
                        return false;
                    ++p;
                }
            } else if (c != '"' && c != '\\' && c != '/' && c != 'b' && c != 'f' && c != 'n' && c != 'r' &&
                       c != 't')
                return false;
        }
        return false;
    }
    static bool value(const char *&p, const char *end, unsigned depth) {
        space(p, end);
        if (depth > 12 || p == end)
            return false;
        if (*p == '"')
            return string(p, end);
        if (*p == '{' || *p == '[') {
            bool object = *p++ == '{';
            char stop = object ? '}' : ']';
            space(p, end);
            if (take(p, end, stop))
                return true;
            do {
                space(p, end);
                if (object) {
                    if (!string(p, end))
                        return false;
                    space(p, end);
                    if (!take(p, end, ':'))
                        return false;
                }
                if (!value(p, end, depth + 1))
                    return false;
                space(p, end);
            } while (take(p, end, ','));
            return take(p, end, stop);
        }
        const char *literal = *p == 't' ? "true" : *p == 'f' ? "false" : *p == 'n' ? "null" : nullptr;
        if (!literal)
            return numberToken(p, end);
        while (*literal)
            if (!take(p, end, *literal++))
                return false;
        return true;
    }
    JsonView(const char *b, const char *e) : begin_(b), end_(e) {}

public:
    JsonView() = default;
    bool valid() const { return begin_ != nullptr; }
    static JsonView parse(const char *b, size_t n) {
        if (!b || !n)
            return {};
        auto end = b + n;
        space(b, end);
        auto p = b;
        if (!value(p, end, 0))
            return {};
        JsonView result(b, p);
        space(p, end);
        return p == end ? result : JsonView{};
    }
    JsonView field(const char *name) const {
        if (!begin_ || *begin_ != '{')
            return {};
        JsonView result;
        auto p = begin_ + 1;
        do {
            space(p, end_);
            auto k = p + 1;
            if (!string(p, end_))
                break;
            auto key = name;
            while (k < p - 1 && *key && *k == *key) {
                ++k;
                ++key;
            }
            bool match = k == p - 1 && !*key;
            space(p, end_);
            if (!take(p, end_, ':'))
                return {};
            space(p, end_);
            auto start = p;
            if (!value(p, end_, 0))
                return {};
            if (match)
                result = JsonView(start, p);
            space(p, end_);
        } while (take(p, end_, ','));
        return result;
    }
    JsonView first() const {
        if (!begin_ || *begin_ != '[')
            return {};
        auto b = begin_ + 1;
        space(b, end_);
        auto p = b;
        return value(p, end_, 0) ? JsonView(b, p) : JsonView{};
    }
    bool number(float &out) const {
        if (!begin_ || (*begin_ != '-' && !digit(*begin_)))
            return false;
        auto p = begin_;
        bool negative = take(p, end_, '-');
        double n = 0, fraction = .1;
        while (p != end_ && digit(*p))
            n = n * 10 + (*p++ - '0');
        if (take(p, end_, '.'))
            while (p != end_ && digit(*p)) {
                n += (*p++ - '0') * fraction;
                fraction *= .1;
            }
        if (take(p, end_, 'e') || take(p, end_, 'E')) {
            bool inverse = take(p, end_, '-');
            if (!inverse)
                take(p, end_, '+');
            unsigned exponent = 0;
            while (p != end_) {
                if (exponent > 308)
                    return false;
                exponent = exponent * 10 + (*p++ - '0');
            }
            if (exponent > 308)
                return false;
            for (; exponent; --exponent)
                n *= inverse ? .1 : 10.;
        }
        out = float(negative ? -n : n);
        return __builtin_isfinite(out);
    }
};
} // namespace stackchan
