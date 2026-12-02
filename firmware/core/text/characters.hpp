#pragma once
#include <string_view>

namespace stackchan::text {
inline std::string_view nextCharacter(std::string_view& input) {
    size_t n = 1;
    while (n < input.size() && (static_cast<unsigned char>(input[n]) & 0xc0) == 0x80)
        ++n;
    auto character = input.substr(0, n);
    input.remove_prefix(n);
    return character;
}
inline bool isWhitespace(std::string_view c) {
    if (c.size() == 1)
        return c[0] == ' ' || (c[0] >= '\t' && c[0] <= '\r');
    if (c.size() == 3 && c[0] == char(0xe2) && c[1] == char(0x80)) {
        auto last = static_cast<unsigned char>(c[2]);
        return (last >= 0x80 && last <= 0x8a) || last == 0xa8 || last == 0xa9 || last == 0xaf;
    }
    return c == "\u00a0" || c == "\u1680" || c == "\u205f" || c == "\u3000" || c == "\ufeff";
}
} // namespace stackchan::text
