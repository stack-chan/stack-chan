#include <stddef.h>
#include <stdint.h>

// Clang may lower aggregate initialization and copies to these calls even in
// freestanding C++. They live in the guest so host pointers cannot cross the ABI.
extern "C" void* memcpy(void* destination, const void* source, size_t n) {
    auto* dst = static_cast<unsigned char*>(destination);
    auto* src = static_cast<const unsigned char*>(source);
    for (size_t i=0; i<n; ++i) dst[i] = src[i];
    return destination;
}

extern "C" void* memmove(void* destination, const void* source, size_t n) {
    auto* dst = static_cast<unsigned char*>(destination);
    auto* src = static_cast<const unsigned char*>(source);
    if (reinterpret_cast<uintptr_t>(dst) <= reinterpret_cast<uintptr_t>(src)) {
        for (size_t i=0; i<n; ++i) dst[i] = src[i];
    } else {
        while (n) { --n; dst[n] = src[n]; }
    }
    return destination;
}

extern "C" void* memset(void* destination, int value, size_t n) {
    auto* dst = static_cast<unsigned char*>(destination);
    for (size_t i=0; i<n; ++i) dst[i] = static_cast<unsigned char>(value);
    return destination;
}

extern "C" int memcmp(const void* left, const void* right, size_t n) {
    auto* a = static_cast<const unsigned char*>(left);
    auto* b = static_cast<const unsigned char*>(right);
    for (size_t i=0; i<n; ++i) {
        if (a[i] != b[i]) return int(a[i]) - int(b[i]);
    }
    return 0;
}
