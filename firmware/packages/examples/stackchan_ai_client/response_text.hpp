#pragma once
#include <stackchan/web_json.hpp>

namespace hub {
// Check eight bytes at once. Local memcpy keeps unaligned input valid on every host.
inline bool containsByte(uint64_t word, uint8_t c) {
    constexpr uint64_t ones = UINT64_C(0x0101010101010101);
    uint64_t different = word ^ (ones * c);
    return ((different - ones) & ~different & (ones << 7)) != 0;
}
inline bool validHeaderToken(stackchan::Text text) {
    constexpr uint64_t threshold = UINT64_C(0x2121212121212121), high = UINT64_C(0x8080808080808080);
    unsigned i = 0;
    for (; i + 8 <= text.size; i += 8) {
        uint64_t word;
        __builtin_memcpy(&word, text.data + i, sizeof(word));
        if (((word - threshold) & ~word & high) || containsByte(word, 127))
            return false;
    }
    for (; i < text.size; ++i) {
        unsigned char c = text.data[i];
        if (c < 33 || c == 127)
            return false;
    }
    return true;
}
inline bool plainJsonText(stackchan::Text text) {
    constexpr uint64_t spaces = UINT64_C(0x2020202020202020), high = UINT64_C(0x8080808080808080);
    unsigned i = 0;
    for (; i + 8 <= text.size; i += 8) {
        uint64_t word;
        __builtin_memcpy(&word, text.data + i, sizeof(word));
        if (((word - spaces) & ~word & high) || containsByte(word, 127) || containsByte(word, '"') ||
            containsByte(word, '\\'))
            return false;
    }
    for (; i < text.size; ++i) {
        unsigned char c = text.data[i];
        if (c < 32 || c == 127 || c == '"' || c == '\\')
            return false;
    }
    return true;
}
template <unsigned N> bool decodeIdentifier(stackchan::Text raw, stackchan::web::Buffer<N>& out) {
    if (raw.size < 3 || raw.size > 6 * N + 2 || raw.data[0] != '"' || raw.data[raw.size - 1] != '"')
        return false;
    stackchan::Text inner{raw.data + 1, raw.size - 2};
    if (plainJsonText(inner)) {
        out.clear();
        out.append(inner);
        return out.good();
    }
    if (!out.decode(raw) || !out.text().size)
        return false;
    for (unsigned i = 0; i < out.text().size; ++i) {
        unsigned char c = out.text().data[i];
        if (c < 32 || c == 127)
            return false;
    }
    return true;
}
template <unsigned N> void quoteIdentifier(stackchan::web::Buffer<N>& buffer, stackchan::Text text) {
    if (plainJsonText(text)) {
        buffer.byte('"');
        buffer.append(text);
        buffer.byte('"');
    } else
        buffer.quote(text);
}
} // namespace hub
