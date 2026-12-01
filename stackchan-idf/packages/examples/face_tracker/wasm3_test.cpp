#include "stackchan/mod_abi.h"
#include "stackchan/mod_loader.hpp"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>
struct Track {
    std::string wire =
        R"({"face": [{"x": 300, "y": 0, "w": 40, "h": 20}]}|{"face": [{"x": 390, "y": 100, "w": 40, "h": 20}]}|)";
    unsigned targets{};
    static int32_t call(void *self, uint32_t op, uint8_t *data, uint32_t size) {
        auto &t = *static_cast<Track *>(self);
        switch (op) {
        case SC_NETWORK:
            *reinterpret_cast<uint32_t *>(data) = 1;
            break;
        case SC_HTTP_OPEN:
            reinterpret_cast<sc_http_open *>(data)->status = 200;
            break;
        case SC_HTTP_READ: {
            uint32_t n = std::min<size_t>(t.wire.size(), size - 4);
            std::memcpy(data, &n, 4);
            std::memcpy(data + 4, t.wire.data(), n);
            t.wire.erase(0, n);
            break;
        }
        case SC_MOTION_LOOK_AT:
            ++t.targets;
            break;
        case SC_SCHEDULE:
        case SC_HTTP_CLOSE:
        case SC_MOTION_LOOK_AWAY:
            break;
        default:
            return SC_INVALID;
        }
        return SC_OK;
    }
};
int main(int argc, char **argv) {
    if (argc != 2)
        return 1;
    std::ifstream f(argv[1], std::ios::binary);
    std::vector<uint8_t> wasm{std::istreambuf_iterator<char>(f), {}};
    Track t;
    stackchan::mod_loader::Module m;
    if (wasm.size() < 20 || !m.open(wasm.data() + 20, wasm.size() - 20, Track::call, &t))
        return 1;
    for (int i = 0; i < 250 && t.targets < 2; ++i)
        if (!m.event(i ? 4 : 3)) {
            std::fprintf(stderr, "%s (%u targets)\n", m.error(), t.targets);
            return 1;
        }
    return t.targets != 2;
}
