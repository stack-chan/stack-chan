#include "../local_tts_models.h"
#include "../model_pack/local_tts_model_catalog.hpp"
#include "../../../ports/esp_idf/target/stackchan_sd_card.hpp"
#include "sd_model_stubs/esp_heap_caps.h"
#include "sd_model_stubs/mbedtls/md.h"
#include <openssl/sha.h>
#include <cassert>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>

extern "C" sc_local_tts_status sc_local_tts_load_sd_models(unsigned, sc_local_tts_cancel_check, void*, sc_local_tts_config*, void**);
extern "C" void sc_local_tts_release_sd_models(void*);
namespace fs = std::filesystem;
using namespace stackchan::local_tts_pack;
namespace {
std::map<void*,size_t> memory;
int allocationsUntilFailure = -1;
const mbedtls_md_info_t sha{};
struct Cancel { int checksBeforeCancel = -1; };
bool cancel(void* user) {
    auto& value=static_cast<Cancel*>(user)->checksBeforeCancel;
    if (value < 0) return false;
    if (value == 0) return true;
    --value; return false;
}
sc_local_tts_status load(unsigned preset, Cancel& cancelled, sc_local_tts_config& cfg, void*& owner) {
    return sc_local_tts_load_sd_models(preset,cancel,&cancelled,&cfg,&owner);
}
void successful(unsigned preset, size_t expected) {
    Cancel cancelled;
    sc_local_tts_config cfg{}; void* owner{};
    assert(load(preset,cancelled,cfg,owner)==SC_LOCAL_TTS_OK && owner && memory.size()==3);
    assert(cfg.models_in_flash && cfg.low_memory && cfg.voice.size + cfg.reading.size + cfg.english.size == expected);
    assert(cfg.reading.size==252762 && cfg.kind==(preset==SC_MAME?SC_LOCAL_MAME:SC_LOCAL_KOME));
    sc_local_tts_release_sd_models(owner); assert(memory.empty());
}
}
void* heap_caps_malloc(size_t n, unsigned mask) {
    assert(mask==(MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
    if (allocationsUntilFailure==0) return nullptr;
    if (allocationsUntilFailure>0) --allocationsUntilFailure;
    auto* p=std::malloc(n); assert(p && memory.emplace(p,n).second); return p;
}
void heap_caps_free(void* p) {
    if (!p) return;
    assert(memory.erase(p)==1); std::free(p);
}
const mbedtls_md_info_t* mbedtls_md_info_from_type(int type) {return type==MBEDTLS_MD_SHA256? &sha:nullptr;}
int mbedtls_md(const mbedtls_md_info_t*, const uint8_t* bytes,size_t n,uint8_t* output) {return SHA256(bytes,n,output)?0:-1;}

int main() {
    // Test cwd is a newly-created private fixture, not a mounted device.
    successful(SC_KOME_MIN,323808); successful(SC_KOME_STANDARD,369900); successful(SC_MAME,561956);
    Cancel cancelled;
    sc_local_tts_config cfg{}; void* owner{};
    const auto english=fs::path(directory)/"english.bin";
    fs::rename(english,english.string()+".save");
    assert(load(SC_MAME,cancelled,cfg,owner)==SC_LOCAL_TTS_UNAVAILABLE && !owner && memory.empty());
    successful(SC_KOME_MIN,323808);
    fs::rename(english.string()+".save",english);

    // User-modified bytes of correct length still fail integrity.
    const auto yomi=fs::path(directory)/"mame-yomi.bin";
    {std::fstream file(yomi,std::ios::in|std::ios::out|std::ios::binary); char byte; file.get(byte); file.seekp(0); file.put(byte^1);}
    assert(load(SC_KOME_MIN,cancelled,cfg,owner)==SC_LOCAL_TTS_UNAVAILABLE && !owner && memory.empty());
    {std::fstream file(yomi,std::ios::in|std::ios::out|std::ios::binary); char byte; file.get(byte); file.seekp(0); file.put(byte^1);}
    successful(SC_KOME_MIN,323808);

    allocationsUntilFailure=1;
    assert(load(SC_KOME_MIN,cancelled,cfg,owner)==SC_LOCAL_TTS_MEMORY && !owner && memory.empty()); allocationsUntilFailure=-1;
    cancelled.checksBeforeCancel=6;
    assert(load(SC_KOME_MIN,cancelled,cfg,owner)==SC_LOCAL_TTS_CANCELLED && !owner && memory.empty());
    cancelled.checksBeforeCancel=-1;
    assert(load(99,cancelled,cfg,owner)==SC_LOCAL_TTS_INVALID && !owner && memory.empty());
    fs::create_directories("mods"); std::ofstream("mods/test.scmod",std::ios::binary)<<"test";
    uint8_t data[10]{}; size_t used{};
    assert(stackchan::sd_card::read("test.scmod",data,sizeof(data),used)==stackchan::sd_card::Result::ok && used==4);
    assert(stackchan::sd_card::read("../test.scmod",data,sizeof(data),used)==stackchan::sd_card::Result::invalid);
}
