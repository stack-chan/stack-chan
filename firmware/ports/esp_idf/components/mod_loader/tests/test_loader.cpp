#include "stackchan/mod_abi.h"
#include "stackchan/mod_loader.hpp"
#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

using stackchan::mod_loader::Module;
struct Host {
    std::vector<std::string> props;
    unsigned reads{}, writes{}, releases{};
    bool echoMatches = true;
};
int32_t dispatch(void* context, uint32_t op, uint8_t* bytes, uint32_t size) {
    auto& host = *static_cast<Host*>(context);
    if (op == SC_PROP) host.props.emplace_back(reinterpret_cast<char*>(bytes), size);
    if (op == SC_AUDIO_READ) {
        ++host.reads;
        std::fill(bytes + sizeof(sc_pcm), bytes + size, static_cast<uint8_t>(host.reads));
    }
    if (op == SC_AUDIO_WRITE) {
        ++host.writes;
        host.echoMatches &= std::all_of(bytes + sizeof(sc_pcm), bytes + size,
            [&](uint8_t b) { return b == host.writes; });
    }
    if (op == SC_AUDIO_RELEASE) ++host.releases;
    return SC_OK;
}
void require(bool value, const char* reason) {
    if (!value) { std::fprintf(stderr, "%s\n", reason); std::exit(1); }
}
std::vector<uint8_t> package(const char* name) {
    std::ifstream file(name, std::ios::binary);
    std::vector<uint8_t> bytes{std::istreambuf_iterator<char>(file), {}};
    require(bytes.size() >= 28, "empty package");
    return bytes;
}
void testSlots(std::vector<uint8_t>, std::vector<uint8_t>, stackchan::mod_loader::Dispatch, void*);
int main(int argc, char** argv) {
    require(argc == 3, "pass hand_props.scmod and voice_echo.scmod");
    auto hand = package(argv[1]), voice = package(argv[2]);
    Host host;
    Module mod;
    for (int swap = 0; swap < 3; ++swap) {
        auto& bytes = swap == 1 ? voice : hand;
        require(mod.open(bytes.data()+20, bytes.size()-20, dispatch, &host), mod.error());
        require(mod.event(SC_LAUNCH), mod.error());
        require(mod.event(SC_CONTEXT_CREATED), mod.error());
        require(mod.event(SC_TOUCH_ENDED), mod.error());
        require(mod.event(SC_CLOSE), mod.error());
        mod.close();
    }
    unsigned book = 0;
    for (auto& name : host.props) if (name == "read-book") ++book;
    require(book == 2, "second install must start with fresh gesture state");
    require(host.reads && host.reads == host.writes && host.releases == 1 && host.echoMatches,
            "voice MOD must release audio after replaying every captured block");
    host.props.clear();
    testSlots(hand, voice, dispatch, &host);
    require(host.props.size() >= 2 && host.props.back() == "read-book", "fallback must restore older MOD");
    require(!mod.open(hand.data(), 5, dispatch, &host), "truncated bytecode accepted");
}
