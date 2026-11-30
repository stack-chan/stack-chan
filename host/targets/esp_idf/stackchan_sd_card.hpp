#pragma once
#include <cstddef>
#include <cstdint>

namespace stackchan::sd_card {
enum class Result : uint8_t { ok, unavailable, missing, invalid, tooLarge, io };
using Entry = bool (*)(void*, const char*);
Result list(void* context, Entry entry);
Result read(const char* name, uint8_t* output, size_t capacity, size_t& used);
} // namespace stackchan::sd_card
