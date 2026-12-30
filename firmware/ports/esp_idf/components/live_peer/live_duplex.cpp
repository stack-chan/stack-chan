#include "stackchan/live_duplex.hpp"
#include "cores3_stream.hpp"
#include "stackchan/cores3_audio.hpp"
#include "stackchan/live_gain.hpp"
#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
#include "stackchan/usb_pcm.hpp"
#endif
#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/idf_additions.h>
#include <freertos/stream_buffer.h>
#include <freertos/task.h>
#include <new>

namespace stackchan::live {
struct Duplex::Device {
    using Session = voice::CoreS3Stream::DuplexSession;
    static constexpr size_t block = Session::frames;
    static constexpr size_t frameBytes = block * sizeof(int16_t);
    // Reserve 320 ms in PSRAM for bursts. Start with 120 ms (two outgoing Opus frames).
    static constexpr size_t queueBytes = 32 * frameBytes;
    static constexpr unsigned startBlocks = 12;
    voice::CoreS3Stream stream;
    TaskHandle_t task{};
    StaticStreamBuffer_t inControl{}, outControl{};
    StreamBufferHandle_t input{}, output{};
    struct Samples {
        uint8_t input[queueBytes + 1], output[queueBytes + 1];
    };
    // Device lives in internal RAM. Only the long queues need PSRAM.
    Session::Block txSamples, rxSamples;
    int16_t mic[block];
    Samples* buffers{};
    std::atomic<bool> stopping{}, muted{}, failed{}, capturing{}, flush{};
    std::atomic<unsigned> reference{};
    unsigned gain{}, requested{}, playbackWaits{};
    bool leased{};
    unsigned setupStage{};
    bool reserve(unsigned volume, unsigned budgetMs, unsigned budgetBytes) {
        auto& runtime = voice::coreS3Audio();
        if (std::holds_alternative<voice::Failure>(runtime.acquire({budgetMs, budgetBytes}, {})))
            return false;
        leased = true;
        requested = volume;
        return true;
    }
    bool setup() {
        setupStage = 1;
        const auto drive = speakerDrive(requested);
        if (!stream.open(voice::CoreS3Stream::Mode::duplex, 16000, drive.attenuation))
            return false;
        gain = voice::coreS3DirectPcmGain(drive.pcm);
        setupStage = 2;
        buffers =
            static_cast<Samples*>(heap_caps_calloc(1, sizeof(Samples), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        if (!buffers)
            return false;
        input = xStreamBufferCreateStatic(sizeof(buffers->input), 1, buffers->input, &inControl);
        output = xStreamBufferCreateStatic(sizeof(buffers->output), 1, buffers->output, &outControl);
        if (!input || !output)
            return false;
        setupStage = 3;
        return xTaskCreatePinnedToCoreWithCaps(
                   [](void* raw) {
                       auto* self = static_cast<Device*>(raw);
                       self->pump();
                       vTaskSuspend(nullptr);
                   },
                   "live-i2s", 6144, this, 18, &task, 0, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) == pdPASS;
    }
    void pump() {
        Session io(stream);
        // The DMA ring can still hold mic input from before session.started.
        size_t discardBlocks = Session::dmaFrames / block;
        unsigned silence = 50;
        bool ampMuted = true;
        unsigned priming = 0;
        bool playing = false;
#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
        unsigned frames = 0, gaps = 0, dropped = 0, gated = 0;
        unsigned sound = 0, inputSignal = 0, shortResumes = 0, emptyBlocks = 100;
        unsigned quietInput = 0, speechBlocks = 0, replyDelay = 0;
        unsigned waiting = 0, unmutedGaps = 0, ungatedDrops = 0;
#endif
        while (!stopping.load()) {
            if (flush.load()) {
                // Only the playback writer requests a flush, and it pauses until this reset completes.
                if (xStreamBufferReset(output) != pdPASS) {
                    failed = true;
                    return;
                }
                playing = false;
                priming = 0;
                reference = 0;
                flush = false;
            }
            // Absorb packet jitter before starting playback. Bound the wait for a short tail.
            const auto queued = xStreamBufferBytesAvailable(output);
            if (!playing && queued && (queued >= startBlocks * frameBytes || ++priming >= startBlocks)) {
                playing = true;
                priming = 0;
            }
            auto bytes = playing ? xStreamBufferReceive(output, txSamples, frameBytes, 0) : 0;
            if (playing && bytes < frameBytes) {
                playing = false;
#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
                ++gaps;
                unmutedGaps += !ampMuted;
#endif
            }
            size_t received = bytes / sizeof(int16_t);
            std::fill(txSamples + 2 * received, txSamples + 2 * block, 0);
            unsigned sum = 0;
            bool audible = false;
            for (size_t i = received; i-- > 0;) {
                audible |= abs(txSamples[i]) > 32;
                const auto scaled = int16_t(int32_t(txSamples[i]) * gain / 255);
                txSamples[2 * i] = txSamples[2 * i + 1] = scaled;
                sum += abs(scaled);
            }
            reference = sum / block;
            if (audible)
                silence = 0;
            // DMA also plays silence during a network gap.
            else if (silence < 50)
                ++silence;
            const bool quiet = silence >= 20;
            if (quiet != ampMuted && (audible || quiet)) {
                if (!stream.mute(quiet)) {
                    failed = true;
                    return;
                }
                ampMuted = quiet;
            }
            bool capture = capturing.load(std::memory_order_relaxed);
            if (capture && discardBlocks) {
                --discardBlocks;
                capture = false;
            }
            if (!io.exchange(txSamples, rxSamples)) {
                failed = true;
                return;
            }
            const bool gate = muted.load() || silence < 50;
            const size_t count = capture ? block : 0;
            for (size_t i = 0; i < count; ++i)
                mic[i] = rxSamples[i * 2];
#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
            waiting += !capture;
            fixture::replace(mic, count, gate);
            if (audible && speechBlocks >= 8) {
                replyDelay = quietInput + 1;
                speechBlocks = 0;
            }
            sound += audible;
            if (received) {
                shortResumes += emptyBlocks > 0 && emptyBlocks < 30;
                emptyBlocks = 0;
            } else if (emptyBlocks < 100)
                ++emptyBlocks;
            if (capture && !gate) {
                unsigned level = 0;
                for (uint32_t k = 0; k < count; k++)
                    level += abs(int(mic[k]));
                if (level > count * 200) {
                    ++inputSignal;
                    ++speechBlocks;
                    quietInput = 0;
                } else if (++quietInput > 600)
                    speechBlocks = 0;
            }
#endif
            if (gate)
                std::fill_n(mic, count, 0);
            queuedCaptureMs.store(xStreamBufferBytesAvailable(input) / 32, std::memory_order_relaxed);
            size_t captureBytes = count * sizeof(int16_t);
            if (captureBytes && xStreamBufferSpacesAvailable(input) >= captureBytes)
                xStreamBufferSend(input, mic, captureBytes, 0);
#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
            else if (captureBytes) {
                ++dropped;
                ungatedDrops += !gate;
            }
            gated += gate;
            if (++frames == 100) {
                ESP_LOGI("duplex-stat",
                         "gaps=%u drops=%u gated=%u muted=%u sound=%u mic=%u resumes=%u delay10=%u "
                         "waiting=%u unmuted_gaps=%u ungated_drops=%u",
                         gaps, dropped, gated, unsigned(ampMuted), sound, inputSignal, shortResumes,
                         replyDelay, waiting, unmutedGaps, ungatedDrops);
                sound = inputSignal = shortResumes = replyDelay = 0;
                frames = gaps = dropped = gated = waiting = unmutedGaps = ungatedDrops = 0;
            }
#endif
        }
    }
    ~Device() {
        stopping = true;
        if (task) {
            while (eTaskGetState(task) != eSuspended)
                vTaskDelay(1);
            vTaskDeleteWithCaps(task);
        }
        stream.close();
        if (input)
            vStreamBufferDelete(input);
        if (output)
            vStreamBufferDelete(output);
        queuedCaptureMs = 0;
        heap_caps_free(buffers);
        if (leased)
            voice::coreS3Audio().release();
    }
};
bool Duplex::reserve(unsigned volume, unsigned budgetMs, unsigned budgetBytes) {
    if (device_ || volume > 100)
        return false;
    auto* storage = heap_caps_malloc(sizeof(Device), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!storage)
        return false;
    device_ = new (storage) Device;
    if (device_->reserve(volume, budgetMs, budgetBytes))
        return true;
    close();
    return false;
}
bool Duplex::start() {
    if (!device_ || device_->task)
        return false;
    if (device_->setup())
        return true;
    ESP_LOGW("live-session", "duplex_stage=%u", device_->setupStage);
    close();
    return false;
}
void Duplex::close() {
    if (device_) {
        if (device_->playbackWaits)
            ESP_LOGI("live-session", "playback waits=%u", device_->playbackWaits);
        device_->~Device();
        heap_caps_free(device_);
        device_ = nullptr;
    }
}
void Duplex::beginCapture() {
    if (device_)
        device_->capturing.store(true, std::memory_order_relaxed);
}
void Duplex::mute(bool value) {
    if (device_)
        device_->muted = value;
}
bool Duplex::read(int16_t (&pcm)[960]) {
    if (!device_ || !device_->input || xStreamBufferBytesAvailable(device_->input) < sizeof(pcm))
        return false;
    auto read = xStreamBufferReceive(device_->input, pcm, sizeof(pcm), 0);
    if (device_->muted.load())
        std::fill_n(pcm, 960, 0);
    return read == sizeof(pcm);
}
void Duplex::interruptPlayback() {
    device_->flush = true;
}
size_t Duplex::writeSome(const int16_t* mono, size_t samples) {
    if (device_->flush.load()) {
        vTaskDelay(1);
        return 0;
    }
    const size_t bytes = samples * sizeof(*mono);
    if (xStreamBufferSpacesAvailable(device_->output) < bytes)
        ++device_->playbackWaits;
    return xStreamBufferSend(device_->output, mono, bytes, pdMS_TO_TICKS(10)) / sizeof(*mono);
}
bool Duplex::playbackEmpty() const {
    return xStreamBufferIsEmpty(device_->output);
}
unsigned Duplex::referenceLevel() const {
    return device_ ? device_->reference.load() : 0;
}
bool Duplex::healthy() const {
    return device_ && !device_->failed.load();
}
} // namespace stackchan::live
