#pragma once
#include "stackchan/audio_runtime.hpp"

#include <utility>
#include <vector>

namespace stackchan::voice::test {
struct Runtime : AudioRuntime {
    std::vector<bool> enabled;
    float volume = -1;
    int leases = 0;
    LevelListener level;
    Status acquire(MediaBudget, LevelListener notify = {}) override {
        level = std::move(notify);
        ++leases;
        return success();
    }
    Status setInputEnabled(bool value) override {
        enabled.push_back(value);
        return success();
    }
    Status setVolume(float value) override {
        volume = value;
        return success();
    }
    Status read(PcmFormat, int16_t*, size_t) override { return success(); }
    Status write(PcmFormat, const int16_t*, size_t) override { return success(); }
    bool aborted = false;
    Status releaseStatus = success();
    Status release() override {
        --leases;
        return releaseStatus;
    }
    Status abortPlayback() override {
        aborted = true;
        return release();
    }
};
} // namespace stackchan::voice::test
