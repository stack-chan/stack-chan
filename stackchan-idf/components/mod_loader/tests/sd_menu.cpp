#include "../../../../host/targets/esp_idf/sd_mod_manager.hpp"
#include "stackchan/sd_mods.hpp"
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace fs = std::filesystem;
using stackchan::SdMods;
static unsigned restarts;
void esp_restart() {
    ++restarts;
}
extern "C" int32_t stackchan_call(uint32_t op, void* data, uint32_t size) {
    return stackchan::sd_mods::call(op, static_cast<uint8_t*>(data), size, 0, 1);
}
namespace {
class CardDirectory {
    fs::path old_ = fs::current_path();
    char path_[32] = "/tmp/sc-sd-XXXXXX";

  public:
    CardDirectory() {
        if (!mkdtemp(path_))
            throw std::runtime_error("Cannot create SD fixture");
        fs::current_path(path_);
    }
    ~CardDirectory() {
        fs::current_path(old_);
        fs::remove_all(path_);
    }
};
} // namespace
void testSdMenu(const std::vector<uint8_t>& voice) {
    CardDirectory card;
    if (SdMods::count().isOk())
        throw std::runtime_error("Missing SD directory was listed");
    fs::create_directory("mods");
    auto empty = SdMods::count();
    if (empty.isErr() || empty.value())
        throw std::runtime_error("Empty SD directory did not open");
    std::ofstream("mods/z.scmod") << "invalid";
    std::ofstream("mods/A.scmod", std::ios::binary)
        .write(reinterpret_cast<const char*>(voice.data()), voice.size());
    std::ofstream("mods/example.txt") << "ignore";
    fs::create_directory("mods/directory.scmod");
    const auto count = SdMods::count();
    char buffer[SC_SD_MOD_NAME_MAX + 1]{};
    const auto first = SdMods::name(0, buffer, sizeof(buffer));
    if (count.isErr() || count.value() != 2 || first.isErr() || std::string_view(buffer) != "A.scmod" ||
        SdMods::name(0, buffer, 2).isOk() || SdMods::name(2, buffer, sizeof(buffer)).isOk())
        throw std::runtime_error("SD list or filename buffer mismatch");
    if (SdMods::install("z.scmod").error() != SC_INVALID || SdMods::install("../A.scmod").isOk() || restarts)
        throw std::runtime_error("Rejected SD selection restarted the host");
    if (SdMods::close().isErr() || SdMods::install("A.scmod").isOk() ||
        SdMods::name(0, buffer, sizeof(buffer)).isOk())
        throw std::runtime_error("Closed SD list kept its selection");
    if (SdMods::count().isErr())
        throw std::runtime_error("Cannot refresh SD list");
    fs::rename("mods", "removed");
    if (SdMods::count().isOk() || SdMods::name(0, buffer, sizeof(buffer)).isOk() ||
        SdMods::install("A.scmod").isOk())
        throw std::runtime_error("Card removal left an old selection accessible");
    fs::rename("removed", "mods");
    if (SdMods::count().isErr() || SdMods::install("A.scmod").isErr() || restarts != 1)
        throw std::runtime_error("Verified MOD installation did not restart once");
    SdMods::close();
}
