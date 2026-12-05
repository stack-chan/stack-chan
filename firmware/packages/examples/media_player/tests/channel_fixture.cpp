#include "channel_fixture.hpp"
#include "audio_channels.hpp"

#include <cassert>
#include <chrono>
#include <thread>

namespace {
using namespace stackchan::voice;
using namespace std::chrono_literals;

struct Output : AudioRuntime {
    Status acquire(MediaBudget, LevelListener) override {
        assert(!reserved);
        reserved = true;
        return success();
    }
    Status setInputEnabled(bool) override { return Failure::unsupported_capability; }
    Status read(PcmFormat, int16_t*, size_t) override { return Failure::unsupported_capability; }
    Status setVolume(float value) override {
        assert(reserved);
        gain = value;
        return success();
    }
    Status write(PcmFormat format, const int16_t* pcm, size_t count) override {
        assert(reserved && format.sampleRate == 24000 && format.channels == 1);
        for (size_t i = 0; i < count; ++i)
            nonzero += pcm[i] != 0;
        return success();
    }
    Status release() override {
        assert(reserved);
        reserved = false;
        return success();
    }

    bool reserved{};
    float gain{};
    unsigned nonzero{};
};

Status render(Speaker, std::string_view text, const std::function<bool()>& cancelled) {
    if (text == "end")
        return success();
    if (text == "error")
        return Failure::provider_failed;
    assert(text == "abort");
    while (!cancelled())
        std::this_thread::sleep_for(1ms);
    return Failure::cancelled;
}

bool start(void (*run)(void*), void* arg) {
    std::thread(run, arg).detach();
    return true;
}
} // namespace

struct ChannelFixture::Impl {
    Output output;
    ModAudioChannels channels{output, render, start};
};

ChannelFixture::ChannelFixture() : impl_(std::make_unique<Impl>()) {
}
ChannelFixture::~ChannelFixture() = default;

int32_t ChannelFixture::call(uint32_t op, void* data, uint32_t size, bool rawOwned) {
    return impl_->channels.call(op, static_cast<uint8_t*>(data), size, rawOwned);
}
bool ChannelFixture::mediaPlaying() const {
    return impl_->channels.mediaPlaying();
}
float ChannelFixture::gain() const {
    return impl_->output.gain;
}
unsigned ChannelFixture::nonzeroSamples() const {
    return impl_->output.nonzero;
}

std::optional<sc_audio_end> ChannelFixture::wait() {
    for (unsigned attempt = 0; attempt < 3000 && impl_->channels.pending(); ++attempt) {
        auto done = impl_->channels.poll();
        if (done)
            return done;
        std::this_thread::sleep_for(1ms);
    }
    assert(!impl_->channels.pending());
    assert(!impl_->channels.poll());
    return {};
}

void ChannelFixture::reset() {
    impl_->channels.reset();
}
