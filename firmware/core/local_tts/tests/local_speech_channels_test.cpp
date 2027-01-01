#include "../../../runtime/audio_channels.hpp"
#include <cassert>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <thread>

using namespace stackchan::voice;
struct Audio final : AudioRuntime {
    bool leased{};
    unsigned writes{}, releases{}, aborts{};
    Status acquire(MediaBudget, LevelListener = {}) override {
        if (leased) return Failure::device_busy;
        leased = true;
        return success();
    }
    Status setInputEnabled(bool) override { return success(); }
    Status setVolume(float) override { return success(); }
    Status read(PcmFormat, int16_t*, size_t) override { return Failure::unsupported_capability; }
    Status write(PcmFormat f, const int16_t*, size_t n) override {
        assert(leased && f.sampleRate == 24000 && f.channels == 1 && n);
        ++writes;
        return success();
    }
    Status release() override { assert(leased); leased = false; ++releases; return success(); }
    Status abortPlayback() override { assert(leased); leased = false; ++aborts; return success(); }
};
static std::thread worker;
static bool spawn(void (*run)(void*), void* p) { if (worker.joinable()) worker.join(); worker = std::thread(run, p); return true; }
static unsigned fallbackCalls{}, selectedCalls{};
static Status fallback(Speaker, std::string_view, const std::function<bool()>&) { ++fallbackCalls; return success(); }
static Status chosen(Speaker speaker, std::string_view text, const std::function<bool()>& aborted) {
    ++selectedCalls;
    if (text == "cancel") {
        for (unsigned i = 0; i < 200; ++i) {
            if (aborted()) return Failure::cancelled;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return Failure::deadline_exceeded;
    }
    int16_t samples[]{1, -2, 3};
    return speaker.write({24000, 1}, samples, 3);
}
static uint32_t lease(ModAudioChannels& channel, uint32_t kind) {
    sc_audio_lease request{kind, 0};
    assert(channel.call(SC_AUDIO_LEASE_OPEN, reinterpret_cast<uint8_t*>(&request), sizeof(request)) == SC_OK);
    return request.id;
}
static int32_t start(ModAudioChannels& channel, uint32_t id, const char* text) {
    struct { uint32_t id; char text[32]; } request{};
    request.id = id;
    const auto n = std::strlen(text);
    std::memcpy(request.text, text, n);
    return channel.call(SC_AUDIO_START_SAY, reinterpret_cast<uint8_t*>(&request), sizeof(request.id) + n, chosen);
}
static sc_audio_end wait(ModAudioChannels& channel) {
    for (unsigned i = 0; i < 1000; ++i) {
        if (auto ended = channel.poll()) { worker.join(); return *ended; }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    std::abort();
}
int main() {
    Audio audio;
    ModAudioChannels channel(audio, fallback, spawn);
    assert(channel.say({audio}, "legacy") == SC_OK && fallbackCalls == 1);
    assert(channel.say({audio}, "explicit", chosen) == SC_OK && selectedCalls == 1 && audio.writes == 1);
    auto speech = lease(channel, SC_AUDIO_SPEECH);
    auto media = lease(channel, SC_AUDIO_MEDIA);
    sc_audio_media_start mediaStart{media, 100, 2048};
    assert(channel.call(SC_AUDIO_MEDIA_START, reinterpret_cast<uint8_t*>(&mediaStart), sizeof(mediaStart)) == SC_OK);
    assert(start(channel, speech, "cancel") == SC_OK);
    assert(start(channel, speech, "double") == SC_BUSY);
    assert(channel.call(SC_AUDIO_LEASE_ABORT, reinterpret_cast<uint8_t*>(&speech), sizeof(speech)) == SC_OK);
    auto aborted = wait(channel);
    assert(aborted.reason == SC_AUDIO_CANCELLED && channel.mediaPlaying());
    assert(start(channel, speech, "normal") == SC_OK);
    auto ended = wait(channel);
    assert(ended.reason == SC_AUDIO_COMPLETED && channel.mediaPlaying());
    assert(channel.call(SC_AUDIO_LEASE_CLOSE, reinterpret_cast<uint8_t*>(&media), sizeof(media)) == SC_OK);
    assert(channel.call(SC_AUDIO_LEASE_CLOSE, reinterpret_cast<uint8_t*>(&speech), sizeof(speech)) == SC_OK);
    assert(!audio.leased && audio.aborts == 1 && audio.writes == 2);
    std::puts("ModAudioChannels: selected renderer, normal, cancel, double call, media resume and legacy default passed");
}
