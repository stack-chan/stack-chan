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
size_t corruptWriteAt = capacity;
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
int esp_partition_write(const esp_partition_t* p, size_t offset, const void* data, size_t size) {
    if (offset > capacity || size > capacity - offset) return -1;
    auto& bytes = flash[p - slots.data()];
    std::memcpy(bytes.data() + offset, data, size);
    if (size && offset == corruptWriteAt) bytes[offset] ^= 1;
    return ESP_OK;
}
int esp_partition_erase_range(const esp_partition_t* p, size_t offset, size_t size) {
    if (offset != 0 || size != capacity) return -1;
    std::fill(flash[p - slots.data()].begin(), flash[p - slots.data()].end(), 255);
    return ESP_OK;
}
#if TEST_SD_MENU
void testSdMenu(const std::vector<uint8_t>&);
#endif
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
    const auto before = flash;
    auto rejected = voice;
    rejected.back() ^= 1;
    if (installArchive(0, 1, rejected.data(), rejected.size()) != InstallResult::rejected ||
        installArchive(0, 2, voice.data(), voice.size()) != InstallResult::rejected || flash != before)
        throw std::runtime_error("Invalid input touched flash");
    store(1, voice, UINT32_MAX);
    const auto saturated = flash;
    if (installArchive(0, 1, voice.data(), voice.size()) != InstallResult::rejected || flash != saturated)
        throw std::runtime_error("Exhausted generation counter changed a slot");
    flash = before;
    corruptWriteAt = 20;
    if (installArchive(0, 1, voice.data(), voice.size()) != InstallResult::io || flash[0] != before[0] || flash[1][0] != 255)
        throw std::runtime_error("Damaged payload was published");
    expect(Installed::loaded);
    corruptWriteAt = 0;
    if (installArchive(0, 1, voice.data(), voice.size()) != InstallResult::io || flash[0] != before[0])
        throw std::runtime_error("Damaged commit header was accepted");
    expect(Installed::loaded);
    corruptWriteAt = capacity;
#if TEST_SD_MENU
    testSdMenu(voice);
#else
    if (installArchive(0, 1, voice.data(), voice.size()) != InstallResult::installed)
        throw std::runtime_error("Install did not complete");
#endif
    if (flash[0] != before[0] || flash[1][12] != 2)
        throw std::runtime_error("Install did not preserve active slot");
    auto requireNewSlot = [](void*, const char* slot, uint32_t generation) -> const char* {
        return !std::strcmp(slot, "mod_b") && generation == 2 ? nullptr : "expected new MOD";
    };
    if (openInstalled(module, call, ctx, requireNewSlot) != Installed::loaded)
        throw std::runtime_error("Freshly installed MOD did not boot from slot B");
    store(1, voice, 2);
    expect(Installed::loaded);
    flash[1][25] ^= 1;
    expect(Installed::loaded);
    if (!module.event(0) || !module.event(3) || !module.event(1)) throw std::runtime_error(module.error());
    flash[0][25] ^= 1;
    expect(Installed::invalid);
}
