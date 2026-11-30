#include "../../runtime/mod_slots.hpp"
#include "esp_partition.h"
#include "esp_rom_crc.h"

namespace stackchan::mod_loader {
static SlotReader findSlot(const char* label, uint8_t subtype) {
    // partitions.csv defines the custom data subtypes 0x40 and 0x41 outside ESP-IDF's named constants.
    // NOLINTNEXTLINE(clang-analyzer-optin.core.EnumCastOutOfRange)
    const auto custom = static_cast<esp_partition_subtype_t>(subtype);
    const auto* partition = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, custom, label);
    return {partition, partition ? partition->size : 0,
            [](const void* handle, size_t offset, uint8_t* bytes, size_t length) {
                return esp_partition_read(static_cast<const esp_partition_t*>(handle), offset, bytes,
                                          length) == ESP_OK;
            }};
}
Installed openInstalled(Module& module, Dispatch dispatch, void* context, StartCandidate start,
                        BootReport* report) {
    const SlotReader slots[]{findSlot("mod_a", 0x40), findSlot("mod_b", 0x41)};
    return loadSlots(module, dispatch, context, start, report, slots,
                     [](const uint8_t* data, size_t length) { return esp_rom_crc32_le(0, data, length); });
}
} // namespace stackchan::mod_loader
