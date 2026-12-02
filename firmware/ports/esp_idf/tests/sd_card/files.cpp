#include "stackchan_sd_card.hpp"
#include <algorithm>
#include <cassert>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace stackchan::sd_card;

int main() {
    char temp[] = "/tmp/stackchan-sd-XXXXXX";
    assert(mkdtemp(temp));
    auto original = fs::current_path();
    fs::current_path(temp);
    const std::string longName = std::string(64, 'a') + ".scmod";
    const std::string bytes(8903, '\xfa');
    std::vector<std::string> names;
    auto collect = [](void* state, const char* name) {
        static_cast<std::vector<std::string>*>(state)->emplace_back(name);
        return true;
    };
    assert(list(&names, collect) == Result::missing);
    fs::create_directories("mods/directory.scmod");
    for (const auto& name : {std::string("x.scmod"), longName})
        std::ofstream("mods/" + name, std::ios::binary) << bytes;
    for (auto name : {"bad name.scmod", "UPPER.SCMOD", "a.xsa", ".scmod"})
        std::ofstream("mods/" + std::string(name)) << 'x';
    std::ofstream("mods/a" + longName) << 'x';
    assert(list(&names, collect) == Result::ok);
    std::sort(names.begin(), names.end());
    assert((names == std::vector<std::string>{longName, "x.scmod"}));
    unsigned count = 0;
    const auto stopped = list(&count, [](void* v, const char*) {
        ++*static_cast<unsigned*>(v);
        return false;
    });
    assert(stopped == Result::ok && count == 1);
    std::vector<uint8_t> data(bytes.size());
    size_t used = 1;
    for (auto name : {"../x.scmod", "a/b.scmod", ".scmod", "bad name.scmod", "x.SCMOD"})
        assert(read(name, data.data(), data.size(), used) == Result::invalid && !used);
    assert(read("missing.scmod", data.data(), data.size(), used) == Result::missing && !used);
    assert(read("directory.scmod", data.data(), data.size(), used) == Result::invalid && !used);
    assert(read(longName.c_str(), data.data(), data.size() - 1, used) == Result::tooLarge && !used);
    assert(read(longName.c_str(), data.data(), data.size(), used) == Result::ok && used == bytes.size());
    assert(std::string(data.begin(), data.end()) == bytes);
    fs::current_path(original);
    fs::remove_all(temp);
}
