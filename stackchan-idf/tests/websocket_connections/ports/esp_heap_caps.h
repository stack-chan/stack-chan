#pragma once
#include <cstdlib>
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
inline unsigned allocations;
inline bool failNextAllocation;
inline void* heap_caps_malloc(size_t size, int) {
    if (failNextAllocation) {
        failNextAllocation = false;
        return nullptr;
    }
    auto* p = std::malloc(size);
    if (p)
        ++allocations;
    return p;
}
inline void heap_caps_free(void* p) {
    --allocations;
    std::free(p);
}
