#include "local_tts_models.h"
#include "model_pack/local_tts_model_catalog.hpp"
#include "stackchan_sd_card.hpp"
#include "mbedtls/md.h"
#include "esp_heap_caps.h"
#include <cstring>
#include <memory>
#include <new>

using namespace stackchan::local_tts_pack;
static_assert(sizeof(profiles) / sizeof(profiles[0]) == SC_MAME + 1);
namespace {
struct Models {
    void* blobs[3]{};
    ~Models() { for (auto* blob : blobs) heap_caps_free(blob); }
};

const Model* find(ModelId id) {
    for (const auto& model : models) if (model.id == id) return &model;
    return nullptr;
}
}

extern "C" sc_local_tts_status sc_local_tts_load_sd_models(unsigned preset, sc_local_tts_cancel_check cancel,
    void* context, sc_local_tts_config* config, void** owner) {
    if (!owner) return SC_LOCAL_TTS_INVALID;
    *owner = nullptr;
    if (!config || !cancel || preset >= sizeof(profiles) / sizeof(profiles[0])) return SC_LOCAL_TTS_INVALID;
    auto loaded = std::unique_ptr<Models>(new (std::nothrow) Models{});
    if (!loaded) return SC_LOCAL_TTS_MEMORY;
    const auto profile = profiles[preset];
    const ModelId ids[] = {profile.voice, profile.reading, profile.auxiliary};
    sc_local_tts_blob blobs[3]{};
    uint8_t* outputs[3]{};
    size_t sizes[3]{};
    for (unsigned i = 0; i < 3; ++i) {
        if (cancel(context)) return SC_LOCAL_TTS_CANCELLED;
        const auto* model = find(ids[i]);
        if (!model) return SC_LOCAL_TTS_INVALID;
        loaded->blobs[i] = heap_caps_malloc(model->bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!loaded->blobs[i]) return SC_LOCAL_TTS_MEMORY;
        outputs[i] = static_cast<uint8_t*>(loaded->blobs[i]);
        sizes[i] = model->bytes;
    }
    const auto result = stackchan::sd_card::readModels(ids, outputs, sizes, cancel, context);
    if (cancel(context)) return SC_LOCAL_TTS_CANCELLED;
    if (result != stackchan::sd_card::Result::ok) return SC_LOCAL_TTS_UNAVAILABLE;
    const auto* md = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
    for (unsigned i = 0; i < 3; ++i) {
        if (cancel(context)) return SC_LOCAL_TTS_CANCELLED;
        uint8_t digest[32]{};
        if (!md || mbedtls_md(md, outputs[i], sizes[i], digest) != 0 ||
            std::memcmp(digest, find(ids[i])->sha256, sizeof(digest))) return SC_LOCAL_TTS_UNAVAILABLE;
        blobs[i] = {outputs[i], sizes[i]};
    }
    if (cancel(context)) return SC_LOCAL_TTS_CANCELLED;
    *config = {};
    config->kind = preset == SC_MAME ? SC_LOCAL_MAME : SC_LOCAL_KOME;
    config->voice = blobs[0];
    config->reading = blobs[1];
    config->english = blobs[2];
    config->models_in_flash = true; // Pinned engines use this flag to avoid copying our owned PSRAM blobs.
    config->low_memory = true;
    *owner = loaded.release();
    return SC_LOCAL_TTS_OK;
}

extern "C" void sc_local_tts_release_sd_models(void* owner) {
    delete static_cast<Models*>(owner);
}
