#pragma once
#include "stackchan/mod.hpp"

#ifndef STACKCHAN_PATH_MAX_MS
#define STACKCHAN_PATH_MAX_MS 90000
#endif
#ifndef STACKCHAN_PATH_VOLUME
#define STACKCHAN_PATH_VOLUME 0.25
#endif

namespace voice_path {
constexpr uint32_t maxMs = STACKCHAN_PATH_MAX_MS < 1000     ? 1000
                           : STACKCHAN_PATH_MAX_MS > 300000 ? 300000
                                                            : STACKCHAN_PATH_MAX_MS;
constexpr float volume = STACKCHAN_PATH_VOLUME;
static_assert(volume >= 0 && volume <= 1);
constexpr sc_budget mediaBudget{2000, 128 * 1024};
} // namespace voice_path
