#include "esp_partition.h"
#include "esp_rom_crc.h"
#include "stackchan/mod_loader.hpp"
#include <algorithm>
#include <array>
#include <cstdio>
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
    const char* name{};
    const esp_partition_t* partition{};
    Header header{};
    unsigned index{};
    const char* reason{};
    bool empty{};
};
Slot inspect(const char* label, uint8_t subtype) {
    Slot slot;
    slot.name = label;
    slot.index = subtype - 0x40;
    slot.partition = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, static_cast<esp_partition_subtype_t>(subtype), label);
    if (!slot.partition) {
        slot.reason = "missing partition";
        return slot;
    }
    if (slot.partition->size < sizeof(Header) ||
        esp_partition_read(slot.partition, 0, &slot.header, sizeof(Header)) != ESP_OK) {
        slot.reason = "header read failed";
        return slot;
    }
    auto& h = slot.header;
    auto* raw = reinterpret_cast<const uint8_t*>(&h);
    slot.empty = std::all_of(raw, raw + sizeof(Header), [](uint8_t b) { return b == 0xff; });
    if (slot.empty)
        slot.reason = "empty";
    else if (std::memcmp(h.magic, "SCM1", 4) || !h.generation || !h.length ||
             h.length > slot.partition->size - sizeof(Header))
        slot.reason = "invalid package header";
    else if (h.headerChecksum != esp_rom_crc32_le(0, raw, 16))
        slot.reason = "header checksum";
    return slot;
}
}

Installed openInstalled(Module& module, Dispatch dispatch, void* context, StartCandidate start,
                        BootReport* report) {
    module.close();
    std::array slots{inspect("mod_a", 0x40), inspect("mod_b", 0x41)};
    if (report)
        *report = {};
    if (slots[0].reason || (!slots[1].reason && slots[1].header.generation > slots[0].header.generation))
        std::swap(slots[0], slots[1]);
    auto reject = [&](const Slot& slot, const char* why) {
        if (why != module.error())
            module.fail(why);
        if (report) {
            auto& text = report->reason[slot.index];
            std::snprintf(text.data(), text.size(), "%.*s", int(text.size() - 1), why);
        }
    };
    for (const auto& slot : slots) {
        if (slot.reason) {
            reject(slot, slot.reason);
            continue;
        }
        auto length = slot.header.length;
        auto* bytes = static_cast<uint8_t*>(std::malloc(length));
        if (!bytes) {
            reject(slot, "no memory for bytecode");
            continue;
        }
        const bool readable = esp_partition_read(slot.partition, sizeof(Header), bytes, length) == ESP_OK;
        if (!readable || esp_rom_crc32_le(0, bytes, length) != slot.header.checksum) {
            std::free(bytes);
            reject(slot, readable ? "payload checksum" : "payload read failed");
            continue;
        }
        const bool opened = module.open(bytes, length, dispatch, context);
        module.ownedBytes_ = bytes;
        const char* why =
            opened ? (start ? start(context, slot.name, slot.header.generation) : nullptr) : module.error();
        if (!why)
            return Installed::loaded;
        reject(slot, why);
        module.close();
    }
    return slots[0].empty && slots[1].empty ? Installed::empty : Installed::invalid;
}
}
