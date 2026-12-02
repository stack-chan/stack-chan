#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <mutex>

namespace stackchan::voice {
class CaptureSequence {
public:
    void configure(size_t width) { width_ = std::clamp<size_t>(width, 1, maxWidth); }

    void completed(const void* end, uint64_t timestamp) {
        std::lock_guard lock(stampsMutex_);
        for (size_t i = 0; i < blocks_.size(); ++i)
            if (end == blocks_[i].data() + width_) stamps_[i] = timestamp;
    }

    template<class Record>
    bool read(int16_t* samples, size_t count, Record record) {
        if (!count) return true;
        if (!started_) {
            if (!record(blocks_[0].data(), width_) || !record(blocks_[1].data(), width_)) return false;
            started_ = true;
        }
        while (count) {
            if (!left_) {
                // The third accepted request retires the oldest of two borrowed destinations.
                if (!record(blocks_[(index_ + 2) % 3].data(), width_)) return false;
                left_ = width_;
            }
            const size_t n = std::min(left_, count);
            std::copy_n(blocks_[index_].data() + width_ - left_, n, samples);
            left_ -= n;
            {
                std::lock_guard lock(stampsMutex_);
                endUs_ = stamps_[index_];
            }
            trailing_ = left_;
            if (!left_) index_ = (index_ + 1) % 3;
            samples += n;
            count -= n;
        }
        return true;
    }
    uint64_t endUs(uint32_t rate) const {
        const auto trailingUs = trailing_ * 1000000ULL / rate;
        return endUs_ > trailingUs ? endUs_ - trailingUs : 0;
    }
    void reset() {
        started_ = false;
        index_ = left_ = trailing_ = endUs_ = 0;
        stamps_.fill(0);
    }
private:
    static constexpr size_t maxWidth = 320;
    std::array<std::array<int16_t, maxWidth + 1>, 3> blocks_{};
    std::array<uint64_t, 3> stamps_{};
    std::mutex stampsMutex_;
    size_t width_ = 160, index_ = 0, left_ = 0, trailing_ = 0;
    uint64_t endUs_ = 0;
    bool started_ = false;
};
}
