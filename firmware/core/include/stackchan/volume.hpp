#pragma once
#include <stdint.h>

namespace stackchan::volume {
constexpr int defaultPercent = 50;
constexpr int coreS3DefaultPercent = 10;
inline int percent(const char* value, unsigned size, int fallback = defaultPercent) {
    unsigned i = 0;
    auto space = [](char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; };
    while (i < size && space(value[i]))
        ++i;
    bool negative = i < size && value[i] == '-';
    if (i < size && (value[i] == '+' || negative))
        ++i;
    double n = 0, place = 1;
    bool digit = false, decimal = false;
    for (; i < size; ++i) {
        char c = value[i];
        if (c == '.' && !decimal) {
            decimal = true;
            continue;
        }
        if (c < '0' || c > '9')
            break;
        digit = true;
        if (decimal) {
            place *= 0.1;
            n += (c - '0') * place;
        } else
            n = n * 10 + (c - '0');
    }
    if (!digit)
        return fallback;
    if (i < size && (value[i] == 'e' || value[i] == 'E')) {
        ++i;
        bool minus = i < size && value[i] == '-';
        if (i < size && (value[i] == '+' || minus))
            ++i;
        unsigned start = i, exponent = 0;
        while (i < size && value[i] >= '0' && value[i] <= '9') {
            if (exponent < 99)
                exponent = exponent * 10 + unsigned(value[i] - '0');
            ++i;
        }
        if (i == start)
            return fallback;
        for (unsigned j = 0; j < exponent && j < 99; ++j)
            n *= minus ? 0.1 : 10.;
    }
    while (i < size && space(value[i]))
        ++i;
    if (i != size)
        return fallback;
    if (negative)
        return 0;
    if (n >= 1)
        return 100;
    return int(n * 100 + 0.500000000001);
}
inline unsigned format(unsigned percent, char (&out)[5]) {
    out[0] = percent == 100 ? '1' : '0';
    if (percent == 0 || percent == 100) {
        out[1] = 0;
        return 1;
    }
    out[1] = '.';
    out[2] = char('0' + percent / 10);
    if (percent % 10 == 0) {
        out[3] = 0;
        return 3;
    }
    out[3] = char('0' + percent % 10);
    out[4] = 0;
    return 4;
}
inline uint8_t gain(uint8_t requested, int percent) {
    return uint8_t((unsigned(requested) * percent + 50) / 100);
}
} // namespace stackchan::volume
