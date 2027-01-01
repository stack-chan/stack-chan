#include "../local_tts_esp.h"
#include "../../../ports/esp_idf/target/local_speech_host.h"
#include "stackchan/local_speech.hpp"
#include <cassert>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>

static std::thread worker;
static bool spawn(void (*run)(void *), void *arg) {
    assert(!worker.joinable());
    worker = std::thread(run, arg);
    return true;
}
static void sleepMs(uint32_t ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }
static uint64_t nowUs() {
    return std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}
const sc_local_tts_platform sc_local_tts_esp_platform{spawn, sleepMs, nowUs, std::malloc, std::free, nullptr};
int32_t stackchan_call(uint32_t op, void *bytes, uint32_t size) {
    return sc_local_speech_host_call(op, static_cast<uint8_t *>(bytes), size);
}
int main() {
    using stackchan::voice::LocalSpeech;
    LocalSpeech speech;
    int16_t pcm[SC_LOCAL_SPEECH_CHUNK];
    assert(speech.poll(pcm, SC_LOCAL_SPEECH_CHUNK).error() == SC_UNAVAILABLE);
    const LocalSpeech::Preset presets[] = {LocalSpeech::Preset::komeMin, LocalSpeech::Preset::kome, LocalSpeech::Preset::mame};
    for (const auto preset : presets) {
        assert(speech.start(preset, "こんにちは。", preset == LocalSpeech::Preset::mame ? 1 : 0).isOk());
        assert(speech.start(preset, "こんにちは。").error() == SC_BUSY);
        size_t total = 0;
        const auto deadline = nowUs() + 5000000;
        for (;;) {
            assert(nowUs() < deadline);
            auto result = speech.poll(pcm, SC_LOCAL_SPEECH_CHUNK);
            assert(result.isOk());
            auto chunk = result.value();
            if (chunk.kind == LocalSpeech::Poll::finished) break;
            if (chunk.kind == LocalSpeech::Poll::pending) sleepMs(1);
            else total += chunk.count;
        }
        assert(total > 0);
        speech.close();
        worker.join();
        assert(speech.start(preset, "こんにちは。").isOk());
        speech.close();
        worker.join();
        assert(speech.poll(pcm, SC_LOCAL_SPEECH_CHUNK).error() == SC_UNAVAILABLE);
        std::printf("C++ LocalSpeech preset %d: %zu samples; busy, EOF and cancellation passed\n",
                    int(preset), total);
    }
}
