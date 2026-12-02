#pragma once
#include <cstdint>

struct FontSample {
    const char* text;
    unsigned width, height;
    uint16_t rows[14];
};
// Reference pixels rasterized from k8x12.ttf (1-bit, 12px) and StackchanCJK-Regular.ttf (alpha >= 80).
constexpr FontSample fontSamples[] = {
    {"A", 4, 12, {0, 4, 10, 10, 10, 10, 14, 10, 10, 10, 0, 0}},
    {"5", 4, 12, {0, 14, 8, 8, 12, 10, 2, 10, 10, 4, 0, 0}},
    {"あ", 8, 12, {0, 32, 124, 32, 40, 60, 106, 170, 178, 100, 0, 0}},
    {"日", 8, 12, {126, 66, 66, 66, 66, 126, 66, 66, 66, 66, 126, 0}},
    {"设", 12, 14, {0, 0, 1596, 804, 100, 1607, 1728, 766, 578, 548, 920, 828, 199, 0}},
};
