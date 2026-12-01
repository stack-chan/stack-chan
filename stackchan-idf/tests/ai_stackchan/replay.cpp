#include "../../../host/runtime/responses_model_host.hpp"
#include "stackchan/mod_loader.hpp"
#include <cstdint>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

static bool word(uint32_t& n) {
    return bool(std::cin.read(reinterpret_cast<char*>(&n), sizeof(n)));
}
static uint32_t last;
static int32_t call(void*, uint32_t op, uint8_t* data, uint32_t n) {
    last = op;
    uint32_t expected{}, size{}, result{};
    std::vector<uint8_t> actual;
    int rc = 0;
    if (op == SC_MODEL_ENCODE || op == SC_MODEL_DECODE) {
        rc = op == SC_MODEL_ENCODE ? stackchan::responses::encodeModel(data, n)
                                   : stackchan::responses::decodeModel(data, n);
        if (rc > 0)
            actual.assign(data + 4, data + 4 + rc);
    }
    if (!word(expected) || expected != op || !word(size) || size != n || !word(result) ||
        !std::cin.read(reinterpret_cast<char*>(data), n)) {
        std::cerr << "Differing host call " << op << " vs " << expected << '\n';
        std::exit(1);
    }
    if ((op == SC_MODEL_ENCODE || op == SC_MODEL_DECODE) &&
        (rc != int32_t(result) ||
         (!actual.empty() && std::memcmp(actual.data(), data + 4, actual.size()) != 0))) {
        std::cerr << "Differing Responses transform " << op << '\n';
        std::exit(1);
    }
    return int32_t(result);
}
int main(int argc, char** argv) {
    if (argc != 2)
        return 1;
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
#endif
    std::ifstream file(argv[1], std::ios::binary);
    std::vector<uint8_t> image{std::istreambuf_iterator<char>(file), {}};
    stackchan::mod_loader::Module guest;
    if (image.size() < 20 || !guest.open(image.data() + 20, image.size() - 20, call, nullptr))
        return 1;
    uint32_t marker{}, event{}, number = 0;
    while (word(marker)) {
        ++number;
        uint32_t expected = 0;
        if ((marker != UINT32_MAX && marker != UINT32_MAX - 1) || !word(event) ||
            (marker == UINT32_MAX - 1 && !word(expected)))
            return 1;
        const bool ok = guest.event(event);
        const std::string error =
            "MOD event " + std::to_string(event) + " returned " + std::to_string(int32_t(expected));
        if (ok != (expected == 0) || (!ok && error != guest.error())) {
            std::cerr << "Event " << number << " kind " << event << ", last host call " << last
                      << " failed: " << guest.error() << '\n';
            return 1;
        }
    }
    return 0;
}
