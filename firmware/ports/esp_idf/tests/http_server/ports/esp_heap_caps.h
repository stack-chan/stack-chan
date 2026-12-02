#pragma once
#include <cstdlib>
constexpr auto MALLOC_CAP_SPIRAM = 1, MALLOC_CAP_8BIT = 2;
inline unsigned serverAllocations{};
inline void* heap_caps_malloc(size_t bytes, int) {
    void* p = std::malloc(bytes);
    if (p)
        ++serverAllocations;
    return p;
}
inline void heap_caps_free(void* p) {
    std::free(p);
    --serverAllocations;
}
