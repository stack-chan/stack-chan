#pragma once
#include "stackchan/thumbnail_image.hpp"

namespace stackchan::thumbnail {
struct Input {
    void* context;
    int (*read)(void*, uint8_t*, unsigned);
    bool (*cancelled)(void*);
};
bool decode(Input, Image&);
} // namespace stackchan::thumbnail
