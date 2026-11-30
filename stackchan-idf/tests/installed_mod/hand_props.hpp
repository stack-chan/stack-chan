#pragma once
#include "stackchan_mod_installed.hpp"
#include <cassert>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace hand_props_test {
class XsFrames {
    std::string directory_;
    std::ifstream trace_;
    std::vector<uint16_t> background_;
    unsigned nextFrame_ = 1;

    std::vector<uint16_t> readFrame(unsigned number) const {
        char file[32];
        std::snprintf(file, sizeof(file), "/frame-%03u.rgba", number);
        std::ifstream stream(directory_ + file, std::ios::binary);
        std::vector<uint8_t> bgra(320 * 240 * 4);
        assert(stream.read(reinterpret_cast<char*>(bgra.data()), bgra.size()));
        std::vector<uint16_t> pixels(320 * 240);
        for (size_t i = 0; i < pixels.size(); ++i) {
            const auto* p = &bgra[4 * i];
            pixels[i] = uint16_t((p[2] >> 3) << 11 | (p[1] >> 2) << 5 | (p[0] >> 3));
        }
        return pixels;
    }

  public:
    explicit XsFrames(const char* directory) : directory_(directory ? directory : "") {
        if (!directory_.empty()) {
            trace_.open(directory_ + "/render.log");
            assert(trace_);
            background_ = readFrame(0);
        }
    }
    void verify(std::string_view key) {
        if (directory_.empty())
            return;
        std::string line;
        do {
            assert(std::getline(trace_, line));
        } while (line.compare(0, 10, "POST CASE ") != 0);
        std::istringstream entry(line.substr(10));
        std::string name;
        entry >> name;
        assert(name == key);
        unsigned elapsed = 0, hold = 0;
        do {
            elapsed += hold;
            auto pixels = background_;
            assert(stackchan::expression::drawHandProp({pixels.data(), 320, 240, 320}, key, elapsed));
            assert(pixels == readFrame(nextFrame_));
            assert(pixels == readFrame(nextFrame_ + 1));
            nextFrame_ += 2;
        } while (entry >> hold);
    }
};
} // namespace hand_props_test
