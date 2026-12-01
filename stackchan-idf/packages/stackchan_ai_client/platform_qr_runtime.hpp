#pragma once
#include <stddef.h>

extern "C" void* memcpy(void*, const void*, size_t);
extern "C" void* memmove(void*, const void*, size_t);
extern "C" void* memset(void*, int, size_t);

namespace hub::qr_runtime {
inline size_t length(const char* text) {
    size_t n = 0;
    while (text[n])
        ++n;
    return n;
}
inline const char* find(const char* text, int ch) {
    while (*text && *text != ch)
        ++text;
    return *text == ch ? text : nullptr;
}
template <class T> constexpr T magnitude(T value) {
    return value < 0 ? -value : value;
}
} // namespace hub::qr_runtime
#define strlen hub::qr_runtime::length
#define strchr hub::qr_runtime::find
#define abs hub::qr_runtime::magnitude
#define labs hub::qr_runtime::magnitude
#define assert(condition) ((condition) ? (void)0 : __builtin_trap())
