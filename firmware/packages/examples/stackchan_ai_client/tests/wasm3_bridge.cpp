#include "mod_server_json.hpp"
#include "stackchan/mod_loader.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <vector>

namespace {
// Requests carry the operation and byte count. Replies carry the status and
// the updated buffer. UINT32_MAX marks the end of a lifecycle event.
void send(const void* data, size_t count) {
    if (count && std::fwrite(data, 1, count, stdout) != count)
        std::exit(1);
}

int32_t call(void*, uint32_t op, uint8_t* bytes, uint32_t size) {
    if (op == SC_SERVER_JSON_SELECT)
        return modServerJson(bytes, size);
    const uint32_t header[] = {op, size};
    send(header, sizeof(header));
    send(bytes, size);
    std::fflush(stdout);
    int32_t status{};
    if (std::fread(&status, sizeof(status), 1, stdin) != 1 ||
        (size && std::fread(bytes, 1, size, stdin) != size))
        std::exit(1);
    return status;
}
} // namespace

int main(int argc, char** argv) {
    if (argc != 2)
        return 1;
    std::ifstream input(argv[1], std::ios::binary);
    std::vector<uint8_t> package{std::istreambuf_iterator<char>(input), {}};
    constexpr size_t headerBytes = 20;
    if (package.size() <= headerBytes || std::memcmp(package.data(), "SCM1", 4))
        return 1;
    stackchan::mod_loader::Module module;
    uint32_t event{};
    while (std::fread(&event, sizeof(event), 1, stdin) == 1) {
        if (event == SC_LAUNCH &&
            !module.open(package.data() + headerBytes, package.size() - headerBytes, call, nullptr)) {
            std::fprintf(stderr, "wasm3 open: %s\n", module.error());
            return 1;
        }
        if (!module.event(event)) {
            std::fprintf(stderr, "wasm3 event %u: %s\n", event, module.error());
            return 1;
        }
        if (event == SC_CLOSE)
            module.close();
        const uint32_t done[] = {UINT32_MAX, 0};
        send(done, sizeof(done));
        std::fflush(stdout);
    }
    return std::ferror(stdin) ? 1 : 0;
}
