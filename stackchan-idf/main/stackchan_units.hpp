#pragma once
#include <stdint.h>
namespace stackchan::unit {
void configure(bool coreS3Base);
int32_t sampleTemperature(void* data,uint32_t size);
}
