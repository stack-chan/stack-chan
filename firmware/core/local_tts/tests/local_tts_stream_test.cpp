#include "../local_tts_stream.h"
#include <cassert>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>
#include <vector>

static std::thread worker;
static bool denySpawn;
static bool spawn(void (*run)(void *), void *arg) {
    if (denySpawn) return false;
    assert(!worker.joinable());
    worker = std::thread(run, arg);
    return true;
}
static void sleepMs(uint32_t ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }
static uint64_t nowUs() {
    return std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}
static const sc_local_tts_platform platform{spawn, sleepMs, nowUs, std::malloc, std::free, nullptr};
static void (*delayedRun)(void*){};
static void* delayedArg{};
static uint64_t fakeClock{};
static bool delayedSpawn(void (*run)(void*), void* arg) {
    assert(!delayedRun);
    delayedRun = run;
    delayedArg = arg;
    return true;
}
static uint64_t fakeNow() { return fakeClock; }
static void checkPendingDeadline() {
    const sc_local_tts_platform delayed{delayedSpawn, sleepMs, fakeNow, std::malloc, std::free, nullptr};
    const sc_local_tts_config config{};
    sc_local_tts_stream *s = nullptr, *other = nullptr;
    assert(sc_local_tts_stream_start(&delayed, &config, "test", 4, {0,1,1,42}, &s) == SC_LOCAL_TTS_OK);
    int16_t sample{};
    size_t count{};
    bool finished{};
    assert(sc_local_tts_stream_read(s, &sample, 1, &count, &finished) == SC_LOCAL_TTS_OK && !count && !finished);
    fakeClock += 35000000;
    assert(sc_local_tts_stream_read(s, &sample, 1, &count, &finished) == SC_LOCAL_TTS_FAILED);
    sc_local_tts_stream_detach(s);
    assert(sc_local_tts_stream_start(&delayed, &config, "test", 4, {0,1,1,42}, &other) == SC_LOCAL_TTS_BUSY);
    delayedRun(delayedArg);
    delayedRun = nullptr;
    std::puts("pending deadline: caller stops, worker retains lease until exit");
}
static std::vector<char> load(const std::string &path) {
    std::ifstream stream(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(stream), {}};
}
static void check(const sc_local_tts_config &config, sc_local_tts_options options) {
    sc_local_tts_stream *stream = nullptr;
    constexpr char text[] = u8"こんにちは。今日もよろしくね。";
    denySpawn = true;
    assert(sc_local_tts_stream_start(&platform, &config, text, sizeof(text) - 1, options, &stream) == SC_LOCAL_TTS_MEMORY);
    denySpawn = false;
    assert(sc_local_tts_stream_start(&platform, &config, text, sizeof(text) - 1, options, &stream) == SC_LOCAL_TTS_OK);
    sc_local_tts_stream *other = nullptr;
    assert(sc_local_tts_stream_start(&platform, &config, text, sizeof(text) - 1, options, &other) == SC_LOCAL_TTS_BUSY);
    int16_t block[512];
    size_t total = 0, count = 0;
    bool finished = false;
    auto deadline = nowUs() + 5000000;
    while (!finished) {
        assert(nowUs() < deadline);
        assert(sc_local_tts_stream_read(stream, block, 512, &count, &finished) == SC_LOCAL_TTS_OK);
        total += count;
        if (!count) sleepMs(1);
    }
    assert(total > SC_LOCAL_TTS_RING_SAMPLES);
    sc_local_tts_stream_detach(stream);
    worker.join();
    assert(sc_local_tts_stream_start(&platform, &config, text, sizeof(text) - 1, options, &stream) == SC_LOCAL_TTS_OK);
    sc_local_tts_stream_cancel(stream);
    assert(sc_local_tts_stream_read(stream, block, 512, &count, &finished) == SC_LOCAL_TTS_CANCELLED);
    sc_local_tts_stream_detach(stream);
    worker.join();
    assert(sc_local_tts_stream_start(&platform, &config, text, sizeof(text) - 1, options, &stream) == SC_LOCAL_TTS_OK);
    sc_local_tts_stream_detach(stream);
    worker.join();
    // 消費が止まったときproducerが永久待ちに入らないことを確認する
    assert(sc_local_tts_stream_start(&platform, &config, text, sizeof(text) - 1, options, &stream) == SC_LOCAL_TTS_OK);
    worker.join();
    finished = false;
    while (!finished) {
        auto status = sc_local_tts_stream_read(stream, block, 512, &count, &finished);
        assert(status == (finished ? SC_LOCAL_TTS_FAILED : SC_LOCAL_TTS_OK));
    }
    sc_local_tts_stream_detach(stream);
    std::printf("%s: stream PCM=%zu, exclusivity, spawn failure, cancel, detach, backpressure deadline passed\n",
                config.kind == SC_LOCAL_KOME ? "Kome" : "Mame", total);
}
int main(int argc, char **argv) {
    if (argc != 3) return 2;
    checkPendingDeadline();
    std::string kp = argv[1], mp = argv[2];
    auto y = load(kp + "/mame-yomi.bin"), k = load(kp + "/kome-min.bin"), kw = load(kp + "/words.bin");
    auto m = load(mp + "/chibi-tts-looped-cnn.bin"), mw = load(mp + "/english.bin");
    assert(!y.empty() && !k.empty() && !kw.empty() && !m.empty() && !mw.empty());
    check({SC_LOCAL_KOME, {k.data(),k.size()}, {y.data(),y.size()}, {kw.data(),kw.size()}, false,false,true,0}, {0,1,0.5f,42});
    check({SC_LOCAL_MAME, {m.data(),m.size()}, {y.data(),y.size()}, {mw.data(),mw.size()}, false,false,true,0}, {1,1,0.5f,42});
}
