#pragma once
#include <cstdint>
namespace stackchan::http {
inline int remainingMs(int64_t endUs, int64_t nowUs) {
    return nowUs >= endUs ? 0 : int((endUs - nowUs + 999) / 1000);
}
} // namespace stackchan::http
