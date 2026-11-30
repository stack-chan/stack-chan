#pragma once
#include "../../stackchan-idf/sdk/include/stackchan/mod_abi.h"
#include "../../stackchan-idf/sdk/include/stackchan/sd_mods_abi.h"
#include <algorithm>
#include <cstdlib>
#include <cstring>

namespace stackchan {
class SdModMenu {
    struct Name {
        char bytes[SC_SD_MOD_NAME_MAX + 1];
    };
    Name* names_{};
    size_t count_{}, capacity_{};
    bool failed_{};
    bool append(const char* name) {
        if (count_ == capacity_) {
            const size_t next = capacity_ ? capacity_ * 2 : 8;
            if (next <= capacity_ || next > SIZE_MAX / sizeof(Name))
                return false;
            auto* updated = static_cast<Name*>(std::realloc(names_, next * sizeof(Name)));
            if (!updated)
                return false;
            names_ = updated;
            capacity_ = next;
        }
        const size_t length = strnlen(name, sizeof(Name));
        if (!length || length >= sizeof(Name))
            return false;
        std::memcpy(names_[count_++].bytes, name, length + 1);
        return true;
    }

  public:
    SdModMenu() = default;
    SdModMenu(const SdModMenu&) = delete;
    SdModMenu& operator=(const SdModMenu&) = delete;
    ~SdModMenu() { close(); }
    void close() {
        std::free(names_);
        names_ = nullptr;
        count_ = capacity_ = 0;
        failed_ = false;
    }
    template <class List> int32_t refresh(List list, uint32_t& count) {
        close();
        const auto result = list(this, [](void* context, const char* name) {
            auto& menu = *static_cast<SdModMenu*>(context);
            menu.failed_ = !menu.append(name);
            return !menu.failed_;
        });
        if (failed_ || result != SC_OK || count_ > UINT32_MAX) {
            const auto reason = failed_ || count_ > UINT32_MAX ? int32_t(SC_LIMIT) : result;
            close();
            return reason;
        }
        if (count_ > 1)
            std::sort(names_, names_ + count_,
                      [](const Name& a, const Name& b) { return std::strcmp(a.bytes, b.bytes) < 0; });
        count = static_cast<uint32_t>(count_);
        return SC_OK;
    }
    int32_t row(sc_sd_mod_name& row) const {
        if (row.index >= count_)
            return SC_INVALID;
        const char* name = names_[row.index].bytes;
        row.length = std::strlen(name);
        std::memcpy(row.bytes, name, row.length + 1);
        return SC_OK;
    }
    const char* selected(const uint8_t* bytes, size_t size) const {
        if (!bytes || !size || size > SC_SD_MOD_NAME_MAX)
            return nullptr;
        for (size_t i = 0; i < count_; ++i) {
            auto* name = names_[i].bytes;
            if (std::strlen(name) == size && !std::memcmp(name, bytes, size))
                return name;
        }
        return nullptr;
    }
};
} // namespace stackchan
