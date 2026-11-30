#pragma once
#include <string>
#include <string_view>

namespace stackchan::conversation {
inline std::string_view nextCharacter(std::string_view& input) {
    size_t n = 1;
    while (n < input.size() && (static_cast<unsigned char>(input[n]) & 0xc0) == 0x80)
        ++n;
    auto character = input.substr(0, n);
    input.remove_prefix(n);
    return character;
}
inline bool approvalWhitespace(std::string_view c) {
    if (c.size() == 1)
        return c[0] == ' ' || (c[0] >= '\t' && c[0] <= '\r');
    if (c.size() == 3 && c[0] == char(0xe2) && c[1] == char(0x80)) {
        auto last = static_cast<unsigned char>(c[2]);
        return (last >= 0x80 && last <= 0x8a) || last == 0xa8 || last == 0xa9 || last == 0xaf;
    }
    return c == "\u00a0" || c == "\u1680" || c == "\u205f" || c == "\u3000" || c == "\ufeff";
}
inline std::string approvalTitle(std::string_view input) {
    std::string result;
    unsigned count = 0;
    bool space = false;
    size_t last = 0;
    while (!input.empty()) {
        auto c = nextCharacter(input);
        if (approvalWhitespace(c)) {
            space = count != 0;
            continue;
        }
        if (space && count < 30) {
            last = result.size();
            result += ' ';
            ++count;
        }
        if (count == 30) {
            result.resize(last);
            result += "…";
            break;
        }
        last = result.size();
        result += c;
        ++count;
        space = false;
    }
    return result;
}
struct ApprovalPage {
    std::string text;
    unsigned count{};
};
inline ApprovalPage approvalPage(std::string_view detail, bool truncated, unsigned requested) {
    ApprovalPage page;
    unsigned line = 0, column = 0;
    auto newline = [&] {
        ++line;
        column = 0;
        if (line / 8 == requested && line % 8 != 0)
            page.text += '\n';
    };
    auto append = [&](std::string_view c) {
        if (column == 36)
            newline();
        if (line / 8 == requested)
            page.text += c;
        ++column;
    };
    auto scan = [&](std::string_view input) {
        while (!input.empty()) {
            auto c = nextCharacter(input);
            if (c == "\r" || c == "\n") {
                if (c == "\r" && !input.empty() && input.front() == '\n')
                    input.remove_prefix(1);
                newline();
            } else if (c == "\t") {
                append(" ");
                append(" ");
            } else
                append(c);
        }
    };
    if (truncated && !detail.empty() && detail.back() == '\r')
        detail.remove_suffix(1);
    scan(detail);
    if (truncated)
        scan("\n\n（末尾は省略されています）");
    page.count = line / 8 + 1;
    return page;
}
} // namespace stackchan::conversation
