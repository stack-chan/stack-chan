#pragma once
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace stackchan {
struct TouchCommand {
    enum Phase : uint8_t {
        tap,
        down,
        move,
        up,
        watch,
        proof,
        defer,
        again,
        edge,
        zone,
        wifiFixture,
        bench,
        scrollTrace,
        panel
    } phase;
    int x, y;
};

class TouchConsoleParser {
public:
    bool feed(char c, TouchCommand& command) {
        if (c == '\r') return false;
        if (c != '\n') {
            if (size_ < sizeof(line_) - 1) line_[size_++] = c;
            else overflow_ = true;
            return false;
        }
        line_[size_] = 0;
        const bool ok = !overflow_ && parse(command);
        size_ = 0;
        overflow_ = false;
        return ok;
    }
private:
    bool parse(TouchCommand& command) const {
        char verb[6], extra;
        int x, y;
        if (std::sscanf(line_, "%5s %4d %4d %c", verb, &x, &y, &extra) != 3 ||
            x < 0 || x >= 320 || y < 0 || y >= 240) return false;
        if (!std::strcmp(verb, "tap")) command.phase = TouchCommand::tap;
        else if (!std::strcmp(verb, "down")) command.phase = TouchCommand::down;
        else if (!std::strcmp(verb, "move")) command.phase = TouchCommand::move;
        else if (!std::strcmp(verb, "up")) command.phase = TouchCommand::up;
        else if (!std::strcmp(verb, "scrl") && x <= 2 && !y)
            command.phase = TouchCommand::scrollTrace;
        else if (!std::strcmp(verb, "bench") && x <= 5 && !y)
            command.phase = TouchCommand::bench;
        else if (!std::strcmp(verb, "watch")) command.phase = TouchCommand::watch;
        else if (!std::strcmp(verb, "proof")) command.phase = TouchCommand::proof;
        else if (!std::strcmp(verb, "panel") && x == 0 && y == 0)
            command.phase = TouchCommand::panel;
        else if (!std::strcmp(verb, "defer"))
            command.phase = TouchCommand::defer;
        else if (!std::strcmp(verb, "again") && x == 0 && y == 0)
            command.phase = TouchCommand::again;
        else if (!std::strcmp(verb, "wftst") && x <= 1 && y == 0)
            command.phase = TouchCommand::wifiFixture;
        else if (!std::strcmp(verb, "zone") && x <= 2 && y == 0)
            command.phase = TouchCommand::zone;
        else if (!std::strcmp(verb, "edge") && x <= 2)
            command.phase = TouchCommand::edge;
        else return false;
        command.x = x;
        command.y = y;
        return true;
    }
    char line_[48]{};
    size_t size_{};
    bool overflow_{};
};
}
