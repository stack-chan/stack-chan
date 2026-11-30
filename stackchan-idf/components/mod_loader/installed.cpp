#include "stackchan/mod_loader.hpp"
#include "esp_partition.h"
#include "esp_rom_crc.h"
#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>

namespace stackchan::mod_loader {
namespace {
struct Header {
    char magic[4];
    uint32_t length, checksum, generation, headerChecksum;
};
static_assert(sizeof(Header) == 20);
struct Slot {
    const esp_partition_t* partition{};
    Header header{};
    bool empty = false;
    bool valid = false;
};
Slot inspect(const char* label, uint8_t subtype) {
    Slot slot;
    slot.partition = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, static_cast<esp_partition_subtype_t>(subtype), label);
    if (!slot.partition || esp_partition_read(slot.partition, 0, &slot.header, sizeof(Header)) != ESP_OK)
        return slot;
    auto& h = slot.header;
    auto* raw = reinterpret_cast<const uint8_t*>(&h);
    slot.empty = std::all_of(raw, raw + sizeof(Header), [](uint8_t b) { return b == 0xff; });
    slot.valid = !std::memcmp(h.magic, "SCM1", 4) && h.generation != 0 &&
                 h.length && h.length <= slot.partition->size - sizeof(Header) &&
                 h.headerChecksum == esp_rom_crc32_le(0, raw, 16);
    return slot;
}
}

Installed openInstalled(Module& module, Dispatch dispatch, void* context) {
    module.close();
    std::array slots{inspect("mod_a", 0x40), inspect("mod_b", 0x41)};
    if (slots[0].empty && slots[1].empty) return Installed::empty;
    if (!slots[0].valid || (slots[1].valid && slots[1].header.generation > slots[0].header.generation))
        std::swap(slots[0], slots[1]);
    module.fail("missing MOD partition or invalid package header");
    for (const auto& slot : slots) {
        if (!slot.valid) continue;
        auto length = slot.header.length;
        auto* bytes = static_cast<uint8_t*>(std::malloc(length));
        if (!bytes) {
            module.fail("cannot allocate MOD bytecode");
            continue;
        }
        if (esp_partition_read(slot.partition, sizeof(Header), bytes, length) != ESP_OK ||
            esp_rom_crc32_le(0, bytes, length) != slot.header.checksum) {
            std::free(bytes);
            module.fail("invalid MOD package checksum");
            continue;
        }
        bool ready = module.open(bytes, length, dispatch, context);
        module.ownedBytes_ = bytes;
        if (ready) return Installed::loaded;
        module.close();
    }
    return Installed::invalid;
}
}
