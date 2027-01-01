#pragma once
#include <cstddef>
#include <cstdint>
#ifdef STACKCHAN_HAS_LOCAL_TTS
#include "model_pack/local_tts_model_catalog.hpp"
#endif

namespace stackchan::sd_card {
enum class Result : uint8_t { ok, unavailable, missing, invalid, tooLarge, io };
using CancelCheck = bool (*)(void*);
using Entry = bool (*)(void*, const char*);
Result list(void* context, Entry entry);
Result read(const char* name, uint8_t* output, size_t capacity, size_t& used);
#ifdef STACKCHAN_HAS_LOCAL_TTS
Result readModels(const local_tts_pack::ModelId (&ids)[3], uint8_t* const (&outputs)[3],
                  const size_t (&sizes)[3], CancelCheck cancel, void* context);
#endif
} // namespace stackchan::sd_card
