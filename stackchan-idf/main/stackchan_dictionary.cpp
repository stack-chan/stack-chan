#include "aqk2r.h"
#include "../sdk/include/stackchan/koe_abi.h"
#include "../sdk/include/stackchan/mod_abi.h"
#include <cstdlib>
#include <cstring>

#ifdef ESP_PLATFORM
#include <esp_partition.h>
#include <esp_heap_caps.h>
static const esp_partition_t* dictionary;
#else
#include <cstdio>
static std::FILE* dictionary;
#endif

extern "C" size_t aqdic_open() {
#ifdef ESP_PLATFORM
    dictionary = esp_partition_find_first(ESP_PARTITION_TYPE_DATA,
        static_cast<esp_partition_subtype_t>(0x42), "voice_dict");
    return dictionary ? 4u : 0u;
#else
    dictionary = std::fopen(STACKCHAN_TEST_DICTIONARY, "rb");
    return dictionary ? 4u : 0u;
#endif
}
extern "C" size_t aqdic_read(size_t pos, size_t size, void* out) {
    if (pos < 4u) return 0;
    size_t offset = pos - 4u;
#ifdef ESP_PLATFORM
    if (!dictionary || offset > dictionary->size || size > dictionary->size - offset) return 0;
    return esp_partition_read(dictionary, offset, out, size) == ESP_OK ? size : 0;
#else
    if (!dictionary || std::fseek(dictionary, static_cast<long>(offset), SEEK_SET) != 0) return 0;
    return std::fread(out, 1, size, dictionary);
#endif
}
extern "C" void aqdic_close() {
#ifndef ESP_PLATFORM
    if (dictionary) std::fclose(dictionary);
#endif
    dictionary = nullptr;
}

// The installed MOD event loop serializes conversions; aqk2r owns global state.
int32_t stackchan_text_to_koe(const uint8_t* text, size_t size, uint8_t* koe, size_t capacity) {
    if (!size || size > SC_KOE_MAX_TEXT || std::memchr(text, 0, size)) return SC_INVALID;
    const size_t bytes = SIZE_AQK2R_MIN_WORK_BUF + size + 1;
#ifdef ESP_PLATFORM
    auto* work = static_cast<uint8_t*>(heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
#else
    auto* work = static_cast<uint8_t*>(std::malloc(bytes));
#endif
    if (!work) return SC_LIMIT;
    auto* input = reinterpret_cast<char*>(work + SIZE_AQK2R_MIN_WORK_BUF);
    std::memcpy(input, text, size);
    input[size] = 0;
    auto error = CAqK2R_Create(work, SIZE_AQK2R_MIN_WORK_BUF);
    if (!error) error = CAqK2R_Convert(input, reinterpret_cast<char*>(koe), capacity);
    CAqK2R_Release();
    std::free(work);
    if (error == AQK2R_ERR_OUTPUT) return SC_LIMIT;
    if (error == AQK2R_ERR_UNREADABLE) return SC_INVALID;
    return error ? SC_IO : SC_OK;
}
