#include "stackchan/live_opus.hpp"
#include "esp_opus_dec.h"
#include "esp_opus_enc.h"
#include <esp_heap_caps.h>
#include <freertos/idf_additions.h>
namespace stackchan::live {
int Opus::open() {
    if (encoder_)
        return ESP_AUDIO_ERR_INVALID_PARAMETER;
    esp_opus_enc_config_t enc = ESP_OPUS_ENC_CONFIG_DEFAULT();
    enc.sample_rate = 16000;
    enc.channel = 1;
    enc.bitrate = 24000;
    enc.complexity = 2;
    enc.enable_vbr = true;
    int status = esp_opus_enc_open(&enc, sizeof(enc), &encoder_);
    int bytes = 0;
    if (!status)
        status = esp_opus_enc_get_frame_size(encoder_, &bytes, &outputBytes_);
    if (!status && bytes != 640)
        status = ESP_AUDIO_ERR_NOT_SUPPORT;
    esp_opus_dec_cfg_t dec = ESP_OPUS_DEC_CONFIG_DEFAULT();
    dec.sample_rate = 48000;
    dec.channel = 1;
    if (!status)
        status = esp_opus_dec_open(&dec, sizeof(dec), &decoder_);
    if (!status) {
        jobs_ = xQueueCreate(2, sizeof(Job*));
        if (!jobs_ || xTaskCreatePinnedToCoreWithCaps(work, "live-opus", 40 * 1024, this, 8, &worker_, 1,
                                                      MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS)
            status = ESP_AUDIO_ERR_MEM_LACK;
    }
    if (status)
        close();
    return status;
}
int Opus::encode(const int16_t (&pcm)[320], uint8_t* packet, unsigned cap, unsigned& n) {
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
    auto& codec = *static_cast<Opus*>(arg);
    for (;;) {
        Job* job{};
        if (xQueueReceive(codec.jobs_, &job, portMAX_DELAY) == pdTRUE) {
            job->result = job->decode ? codec.decodeFrame(*job) : codec.encodeFrame(*job);
            xSemaphoreGive(job->finished);
        }
    }
}
int Opus::encodeFrame(Job& job) {
    if (!encoder_ || !job.output)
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
