#include "stackchan/context.hpp"
#include "stackchan/mod_host.hpp"

#include <cassert>
#include <vector>

using namespace stackchan;
Mod<StackchanContext> stackchan_selected_mod();

struct Device : voice::AudioRuntime {
    bool leased = false, enabled = false, failRead = false;
    size_t ended = 0;
    std::vector<int16_t> recorded, played;
    voice::MediaBudget limit;
    voice::Status acquire(voice::MediaBudget budget, voice::LevelListener = {}) override {
        assert(!leased);
        leased = true;
        limit = budget;
        return voice::success();
    }
    voice::Status release() override { assert(leased); leased = false; ++ended; return voice::success(); }
    voice::Status setInputEnabled(bool value) override { assert(leased); enabled = value; return voice::success(); }
    voice::Status setVolume(float) override { return voice::success(); }
    voice::Status read(voice::PcmFormat format, int16_t* samples, size_t count) override {
        assert(enabled && leased && format.sampleRate && count * 2 <= limit.maxBufferedBytes);
        if (failRead) return voice::Failure::provider_failed;
        for (size_t i = 0; i < count; ++i) {
            samples[i] = static_cast<int16_t>(recorded.size() % 32768);
            recorded.push_back(samples[i]);
        }
        return voice::success();
    }
    voice::Status write(voice::PcmFormat, const int16_t* samples, size_t count) override {
        assert(!enabled && leased && count * 2 <= limit.maxBufferedBytes);
        played.insert(played.end(), samples, samples + count);
        return voice::success();
    }
};

int main() {
    Device device;
    ExpressionState scene;
    std::atomic<NetworkState> network{NetworkState::skipped};
    StackchanContext ctx{scene, scene, {{device}, {device}}, {network}};
    ModHost<StackchanContext> host(ctx);
    assert(host.launch(stackchan_selected_mod()).isOk());
    ctx.input.touch.onTouchEnded();
    assert(!device.recorded.empty() && device.recorded == device.played);
    assert(!device.leased && device.ended == 1 && scene.snapshot().emotion == Emotion::neutral);
    device.failRead = true;
    ctx.input.touch.onTouchEnded();
    assert(!device.leased && device.ended == 2 && scene.snapshot().emotion == Emotion::sad);
    device.failRead = false;
    ctx.input.touch.onTouchEnded();
    assert(!device.leased && device.ended == 3 && device.recorded == device.played);
    host.close();
    assert(!ctx.input.touch.onTouchEnded);
}
