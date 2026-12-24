#include "stackchan/live_duplex.hpp"
#include "stackchan/cores3_audio.hpp"
#include <M5Unified.h>
#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
#include "stackchan/usb_pcm.hpp"
#endif
#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <driver/i2s_std.h>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/idf_additions.h>
#include <freertos/stream_buffer.h>
#include <freertos/task.h>
#include <new>

namespace stackchan::live {
struct Duplex::Device {
    static constexpr size_t block = 160; // 10 ms at 16 kHz
    i2s_chan_handle_t rx{}, tx{};
    TaskHandle_t task{};
    StaticStreamBuffer_t inControl{}, outControl{};
    StreamBufferHandle_t input{}, output{};
    struct Samples {
        uint8_t input[6400 + 1], output[6400 + 1];
        int16_t tx[2 * block], rx[2 * block], mic[block];
    };
    Samples* buffers{};
    std::atomic<bool> stopping{}, muted{}, failed{};
    std::atomic<unsigned> reference{};
    m5::speaker_config_t speaker{};
    unsigned gain{}, requested{};
    bool leased{}, codecs{}, enabledRx{}, enabledTx{}, configured{};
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
        speaker = M5.Speaker.config();
        auto microphone = M5.Mic.config();
        if (speaker.pin_bck != 34 || speaker.pin_ws != microphone.pin_ws ||
            microphone.pin_bck != speaker.pin_bck || microphone.pin_mck < 0 ||
            speaker.i2s_port != microphone.i2s_port || speaker.pin_data_out < 0 || microphone.pin_data_in < 0)
            return false;
        if (M5.Mic.isRunning())
            M5.Mic.end();
        if (M5.Speaker.isRunning())
            M5.Speaker.end();
        auto config = speaker;
        config.sample_rate = 16000;
        M5.Speaker.config(config);
        configured = true;
        setupStage = 3;
        codecs = M5.setCoreS3DuplexCodecs(true);
        if (!codecs)
            return false;
        // Keep speech above the DAC noise floor. Each high-nibble step
        // attenuates AW88298 output by 6 dB. Never boost PCM without readback.
        unsigned steps = 0;
        float drive = requested / 100.f;
        while (drive > 0 && drive <= 0.5f && steps < 3) {
            drive *= 1.9952623f;
            ++steps;
        }
        if (steps) {
            // AW88298 VOL uses 6 dB coarse and 0.5 dB fine attenuation.
            // Match Moddable CoreS3's -3 dB at the Live MOD default.
            const uint8_t attenuation = requested == 10 ? 0x06 : uint8_t(steps << 4);
            const uint8_t volume[] = {attenuation, 0x64};
            uint8_t actual[2]{};
            if (!M5.In_I2C.writeRegister(0x36, 0x0c, volume, 2, 400000) ||
                !M5.In_I2C.readRegister(0x36, 0x0c, actual, 2, 400000) || actual[0] != volume[0] ||
                actual[1] != volume[1])
                return false;
#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
            ESP_LOGI("live-amp", "AW88298 0x0c=%02x%02x", actual[0], actual[1]);
#endif
        }
        gain = voice::coreS3DirectPcmGain(drive);
        setupStage = 4;
        buffers =
            static_cast<Samples*>(heap_caps_calloc(1, sizeof(Samples), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        if (!buffers)
            return false;
        input = xStreamBufferCreateStatic(sizeof(buffers->input), 1, buffers->input, &inControl);
        output = xStreamBufferCreateStatic(sizeof(buffers->output), 1, buffers->output, &outControl);
        i2s_chan_config_t bus = I2S_CHANNEL_DEFAULT_CONFIG(speaker.i2s_port, I2S_ROLE_MASTER);
        bus.dma_desc_num = 3;
        bus.dma_frame_num = block;
        bus.auto_clear = true;
        setupStage = 5;
        if (!input || !output || i2s_new_channel(&bus, &tx, &rx) != ESP_OK)
            return false;
        i2s_std_config_t wire{};
        wire.clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(16000);
        wire.slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO);
        wire.gpio_cfg.mclk = gpio_num_t(microphone.pin_mck);
        wire.gpio_cfg.bclk = gpio_num_t(speaker.pin_bck);
        wire.gpio_cfg.ws = gpio_num_t(speaker.pin_ws);
        wire.gpio_cfg.dout = gpio_num_t(speaker.pin_data_out);
        wire.gpio_cfg.din = gpio_num_t(microphone.pin_data_in);
        setupStage = 6;
        if (i2s_channel_init_std_mode(rx, &wire) != ESP_OK || i2s_channel_init_std_mode(tx, &wire) != ESP_OK)
            return false;
        setupStage = 7;
        enabledRx = i2s_channel_enable(rx) == ESP_OK;
        enabledTx = enabledRx && i2s_channel_enable(tx) == ESP_OK;
        setupStage = 8;
        return enabledTx &&
               xTaskCreatePinnedToCoreWithCaps(
                   [](void* raw) {
                       auto* self = static_cast<Device*>(raw);
                       self->pump();
                       vTaskSuspend(nullptr);
                   },
                   "live-i2s", 4096, this, 18, &task, 0, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) == pdPASS;
    }
    // CoreS3 AW88298 SYSCTRL2. Preserve M5Unified's boost current setting
    // and toggle only HMUTE. Keep the shared I2S clocks and ADC running.
    static bool speakerMute(bool mute) {
        const uint8_t data[] = {0, uint8_t(mute ? 0x18 : 0x08)};
        return M5.In_I2C.writeRegister(0x36, 0x05, data, sizeof(data), 400000);
    }
    void pump() {
        auto& txSamples = buffers->tx;
        auto& rxSamples = buffers->rx;
        auto& mic = buffers->mic;
        unsigned silence = 50;
        bool ampMuted = speakerMute(true);
        unsigned priming = 0;
        bool playing = false;
#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
        unsigned frames = 0, gaps = 0, dropped = 0, gated = 0;
        unsigned sound = 0, inputSignal = 0, shortResumes = 0, emptyBlocks = 100;
        unsigned quietInput = 0, speechBlocks = 0, replyDelay = 0;
#endif
        while (!stopping.load()) {
            // Absorb packet jitter before starting playback. Bound the wait for a short tail.
            constexpr size_t frameBytes = block * sizeof(int16_t);
            const auto queued = xStreamBufferBytesAvailable(output);
            if (!playing && queued && (queued >= 6 * frameBytes || ++priming >= 6)) {
                playing = true;
                priming = 0;
            }
            auto bytes = playing ? xStreamBufferReceive(output, txSamples, frameBytes, 0) : 0;
            if (playing && bytes < frameBytes) {
                playing = false;
#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
                ++gaps;
#endif
            }
            size_t received = bytes / sizeof(int16_t);
            std::fill(txSamples + received, txSamples + block, 0);
            unsigned sum = 0;
            bool audible = false;
            for (size_t i = block; i-- > 0;) {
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
            // Wait past the three queued DMA blocks and ordinary speech pauses.
            const bool quiet = silence >= 20;
            if (quiet != ampMuted && (audible || quiet)) {
                if (!speakerMute(quiet)) {
                    failed = true;
                    return;
                }
                ampMuted = quiet;
            }
            size_t n{};
            if (i2s_channel_write(tx, txSamples, sizeof(txSamples), &n, 200) != ESP_OK ||
                n != sizeof(txSamples) ||
                i2s_channel_read(rx, rxSamples, sizeof(rxSamples), &n, 200) != ESP_OK ||
                n != sizeof(rxSamples)) {
                failed = true;
                return;
            }
            bool gate = muted.load() || silence < 50;
            for (size_t i = 0; i < block; ++i)
                mic[i] = rxSamples[i * 2];
            constexpr uint32_t count = block;
#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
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
            if (!gate) {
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
            else if (captureBytes)
                ++dropped;
            gated += gate;
            if (++frames == 100) {
                ESP_LOGI("duplex-stat",
                         "gaps=%u drops=%u gated=%u muted=%u sound=%u mic=%u resumes=%u delay10=%u", gaps,
                         dropped, gated, unsigned(ampMuted), sound, inputSignal, shortResumes, replyDelay);
                sound = inputSignal = shortResumes = replyDelay = 0;
                frames = gaps = dropped = gated = 0;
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
        if (enabledRx)
            i2s_channel_disable(rx);
        if (enabledTx)
            i2s_channel_disable(tx);
        if (rx)
            i2s_del_channel(rx);
        if (tx)
            i2s_del_channel(tx);
        if (input)
            vStreamBufferDelete(input);
        if (output)
            vStreamBufferDelete(output);
        queuedCaptureMs = 0;
        heap_caps_free(buffers);
        if (codecs)
            M5.setCoreS3DuplexCodecs(false);
        if (configured)
            M5.Speaker.config(speaker);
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
    return false;
}
void Duplex::close() {
    if (device_) {
        device_->~Device();
        heap_caps_free(device_);
        device_ = nullptr;
    }
}
void Duplex::mute(bool value) {
    if (device_)
        device_->muted = value;
}
bool Duplex::read(int16_t (&pcm)[960]) {
    if (!device_ || xStreamBufferBytesAvailable(device_->input) < sizeof(pcm))
        return false;
    auto read = xStreamBufferReceive(device_->input, pcm, sizeof(pcm), 0);
    if (device_->muted.load())
        std::fill_n(pcm, 960, 0);
    return read == sizeof(pcm);
}
bool Duplex::write(const int16_t* mono, size_t samples) {
    if (!device_ || !mono || samples > 1920)
        return false;
    auto bytes = samples * sizeof(int16_t);
    return xStreamBufferSpacesAvailable(device_->output) >= bytes &&
           xStreamBufferSend(device_->output, mono, bytes, 0) == bytes;
}
unsigned Duplex::referenceLevel() const {
    return device_ ? device_->reference.load() : 0;
}
bool Duplex::healthy() const {
    return device_ && !device_->failed.load();
}
} // namespace stackchan::live
