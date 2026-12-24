#pragma once
#include <cstdint>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
namespace stackchan::live {
class Opus {
  public:
    Opus() = default;
    Opus(const Opus&) = delete;
    Opus& operator=(const Opus&) = delete;
    ~Opus() { close(); }
    int open();
    int openXiaozhi(unsigned rate, unsigned frameMs);
    void close();
    // Capture exactly 60 ms of mono PCM16 at 16 kHz per packet.
    int encode(const int16_t (&pcm)[960], uint8_t* packet, unsigned capacity, unsigned& length);
    int encodeXiaozhi(const int16_t (&pcm)[960], uint8_t* packet, unsigned capacity, unsigned& length);
    // Render mono PCM16 at 16 kHz for WebRTC (1920 samples in 120 ms). Xiaozhi uses its negotiated rate.
    int decode(const uint8_t* packet, unsigned length, int16_t* pcm, unsigned capacity, unsigned& samples);

  private:
    int configure(unsigned rate, unsigned frameMs);
    struct Job {
        const uint8_t* input;
        unsigned inputBytes;
        uint8_t* output;
        unsigned capacity;
        unsigned produced{};
        int result{};
        bool decode{};
        SemaphoreHandle_t finished{};
    };
    static void work(void* arg);
    int submit(Job&, unsigned& produced);
    int encodeFrame(Job&);
    int decodeFrame(Job&);
    TaskHandle_t worker_{};
    QueueHandle_t jobs_{};
    void* encoder_{};
    void* decoder_{};
    int outputBytes_{}, inputBytes_{};
};
} // namespace stackchan::live
