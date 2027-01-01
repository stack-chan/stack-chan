#include "../local_tts_esp.h"
#include "../../../ports/esp_idf/target/local_speech_render.hpp"
#include <cassert>
#include <chrono>
#include <cstdlib>
#include <cstdio>
#include <thread>

using namespace stackchan::voice;
static std::thread worker;
static bool spawn(void (*run)(void*), void* arg) {
    if (worker.joinable()) worker.join();
    worker = std::thread(run, arg);
    return true;
}
static void sleepMs(uint32_t ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }
static uint64_t nowUs() {
    return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
const sc_local_tts_platform sc_local_tts_esp_platform{spawn, sleepMs, nowUs, std::malloc, std::free, nullptr};
struct Audio final : AudioRuntime {
    bool leased{}, fail{};
    unsigned writes{}, releases{}, aborts{};
    size_t samples{};
    Status acquire(MediaBudget, LevelListener = {}) override { assert(!leased); leased = true; return success(); }
    Status setInputEnabled(bool) override { return Failure::unsupported_capability; }
    Status setVolume(float) override { return success(); }
    Status read(PcmFormat, int16_t*, size_t) override { return Failure::unsupported_capability; }
    Status write(PcmFormat format, const int16_t* data, size_t count) override {
        assert(leased && format.sampleRate == 24000 && format.channels == 1 && data && count && count <= 512);
        ++writes;
        samples += count;
        return fail ? Status(Failure::provider_failed) : success();
    }
    Status release() override { assert(leased); leased = false; ++releases; return success(); }
    Status abortPlayback() override { assert(leased); leased = false; ++aborts; return success(); }
};
int main() {
    using stackchan::speech::renderLocalSpeech;
    Audio audio;
    for (auto preset : {SC_KOME_MIN, SC_KOME_STANDARD, SC_MAME}) {
        audio.acquire({40, 2048});
        auto status = renderLocalSpeech(sc_local_tts_esp_platform, preset, {audio}, "こんにちは。", {});
        assert(std::holds_alternative<std::monostate>(status));
        assert(audio.samples > 0 && audio.leased && !audio.releases && !audio.aborts);
        audio.release();
        worker.join();
        audio.releases = 0;
        audio.samples = 0;
    }
    audio.acquire({40, 2048});
    audio.writes = 0;
    auto cancelled = renderLocalSpeech(sc_local_tts_esp_platform, SC_KOME_MIN, {audio}, "こんにちは。", [&]{return audio.writes > 0;});
    assert(std::get<Failure>(cancelled) == Failure::cancelled && audio.writes == 1 && audio.leased);
    audio.abortPlayback();
    worker.join();
    audio.acquire({40, 2048});
    audio.fail = true;
    auto failed = renderLocalSpeech(sc_local_tts_esp_platform, SC_KOME_MIN, {audio}, "こんにちは。", {});
    assert(std::get<Failure>(failed) == Failure::provider_failed && audio.leased);
    audio.abortPlayback();
    worker.join();
    std::puts("native playback renderer: all presets, shared output lease, cancel, write failure passed");
}
