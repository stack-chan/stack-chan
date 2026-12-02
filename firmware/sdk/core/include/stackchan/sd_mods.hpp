#pragma once
#include "mod.hpp"
#include "stackchan/sd_mods_abi.h"

namespace stackchan {
struct SdMods {
    static Result<uint32_t> count() { return detail::read<uint32_t>(SC_SD_MOD_COUNT); }
    static Result<Text> name(uint32_t index, char* buffer, uint32_t capacity) {
        sc_sd_mod_name row{};
        row.index = index;
        const auto status = detail::call(SC_SD_MOD_NAME, &row, sizeof(row));
        if (status.isErr())
            return Result<Text>::err(status.error());
        if (!buffer || row.length > SC_SD_MOD_NAME_MAX || row.length >= capacity)
            return Result<Text>::err(SC_LIMIT);
        detail::copy(buffer, row.bytes, row.length);
        buffer[row.length] = 0;
        return Result<Text>::ok({buffer, row.length});
    }
    static Status install(Text name) { return detail::text(SC_SD_MOD_INSTALL, name); }
    static Status close() { return detail::call(SC_SD_MOD_CLOSE); }
};
} // namespace stackchan
