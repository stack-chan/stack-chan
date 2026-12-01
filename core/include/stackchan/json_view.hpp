#pragma once
#include <limits.h>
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
    const char* data() const { return begin_; }
    size_t size() const { return begin_ ? size_t(end_ - begin_) : 0; }
    bool equals(const char* literal) const {
        if (!valid() || !literal)
            return false;
        auto p = begin_;
        while (p != end_ && *literal && *p == *literal) {
            ++p;
            ++literal;
        }
        return p == end_ && !*literal;
    }
    JsonView at(unsigned index) const {
        if (!begin_ || *begin_ != '[')
            return {};
        auto p = begin_ + 1;
        do {
            space(p, end_);
            auto b = p;
            if (!value(p, end_, 0))
                return {};
            if (!index--)
                return JsonView(b, p);
            space(p, end_);
        } while (take(p, end_, ','));
        return {};
    }
    template <class F> bool elements(F visit) const {
        if (!begin_ || *begin_ != '[')
            return false;
        const char* p = begin_ + 1;
        space(p, end_);
        if (p != end_ && *p == ']')
            return true;
        do {
            space(p, end_);
            const char* b = p;
            if (!value(p, end_, 0) || !visit(JsonView(b, p)))
                return false;
            space(p, end_);
        } while (take(p, end_, ','));
        return p != end_ && *p == ']';
    }
    template <class F> bool members(F visit) const {
        if (!begin_ || *begin_ != '{')
            return false;
        auto p = begin_ + 1;
        space(p, end_);
        if (take(p, end_, '}'))
            return true;
        do {
            space(p, end_);
            auto key = p;
            if (!string(p, end_))
                return false;
            JsonView name(key, p);
            space(p, end_);
            if (!take(p, end_, ':'))
                return false;
            space(p, end_);
            auto start = p;
            if (!value(p, end_, 0) || !visit(name, JsonView(start, p)))
                return false;
            space(p, end_);
        } while (take(p, end_, ','));
        return take(p, end_, '}');
    }
    template <class Visitor> static bool visitObject(const char* data, size_t size, Visitor& visitor) {
        if (!data || !size)
            return false;
        auto* end = data + size;
        auto* p = data;
        space(p, end);
        unsigned nodes = 0;
        auto descend = [&](auto& self, unsigned parent, JsonView key, unsigned depth) -> bool {
            space(p, end);
            if (p == end || depth > 8 || ++nodes > 32)
                return false;
            if (*p != '{' && *p != '[') {
                const char* start = p;
                if (!value(p, end, depth) || p - start > 64)
                    return false;
                return visitor.scalar(parent, key, JsonView(start, p));
            }
            bool object = *p++ == '{';
            char close = object ? '}' : ']';
            unsigned scope = visitor.enter(parent, key, object);
            if (!scope)
                return false;
            space(p, end);
            if (take(p, end, close))
                return visitor.leave(scope);
            do {
                space(p, end);
                JsonView name;
                if (object) {
                    auto* start = p;
                    if (!string(p, end) || p - start > 64)
                        return false;
                    name = JsonView(start, p);
                    space(p, end);
                    if (!take(p, end, ':'))
                        return false;
                }
                if (!self(self, scope, name, depth + 1))
                    return false;
                space(p, end);
            } while (take(p, end, ','));
            return take(p, end, close) && visitor.leave(scope);
        };
        if (p == end || *p != '{' || !descend(descend, 0, {}, 0))
            return false;
        space(p, end);
        return p == end;
    }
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

  private:
    static unsigned asciiLower(unsigned c) {
        return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c;
    }
    static bool fieldMatches(const char* p, const char* end, const char* key, bool decodeIdentifier,
                             bool ignoreCase = false) {
        while (p < end && *key) {
            unsigned c = static_cast<unsigned char>(*p++);
            if (decodeIdentifier && c == '\\') {
                if (*p++ != 'u')
                    return false;
                c = 0;
                for (int i = 0; i < 4; ++i) {
                    const unsigned h = *p++;
                    c = c * 16 + (h <= '9' ? h - '0' : (h | 32U) - 'a' + 10);
                }
            }
            const auto expected = static_cast<unsigned char>(*key++);
            if (ignoreCase ? asciiLower(c) != asciiLower(expected) : c != expected)
                return false;
        }
        return p == end && !*key;
    }
    JsonView lookupField(const char* name, bool unique, bool sole = false) const {
        if (!begin_ || *begin_ != '{')
            return {};
        JsonView result;
        auto p = begin_ + 1;
        do {
            space(p, end_);
            auto k = p + 1;
            if (!string(p, end_))
                break;
            const bool match = fieldMatches(k, p - 1, name, true);
            if (sole && !match)
                return {};
            space(p, end_);
            if (!take(p, end_, ':'))
                return {};
            space(p, end_);
            auto start = p;
            if (!value(p, end_, 0))
                return {};
            if (match && unique && result.valid())
                return {};
            if (match)
                result = JsonView(start, p);
            space(p, end_);
        } while (take(p, end_, ','));
        return result;
    }

  public:
    JsonView field(const char* name) const { return lookupField(name, false); }
    bool identifierEquals(const char* name) const {
        return name && begin_ && *begin_ == '"' && fieldMatches(begin_ + 1, end_ - 1, name, true);
    }
    bool identifierEqualsIgnoreCase(const char* name) const {
        return name && begin_ && *begin_ == '"' && fieldMatches(begin_ + 1, end_ - 1, name, true, true);
    }
    JsonView uniqueAsciiIdentifier(const char* name) const { return lookupField(name, true); }
    JsonView soleField(const char* name) const { return lookupField(name, true, true); }
    bool integer(int& out) const {
        if (!begin_)
            return false;
        auto p = begin_;
        const bool negative = take(p, end_, '-');
        if (p == end_)
            return false;
        const unsigned limit = negative ? unsigned(INT_MAX) + 1U : unsigned(INT_MAX);
        unsigned value = 0;
        while (p != end_) {
            if (!digit(*p))
                return false;
            const unsigned digitValue = unsigned(*p++ - '0');
            if (value > (limit - digitValue) / 10)
                return false;
            value = value * 10 + digitValue;
        }
        if (negative && value == limit)
            out = INT_MIN;
        else
            out = negative ? -int(value) : int(value);
        return true;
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
