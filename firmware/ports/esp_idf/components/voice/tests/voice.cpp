#include "stackchan/audio_runtime.hpp"

#include "../capture_sequence.hpp"

#include <cassert>
#include <cstdlib>
#include <vector>

using namespace stackchan::voice;

namespace {
Outcome<size_t> noBacklog() {
    return size_t(0);
}

std::vector<int16_t> captureAt(uint32_t rate, size_t chunk, bool swap) {
    CaptureSequence capture;
    capture.configure(rate);
    size_t produced = 0;
    auto receive = [&](int16_t* stereo, size_t count) {
        for (size_t i = 0; i < count; ++i, ++produced) {
            stereo[2 * i + swap] = int16_t(int((produced * 31) % 8192) - 4096);
            stereo[2 * i + !swap] = int16_t(3100 - int((produced * 7) % 6200));
        }
        return success();
    };
    auto now = [&]() { return 1000000 + produced * 1000000ULL / capture.wireRate(); };
    std::vector<int16_t> samples(rate / 8 + 3);
    for (size_t at = 0; at < samples.size();) {
        const size_t count = std::min(chunk, samples.size() - at);
        assert(capture.read(samples.data() + at, count, receive, noBacklog, now) == success());
        at += count;
        const int64_t expected = 1000000 + at * 1000000ULL / rate;
        assert(std::abs(int64_t(capture.endUs()) - expected) <= 1);
    }
    assert(std::any_of(samples.begin(), samples.end(), [](int16_t sample) { return sample > 100; }));
    return samples;
}

void captureBacklog(uint32_t rate) {
    CaptureSequence capture;
    capture.configure(rate);
    const auto readyFrames = capture.wireRate() * 60 / 1000;
    size_t queued = readyFrames;
    size_t block = 0;
    auto readable = [&]() -> Outcome<size_t> { return queued; };
    auto receive = [&](int16_t* stereo, size_t count) {
        assert(queued >= count);
        queued -= count;
        block = count;
        std::fill_n(stereo, 2 * count, 0);
        return success();
    };
    uint64_t wallUs = 1060000;
    auto now = [&] { return wallUs; };
    std::vector<int16_t> samples(rate / 100);
    for (int i = 1; i <= 6; ++i) {
        assert(capture.read(samples.data(), samples.size(), receive, readable, now) == success());
        assert(capture.endUs() == 1000000u + i * 10000u);
    }
    assert(queued == 0 && block > 0);
    if (rate == 16000) {
        wallUs += 50000;
        queued = rate * 45 / 1000;
        for (int i = 1; i <= 4; ++i) {
            assert(capture.read(samples.data(), samples.size(), receive, readable, now) == success());
            assert(capture.endUs() == 1060000u + i * 10000u);
        }
        assert(capture.read(samples.data(), rate / 200, receive, readable, now) == success());
        assert(queued == 0 && capture.endUs() == 1105000);
    }
    const auto previous = capture.endUs();
    queued = readyFrames + block;
    assert(capture.read(samples.data(), 1, receive, readable, now) == Status(Failure::input_overrun));
    assert(queued == readyFrames + block && capture.endUs() == previous);
    auto failed = []() -> Outcome<size_t> { return Failure::provider_failed; };
    assert(capture.read(samples.data(), 1, receive, failed, now) == Status(Failure::provider_failed));
}

void captureTest() {
    for (uint32_t rate : {16000, 24000, 44100, 48000})
        captureBacklog(rate);
    for (uint32_t rate : {8000, 11025, 12347, 16000, 22050, 24000, 32000, 44100, 47999, 48000}) {
        const auto expected = captureAt(rate, 4096, false);
        assert(captureAt(rate, 7, true) == expected);
        assert(captureAt(rate, 1, false) == expected);
    }
    CaptureSequence capture;
    capture.configure(16000);
    int16_t samples[320]{};
    int blocks = 0;
    auto fail = [&](int16_t* stereo, size_t count) -> Status {
        if (++blocks == 2)
            return Failure::deadline_exceeded;
        std::fill_n(stereo, 2 * count, 1234);
        return success();
    };
    auto now = [] { return 2000000; };
    assert(capture.read(samples, 0, fail, noBacklog, now) == success() && !blocks);
    assert(capture.read(samples, 320, fail, noBacklog, now) == Status(Failure::deadline_exceeded));
    assert(capture.endUs() == 2000000 && blocks == 2);

    capture.configure(16000);
    auto receive = [](int16_t* stereo, size_t count) {
        for (size_t i = 0; i < count; ++i) {
            stereo[2 * i] = 2048;
            stereo[2 * i + 1] = 0;
        }
        return success();
    };
    assert(capture.read(samples, 320, receive, noBacklog, now) == success());
    assert(samples[0] > 950 && samples[0] < 1024 && std::abs(samples[319]) <= 1);
    capture.configure(24000);
    int phase = 1;
    auto alternating = [&](int16_t* stereo, size_t count) {
        for (size_t i = 0; i < count; ++i) {
            stereo[2 * i] = stereo[2 * i + 1] = int16_t(30000 * phase);
            phase = -phase;
        }
        return success();
    };
    assert(capture.read(samples, 320, alternating, noBacklog, now) == success());
    for (auto sample : samples)
        assert(sample == 0);

    capture.configure(16000);
    auto cancel = [](int16_t*, size_t) -> Status { return Failure::cancelled; };
    assert(capture.read(samples, 1, cancel, noBacklog, now) == Status(Failure::cancelled));
}
} // namespace

int main() {
    captureTest();
    const PcmFormat stereo{24000, 2};
    const uint8_t samples[] = {0, 128, 0, 0, 0, 64, 0, 64};
    assert(pcmLevel(samples, 8) == 0.5f);
    assert(std::get<size_t>(capacity({1, 4096}, stereo)) == 96);
    assert(std::get<size_t>(capacity({1000, 9}, stereo)) == 8);
}
