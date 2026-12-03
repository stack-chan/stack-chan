#pragma once
#include <cstdlib>
enum { MALLOC_CAP_SPIRAM = 1, MALLOC_CAP_8BIT = 2 };
inline void* heap_caps_malloc(size_t bytes, unsigned) {
    return std::malloc(bytes);
}
inline void* heap_caps_realloc(void* allocation, size_t bytes, unsigned) {
    return std::realloc(allocation, bytes);
}
inline void heap_caps_free(void* allocation) {
    std::free(allocation);
}
