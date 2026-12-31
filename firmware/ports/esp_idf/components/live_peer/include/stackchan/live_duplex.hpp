#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace stackchan::live {
inline std::atomic<unsigned> queuedCaptureMs{};
inline uint32_t captureLevel(const int16_t (&pcm)[960]) {
    uint32_t sum = 0;
    for (int sample : pcm)
        sum += sample < 0 ? -sample : sample;
    return (sum + 480) / 960;
}

class Duplex {
  public:
    Duplex() = default;
    Duplex(const Duplex&) = delete;
    Duplex& operator=(const Duplex&) = delete;
    ~Duplex() { close(); }
    bool reserve(unsigned volume, unsigned budgetMs = 1000, unsigned budgetBytes = 128 * 1024);
    bool start();
    void close();
    void beginCapture();
    void interruptPlayback();
    void mute(bool value);
    bool read(int16_t (&pcm)[960]);
    size_t writeSome(const int16_t* mono, size_t samples);
    bool playbackEmpty() const;
    unsigned referenceLevel() const;
    bool healthy() const;

  private:
    struct Device;
    Device* device_{};
};
} // namespace stackchan::live
