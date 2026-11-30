#include "../../sdk/include/stackchan/wakeword_abi.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_rom_crc.h"
#include "esp_wn_models.h"
#include "model-format.h"
#include "model_path.h"
#include "pcm-framer.h"
#include <stdatomic.h>
#include <stdlib.h>

extern const uint8_t wake_model_start[] asm("_binary_wake_model_start");
extern const uint8_t wake_model_end[] asm("_binary_wake_model_end");
extern const uint8_t wake_notice_start[] asm("_binary_wake_notice_start");

typedef struct {
    srmodel_list_t* models;
    const esp_wn_iface_t* iface;
    model_iface_data_t* detector;
    int16_t* frame;
    size_t chunk, used;
} WakeNet;
static atomic_bool owned;
static WakeNet state;
static bool validated;

static void close_detector(void) {
    if (state.detector && state.iface && state.iface->destroy)
        state.iface->destroy(state.detector);
    if (state.models)
        srmodel_host_deinit(state.models);
    free(state.frame);
    state = (WakeNet){0};
    atomic_store(&owned, false);
}

static int start(void) {
    bool idle = false;
    if (!atomic_compare_exchange_strong(&owned, &idle, true))
        return -3;
    int error = -4;
    size_t size = wake_model_end - wake_model_start;
    if (get_static_srmodels()) {
        error = -3;
        goto fail;
    }
    if (!validated) {
        if (!wake_notice_start[0] || !wakeModelValid(wake_model_start, size) ||
            esp_rom_crc32_le(0, wake_model_start, size) != WAKE_MODEL_CRC32)
            goto fail;
        validated = true;
    }
    if (heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) < 4096) {
        error = -5;
        goto fail;
    }
    state.models = srmodel_load(wake_model_start);
    if (!state.models)
        goto fail;
    if (!state.models->model_name) {
        state.models->num = 0;
        goto fail;
    }
    if (state.models->num != 1 || !state.models->model_name[0] ||
        strcmp(state.models->model_name[0], WAKE_MODEL_NAME))
        goto fail;
    state.iface = esp_wn_handle_from_name(WAKE_MODEL_NAME);
    if (!state.iface || !state.iface->create || !state.iface->destroy || !state.iface->detect ||
        !state.iface->clean || !state.iface->get_samp_chunksize || !state.iface->get_samp_rate ||
        !state.iface->get_channel_num)
        goto fail;
    state.detector = state.iface->create(WAKE_MODEL_NAME, DET_MODE_90);
    if (!state.detector)
        goto fail;
    int samples = state.iface->get_samp_chunksize(state.detector);
    if (samples < 1 || samples > WAKE_MAX_CHUNK_SAMPLES ||
        state.iface->get_samp_rate(state.detector) != WAKE_MODEL_RATE ||
        state.iface->get_channel_num(state.detector) != 1)
        goto fail;
    state.chunk = samples;
    state.frame = malloc(samples * sizeof(int16_t));
    if (!state.frame) {
        error = -5;
        goto fail;
    }
#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
    ESP_LOGI("wake-proof", "listening chunk=%d", samples);
#endif
    return samples;
fail:
    close_detector();
    return error;
}
static bool detect_frame(void* ctx, int16_t* frame) {
    WakeNet* wake = ctx;
    bool detected = wake->iface->detect(wake->detector, frame) == WAKENET_DETECTED;
#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
    if (detected)
        ESP_LOGI("wake-proof", "detected");
#endif
    return detected;
}
int stackchan_wake_call(unsigned op, const uint8_t* data, unsigned bytes) {
    switch (op) {
    case SC_WAKE_START:
        return bytes ? -1 : start();
    case SC_WAKE_CLOSE:
        if (bytes)
            return -1;
        close_detector();
        return 0;
    case SC_WAKE_CHUNK:
        return bytes ? -1 : (int)state.chunk;
    case SC_WAKE_RESET:
        if (bytes || !state.detector)
            return -1;
        state.used = 0;
        state.iface->clean(state.detector);
        return 0;
    case SC_WAKE_DETECT:
        if (!state.detector || bytes > WAKE_MAX_INPUT_BYTES || (bytes & 1) || (bytes && !data))
            return -1;
        return wakeFeed(state.frame, state.chunk, &state.used, data, bytes / 2, detect_frame, &state);
    default:
        return -1;
    }
}
