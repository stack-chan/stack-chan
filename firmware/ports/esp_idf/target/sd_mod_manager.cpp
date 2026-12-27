#include "sd_mod_manager.hpp"
#include "../../../runtime/sd_mod_menu.hpp"
#include "stackchan/mod_loader.hpp"
#include "stackchan_sd_card.hpp"
#include <esp_heap_caps.h>
#include <esp_system.h>
#include <memory>

namespace stackchan::sd_mods {
static SdModMenu menu;
void close() {
    menu.close();
}
static sc_status status(sd_card::Result result) {
    switch (result) {
    case sd_card::Result::ok:
        return SC_OK;
    case sd_card::Result::invalid:
        return SC_INVALID;
    case sd_card::Result::tooLarge:
        return SC_LIMIT;
    case sd_card::Result::io:
        return SC_IO;
    default:
        return SC_UNAVAILABLE;
    }
}
int32_t call(uint32_t op, uint8_t* data, uint32_t size, unsigned activeSlot, uint32_t generation) {
    if (op == SC_SD_MOD_CLOSE && !size) {
        close();
        return SC_OK;
    }
    if (!data)
        return SC_INVALID;
    if (op == SC_SD_MOD_COUNT && size == sizeof(uint32_t)) {
        uint32_t count{};
        auto result = menu.refresh(
            [](void* ctx, sd_card::Entry entry) -> int32_t { return status(sd_card::list(ctx, entry)); },
            count);
        std::memcpy(data, &count, size);
        return result;
    }
    if (op == SC_SD_MOD_NAME && size == sizeof(sc_sd_mod_name)) {
        sc_sd_mod_name row{};
        std::memcpy(&row.index, data, sizeof(row.index));
        const auto result = menu.row(row);
        if (result == SC_OK)
            std::memcpy(data, &row, size);
        return result;
    }
    if (op != SC_SD_MOD_INSTALL)
        return SC_INVALID;
    const char* name = menu.selected(data, size);
    if (!name || !generation)
        return SC_INVALID;
    const auto capacity = mod_loader::inactiveSlotSize(activeSlot);
    if (!capacity)
        return SC_UNAVAILABLE;
    std::unique_ptr<uint8_t, decltype(&heap_caps_free)> archive(
        static_cast<uint8_t*>(heap_caps_malloc(capacity, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)),
        heap_caps_free);
    if (!archive)
        return SC_LIMIT;
    size_t used{};
    const auto result = sd_card::read(name, archive.get(), capacity, used);
    if (result != sd_card::Result::ok)
        return result == sd_card::Result::io ? SC_UNAVAILABLE : status(result);
    const auto installed = mod_loader::installArchive(activeSlot, generation, archive.get(), used);
    if (installed == mod_loader::InstallResult::rejected)
        return SC_INVALID;
    if (installed == mod_loader::InstallResult::io)
        return SC_IO;
    esp_restart();
    return SC_OK;
}
} // namespace stackchan::sd_mods
