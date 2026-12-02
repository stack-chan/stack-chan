#pragma once
#include <stddef.h>
#include <stdint.h>

namespace stackchan::timezone {
struct Preset {
    const char* id;
    const char* label;
    int minutes;
};
inline constexpr Preset cities[]{
    {"honolulu", "timezone.city.honolulu", -600}, {"los-angeles", "timezone.city.losAngeles", -480},
    {"denver", "timezone.city.denver", -420},     {"chicago", "timezone.city.chicago", -360},
    {"new-york", "timezone.city.newYork", -300},  {"sao-paulo", "timezone.city.saoPaulo", -180},
    {"london", "timezone.city.london", 0},        {"paris", "timezone.city.paris", 60},
    {"cairo", "timezone.city.cairo", 120},        {"moscow", "timezone.city.moscow", 180},
    {"dubai", "timezone.city.dubai", 240},        {"delhi", "timezone.city.delhi", 330},
    {"bangkok", "timezone.city.bangkok", 420},    {"beijing", "timezone.city.beijing", 480},
    {"tokyo", "timezone.city.tokyo", 540},        {"sydney", "timezone.city.sydney", 600},
    {"auckland", "timezone.city.auckland", 720},
};
inline constexpr unsigned count = sizeof(cities) / sizeof(cities[0]);
inline constexpr unsigned tokyo = 14;
constexpr unsigned index(const char* data, size_t length) {
    for (unsigned i = 0; i < count; ++i) {
        const auto* id = cities[i].id;
        size_t n = 0;
        while (n < length && id[n] && data[n] == id[n])
            ++n;
        if (n == length && !id[n])
            return i;
    }
    return tokyo;
}

struct Clock {
    int hour, minute;
};
constexpr Clock clock(int64_t utc, int offset) {
    if (utc < 1577836800)
        return {-1, -1};
    const int local = (int(utc / 60 % 1440) + offset + 1440) % 1440;
    return {local / 60, local % 60};
}

inline void offsetText(int minutes, char (&out)[10]) {
    const unsigned absolute = unsigned(minutes < 0 ? -minutes : minutes);
    unsigned hour = absolute / 60, minute = absolute % 60;
    const char text[]{'U',
                      'T',
                      'C',
                      minutes < 0 ? '-' : '+',
                      char('0' + hour / 10),
                      char('0' + hour % 10),
                      ':',
                      char('0' + minute / 10),
                      char('0' + minute % 10),
                      0};
    for (unsigned i = 0; i < sizeof(text); ++i)
        out[i] = text[i];
}
} // namespace stackchan::timezone
