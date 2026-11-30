#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <new>

namespace stackchan::voice {
// Slots remain borrowed by M5Unified while they are in its two-entry playback queue.
class PlaybackBuffer {
public:
    struct Block { const int16_t* samples; size_t count; };
    bool open(size_t samples) {
        if (!samples) return false;
        slots_ = std::min(samples, lengths_.size());
        width_ = samples / slots_;
        storage_.reset(new (std::nothrow) int16_t[slots_ * width_]);
        head_ = pending_ = tail_ = partial_ = 0;
        return bool(storage_);
    }

    size_t append(const int16_t* data, size_t count) {
        size_t written = 0;
        while (tail_ - head_ < slots_ && written < count) {
            const size_t n = std::min(width_ - partial_, count - written);
            std::memcpy(&storage_[slot(tail_) * width_ + partial_], data + written, n * sizeof(int16_t));
            partial_ += n;
            written += n;
            if (partial_ == width_) seal();
        }
        return written;
    }

    void seal() {
        if (partial_) {
            lengths_[slot(tail_)] = partial_;
            ++tail_;
            partial_ = 0;
        }
    }
    bool prefilled() const { return tail_ - head_ >= (slots_ + 1) / 2; }
    bool drained() const { return head_ == tail_ && !partial_; }
    size_t ready() const { return tail_ - pending_; }
    size_t borrowed() const { return pending_ - head_; }
    Block next() const { return {&storage_[slot(pending_) * width_], lengths_[slot(pending_)]}; }
    void submitted() { ++pending_; }
    void retire(size_t stillPlaying) {
        if (stillPlaying <= borrowed()) head_ = pending_ - stillPlaying;
    }
    void close() { storage_.reset(); }

private:
    size_t slot(size_t sequence) const { return sequence % slots_; }
    std::array<size_t, 8> lengths_{};
    std::unique_ptr<int16_t[]> storage_;
    size_t slots_{}, width_{}, head_{}, pending_{}, tail_{}, partial_{};
};
}
