#include "stackchan/live_opus.hpp"
#include "esp_opus_dec.h"
#include "esp_opus_enc.h"
#include <esp_heap_caps.h>
#include <freertos/idf_additions.h>
#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
#include "stackchan/usb_pcm.hpp"
#include <esp_timer.h>
#endif
namespace stackchan::live {
int Opus::open() {
    return configure(16000, 0);
}
int Opus::openXiaozhi(unsigned rate, unsigned frameMs) {
    if ((rate != 8000 && rate != 12000 && rate != 16000 && rate != 24000 && rate != 48000) ||
        (frameMs != 10 && frameMs != 20 && frameMs != 40 && frameMs != 60))
        return ESP_AUDIO_ERR_INVALID_PARAMETER;
    return configure(rate, frameMs);
}
int Opus::configure(unsigned rate, unsigned frameMs) {
    if (encoder_)
        return ESP_AUDIO_ERR_INVALID_PARAMETER;
    esp_opus_enc_config_t enc = ESP_OPUS_ENC_CONFIG_DEFAULT();
    enc.sample_rate = 16000;
    enc.channel = 1;
    enc.bitrate = 24000;
    enc.complexity = 0;
    enc.application_mode = ESP_OPUS_ENC_APPLICATION_AUDIO;
    enc.enable_fec = false;
    enc.enable_dtx = true;
    enc.enable_vbr = true;
    enc.frame_duration = ESP_OPUS_ENC_FRAME_DURATION_60_MS;
    if (frameMs) {
        enc.bitrate = ESP_OPUS_BITRATE_AUTO;
    }
    int status = esp_opus_enc_open(&enc, sizeof(enc), &encoder_);
    int bytes = 0;
    if (!status)
        status = esp_opus_enc_get_frame_size(encoder_, &bytes, &outputBytes_);
    inputBytes_ = 1920;
    if (!status && (bytes != inputBytes_ || (frameMs && (outputBytes_ <= 0 || outputBytes_ > 1275))))
        status = ESP_AUDIO_ERR_NOT_SUPPORT;
    esp_opus_dec_cfg_t dec = ESP_OPUS_DEC_CONFIG_DEFAULT();
    dec.sample_rate = rate;
    if (frameMs) {
        switch (frameMs) {
        case 10:
            dec.frame_duration = ESP_OPUS_DEC_FRAME_DURATION_10_MS;
            break;
        case 20:
            dec.frame_duration = ESP_OPUS_DEC_FRAME_DURATION_20_MS;
            break;
        case 40:
            dec.frame_duration = ESP_OPUS_DEC_FRAME_DURATION_40_MS;
            break;
        default:
            dec.frame_duration = ESP_OPUS_DEC_FRAME_DURATION_60_MS;
            break;
        }
        dec.self_delimited = false;
    }
    dec.channel = 1;
    if (!status)
        status = esp_opus_dec_open(&dec, sizeof(dec), &decoder_);
    if (!status) {
        int core = 1;
#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
        if (!frameMs)
            core = fixture::opusCore.load();
#endif
        jobs_ = xQueueCreate(2, sizeof(Job*));
        if (!jobs_ || xTaskCreatePinnedToCoreWithCaps(work, "live-opus", 40 * 1024, this, 8, &worker_, core,
                                                      MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS)
            status = ESP_AUDIO_ERR_MEM_LACK;
    }
    if (status)
        close();
    return status;
}
int Opus::encode(const int16_t (&pcm)[960], uint8_t* packet, unsigned cap, unsigned& n) {
    Job job{reinterpret_cast<const uint8_t*>(pcm), sizeof(pcm), packet, cap};
    return submit(job, n);
}
int Opus::encodeXiaozhi(const int16_t (&pcm)[960], uint8_t* packet, unsigned cap, unsigned& n) {
    Job job{reinterpret_cast<const uint8_t*>(pcm), sizeof(pcm), packet, cap};
    return submit(job, n);
}
int Opus::decode(const uint8_t* packet, unsigned n, int16_t* pcm, unsigned cap, unsigned& samples) {
    Job job{packet, n, reinterpret_cast<uint8_t*>(pcm), cap};
    job.decode = true;
    return submit(job, samples);
}
int Opus::submit(Job& job, unsigned& produced) {
    produced = 0;
    if (!worker_)
        return ESP_AUDIO_ERR_INVALID_PARAMETER;
    StaticSemaphore_t signal{};
    job.finished = xSemaphoreCreateBinaryStatic(&signal);
    Job* item = &job;
    xQueueSend(jobs_, &item, portMAX_DELAY);
    xSemaphoreTake(job.finished, portMAX_DELAY);
    produced = job.produced;
    return job.result;
}
void Opus::work(void* arg) {
#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
    unsigned enc = 0, dec = 0, ne = 0, nd = 0;
#endif
    auto& codec = *static_cast<Opus*>(arg);
    for (;;) {
        Job* job{};
        if (xQueueReceive(codec.jobs_, &job, portMAX_DELAY) == pdTRUE) {
#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
            const auto started = esp_timer_get_time();
#endif
            job->result = job->decode ? codec.decodeFrame(*job) : codec.encodeFrame(*job);
#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
            (job->decode ? dec : enc) += unsigned(esp_timer_get_time() - started);
            ++(job->decode ? nd : ne);
#endif
            xSemaphoreGive(job->finished);
#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
            if (ne >= 33) {
                ESP_LOGI("opus-time", "core=%d enc=%u ne=%u dec=%u nd=%u", int(xPortGetCoreID()), enc, ne,
                         dec, nd);
                enc = dec = ne = nd = 0;
            }
#endif
        }
    }
}
int Opus::encodeFrame(Job& job) {
    if (!encoder_ || !job.output || int(job.inputBytes) != inputBytes_)
        return ESP_AUDIO_ERR_INVALID_PARAMETER;
    if (job.capacity < unsigned(outputBytes_))
        return ESP_AUDIO_ERR_BUFF_NOT_ENOUGH;
    esp_audio_enc_in_frame_t in{};
    in.buffer = const_cast<uint8_t*>(job.input);
    in.len = job.inputBytes;
    esp_audio_enc_out_frame_t out{};
    out.buffer = job.output;
    out.len = job.capacity;
    int status = esp_opus_enc_process(encoder_, &in, &out);
    if (!status)
        job.produced = out.encoded_bytes;
    return status;
}
int Opus::decodeFrame(Job& job) {
    if (!decoder_ || !job.input || !job.inputBytes || !job.output || !job.capacity ||
        job.capacity > UINT32_MAX / 2)
        return ESP_AUDIO_ERR_INVALID_PARAMETER;
    esp_audio_dec_in_raw_t in{};
    in.buffer = const_cast<uint8_t*>(job.input);
    in.len = job.inputBytes;
    esp_audio_dec_out_frame_t out{};
    out.buffer = job.output;
    out.len = job.capacity * 2;
    esp_audio_dec_info_t info{};
    int status = esp_opus_dec_decode(decoder_, &in, &out, &info);
    if (!status && (in.consumed != job.inputBytes || out.decoded_size % 2 || out.decoded_size > out.len))
        return ESP_AUDIO_ERR_FAIL;
    if (!status)
        job.produced = out.decoded_size / 2;
    return status;
}
void Opus::close() {
    if (worker_) {
        vTaskDeleteWithCaps(worker_);
        worker_ = nullptr;
    }
    if (jobs_) {
        vQueueDelete(jobs_);
        jobs_ = nullptr;
    }
    if (decoder_)
        esp_opus_dec_close(decoder_);
    if (encoder_)
        esp_opus_enc_close(encoder_);
    decoder_ = encoder_ = nullptr;
    outputBytes_ = 0;
}
} // namespace stackchan::live
