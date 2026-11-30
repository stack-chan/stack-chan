#include "stackchan/mod_loader.hpp"
#include "esp_partition.h"
#include "esp_rom_crc.h"
#include <algorithm>
#include <array>
#include <cstring>
#include <stdexcept>
#include <vector>

namespace {
constexpr size_t capacity = 512 * 1024;
std::array<esp_partition_t, 2> slots{{{capacity}, {capacity}}};
std::array<std::vector<uint8_t>, 2> flash{
    std::vector<uint8_t>(capacity, 255), std::vector<uint8_t>(capacity, 255)
};
}

const esp_partition_t* esp_partition_find_first(int, uint8_t subtype, const char* name) {
    if (subtype == 0x40 && !std::strcmp(name, "mod_a")) return &slots[0];
    if (subtype == 0x41 && !std::strcmp(name, "mod_b")) return &slots[1];
    return nullptr;
}
int esp_partition_read(const esp_partition_t* p, size_t offset, void* dst, size_t size) {
    if (offset + size > capacity) return -1;
    std::memcpy(dst, flash[p - slots.data()].data() + offset, size);
    return ESP_OK;
}
void testSlots(std::vector<uint8_t> hand, std::vector<uint8_t> voice,
               stackchan::mod_loader::Dispatch call, void* ctx) {
    using namespace stackchan::mod_loader;
    Module module;
    auto expect = [&](Installed result) {
        if (openInstalled(module, call, ctx) != result)
            throw std::runtime_error(module.error());
    };
    auto store = [&](size_t slot, std::vector<uint8_t> bytes, uint32_t gen) {
        std::memcpy(bytes.data()+12, &gen, 4);
        uint32_t crc = esp_rom_crc32_le(0, bytes.data(), 16);
        std::memcpy(bytes.data()+16, &crc, 4);
        std::copy(bytes.begin(), bytes.end(), flash[slot].begin());
    };
    expect(Installed::empty);
    store(0, hand, 1);
    expect(Installed::loaded);
    store(1, voice, 2);
    expect(Installed::loaded);
    flash[1][25] ^= 1;
    expect(Installed::loaded);
    if (!module.event(0) || !module.event(3) || !module.event(1)) throw std::runtime_error(module.error());
    flash[0][25] ^= 1;
    expect(Installed::invalid);
}
