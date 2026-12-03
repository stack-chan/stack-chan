#pragma once
#include "../text/characters.hpp"
#include <string>
#include <string_view>

namespace stackchan::conversation {
inline std::string approvalTitle(std::string_view input) {
    std::string result;
    unsigned count = 0;
    bool space = false;
    size_t last = 0;
    while (!input.empty()) {
        auto c = text::nextCharacter(input);
        if (text::isWhitespace(c)) {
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
inline ApprovalPage approvalPage(std::string_view detail, bool truncated, unsigned requested,
                                 std::string_view truncationNotice = "") {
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
            auto c = text::nextCharacter(input);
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
    if (truncated && !truncationNotice.empty())
        scan(truncationNotice);
    page.count = line / 8 + 1;
    return page;
}
} // namespace stackchan::conversation
