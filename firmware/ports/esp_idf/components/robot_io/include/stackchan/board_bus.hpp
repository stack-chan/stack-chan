#pragma once
#include <mutex>

namespace stackchan::board {
inline std::mutex& peripheralBus() {
    static std::mutex mutex;
    return mutex;
}
}
