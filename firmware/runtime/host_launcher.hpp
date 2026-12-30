#pragma once
#include <cstdint>

namespace host_launcher {
using Call = int32_t (*)(void*, uint32_t, uint8_t*, uint32_t);
enum class Entry { splash, manager, failure, ble, bleOnly };
enum class Result { running, launch, offline, error };
Result start(Entry entry, Call call, void* context);
Result event(uint32_t kind);
int32_t call(uint32_t op, void* data, uint32_t size);
void close();
}
