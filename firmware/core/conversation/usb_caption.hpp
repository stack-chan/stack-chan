#pragma once
#include "../text/characters.hpp"
#include <optional>
#include <string>

namespace stackchan::conversation {
inline std::optional<std::string> usbCaption(std::string_view bytes, unsigned width = 320) {
    std::string_view content;
    const char* start = nullptr;
    for (auto remaining = bytes; !remaining.empty();) {
        auto c = text::nextCharacter(remaining);
        auto first = static_cast<unsigned char>(c.front());
        unsigned size = first < 0x80 ? 1 : first < 0xc2 ? 0 : first < 0xe0 ? 2 :
                        first < 0xf0 ? 3 : first <= 0xf4 ? 4 : 0;
        if (c.size() != size)
            return {};
        if (size >= 3) {
            auto second = static_cast<unsigned char>(c[1]);
            if ((first == 0xe0 && second < 0xa0) || (first == 0xed && second >= 0xa0) ||
                (first == 0xf0 && second < 0x90) || (first == 0xf4 && second >= 0x90))
                return {};
        }
        if (!text::isWhitespace(c)) {
            if (!start)
                start = c.data();
            content = {start, static_cast<size_t>(c.data() + c.size() - start)};
        }
    }
    if (content.empty())
        return {};
    unsigned columns = width >= 44 ? (width - 36) / 8 : 1;
    std::string previous, line;
    unsigned count = 0;
    bool wrapped = false;
    while (!content.empty()) {
        auto c = text::nextCharacter(content);
        if (c == "\r")
            continue;
        if (c == "\n" || count == columns) {
            previous.swap(line);
            line.clear();
            count = 0;
            wrapped = true;
        }
        if (c != "\n") {
            line += c;
            ++count;
        }
    }
    if (wrapped)
        return previous + '\n' + line;
    return line;
}
} // namespace stackchan::conversation
