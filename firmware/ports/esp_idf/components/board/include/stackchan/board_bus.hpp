#pragma once
#include <mutex>

namespace stackchan::board {
inline std::mutex& spiBus() {
    static std::mutex mutex;
    return mutex;
}

inline std::mutex& i2cBus() {
    static std::mutex mutex;
    return mutex;
}
} // namespace stackchan::board
