#pragma once
#include <cstring>
namespace stackchan::sd_card::trial {
void command(const char*, bool);
struct Line {
    char text[64]{};
    unsigned used{};
    bool invalid{};
    void feed(char c, bool ready) {
        if (c == '\n') {
            if (used && text[used - 1] == '\r')
                --used;
            text[used] = 0;
            if (!invalid)
                command(text, ready);
            invalid = false;
            used = 0;
        } else if (!c || used == sizeof(text) - 1) {
            invalid = true;
        } else
            text[used++] = c;
    }
};
} // namespace stackchan::sd_card::trial
