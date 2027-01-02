#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
int32_t sc_local_speech_host_call(uint32_t op, uint8_t *data, uint32_t size);
#ifdef __cplusplus
}
#endif
