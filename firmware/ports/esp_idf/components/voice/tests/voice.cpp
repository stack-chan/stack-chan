#include "stackchan/audio_runtime.hpp"

#include "../capture_sequence.hpp"

#include <cassert>
#include <deque>
#include <utility>
#include <vector>

using namespace stackchan::voice;

int main() {
    CaptureSequence capture;
    capture.configure(8);
    std::deque<std::pair<int16_t*, size_t>> pending;
    int16_t produced = 0, consumed = 0;
    auto record = [&](int16_t* destination, size_t count) {
        if (pending.size() == 2) {
            auto oldest = pending.front();
            pending.pop_front();
            for (size_t i = 0; i < oldest.second; ++i) oldest.first[i] = ++produced;
            capture.completed(oldest.first + oldest.second, 1000000 + produced * 1000);
        }
        pending.emplace_back(destination, count);
        return true;
    };
    for (size_t count : {1, 1, 4, 2, 10, 1, 48, 0, 3, 2}) {
        std::vector<int16_t> samples(count);
        assert(capture.read(samples.data(), count, record));
        for (auto sample : samples) assert(sample == ++consumed);
        assert(capture.endUs(1000) == uint64_t(1000000 + consumed * 1000));
    }

    const PcmFormat stereo{24000, 2};
    const uint8_t samples[] = {0, 128, 0, 0, 0, 64, 0, 64};
    assert(pcmLevel(samples, 8) == 0.5f);
    assert(std::get<size_t>(capacity({1, 4096}, stereo)) == 96);
    assert(std::get<size_t>(capacity({1000, 9}, stereo)) == 8);
}
