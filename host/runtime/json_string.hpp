#pragma once
#include <charconv>
#include <cstdint>
#include <string>
#include <string_view>

namespace stackchan::json {
inline void quote(std::string& out, std::string_view value) {
    constexpr char digits[] = "0123456789abcdef";
    out += '"';
    for (uint8_t c : value)
        switch (c) {
        case '"':
            out += "\\\"";
            break;
        case '\\':
            out += "\\\\";
            break;
        case '\n':
            out += "\\n";
            break;
        case '\r':
            out += "\\r";
            break;
        case '\t':
            out += "\\t";
            break;
        case '\b':
            out += "\\b";
            break;
        case '\f':
            out += "\\f";
            break;
        default:
            if (c < 32) {
                out += "\\u00";
                out += digits[c >> 4];
                out += digits[c & 15];
            } else
                out += char(c);
        }
    out += '"';
}
inline void utf8(std::string& out, unsigned code) {
    if (code < 128) {
        out.push_back(char(code));
        return;
    }
    if (code >= 65536) {
        out.push_back(char(240 | (code >> 18)));
        out.push_back(char(128 | ((code >> 12) & 63)));
    } else if (code >= 2048)
        out.push_back(char(224 | (code >> 12)));
    else
        out.push_back(char(192 | (code >> 6)));
    if (code >= 2048)
        out.push_back(char(128 | ((code >> 6) & 63)));
    out.push_back(char(128 | (code & 63)));
}
inline bool decode(std::string_view token, std::string& value) {
    value.clear();
    if (token.size() < 2 || token.front() != '"' || token.back() != '"')
        return false;
    auto hex = [&](size_t& i, unsigned& code) {
        if (i + 4 >= token.size())
            return false;
        auto start = token.data() + i;
        auto result = std::from_chars(start, start + 4, code, 16);
        i += 4;
        return result.ec == std::errc{} && result.ptr == start + 4;
    };
    for (size_t i = 1; i + 1 < token.size();) {
        char c = token[i++];
        if (c != '\\') {
            value += c;
            continue;
        }
        if (i + 1 >= token.size())
            return false;
        c = token[i++];
        switch (c) {
        case 'n':
            value += '\n';
            break;
        case 't':
            value += '\t';
            break;
        case 'r':
            value += '\r';
            break;
        case 'b':
            value += '\b';
            break;
        case 'f':
            value += '\f';
            break;
        case 'u': {
            unsigned n = 0;
            if (!hex(i, n))
                return false;
            if (n >= 0xd800 && n <= 0xdbff) {
                unsigned lo = 0;
                if (i + 2 >= token.size() || token.substr(i, 2) != "\\u")
                    return false;
                i += 2;
                if (!hex(i, lo) || lo < 0xdc00 || lo > 0xdfff)
                    return false;
                n = 0x10000 + ((n - 0xd800) << 10) + lo - 0xdc00;
            }
            if (n >= 0xdc00 && n <= 0xdfff)
                return false;
            utf8(value, n);
            break;
        }
        default:
            value += c;
            break;
        }
    }
    return true;
}
} // namespace stackchan::json
